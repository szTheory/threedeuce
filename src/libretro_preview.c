#include "../third_party/libretro/libretro.h"
#include "machine.h"

#include "../fixtures/second_image.h"

#include <inttypes.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PREVIEW_AUDIO_BATCH_FRAMES ((size_t)736)
#define PREVIEW_FIELD_RATE UINT64_C(60000)
#define PREVIEW_FIELD_NUMERATOR UINT64_C(12512500000)
#define PREVIEW_FIELD_QUOTIENT (PREVIEW_FIELD_NUMERATOR / PREVIEW_FIELD_RATE)
#define PREVIEW_FIELD_REMAINDER \
  (PREVIEW_FIELD_NUMERATOR % PREVIEW_FIELD_RATE)
#define PREVIEW_STARTUP_TICK UINT64_C(208542)
/* Sample rate times 1001; over the field rate this is 735.735 per field. */
#define PREVIEW_SILENCE_NUMERATOR (UINT64_C(44100) * UINT64_C(1001))

_Static_assert(MACHINE_ROM_SIZE == SECOND_IMAGE_SIZE,
               "preview fixture size must match firmware admission");
/* The second fixture is the admitted content: the game and play fixtures stay
   the same size even though only the second fixture is admitted. */
_Static_assert(SECOND_IMAGE_SIZE == (size_t)524288,
               "preview fixture extent must stay 512 KiB");
_Static_assert(MACHINE_FRAME_WIDTH == UINT32_C(320),
               "preview expects the authored 320-pixel frame");
_Static_assert(MACHINE_FRAME_HEIGHT == UINT32_C(240),
               "preview expects the authored 240-pixel frame");

static retro_environment_t environment_callback;
static retro_video_refresh_t video_callback;
static retro_audio_sample_t audio_sample_callback;
static retro_audio_sample_batch_t audio_batch_callback;
static retro_input_poll_t input_poll_callback;
static retro_input_state_t input_state_callback;
static retro_log_printf_t log_callback;
static machine *active_machine;
static unsigned controller_device = RETRO_DEVICE_JOYPAD;
static uint32_t blank_frame[MACHINE_FRAME_WIDTH * MACHINE_FRAME_HEIGHT];
static uint32_t pending_frame[MACHINE_FRAME_WIDTH * MACHINE_FRAME_HEIGHT];
static int16_t audio_batch[PREVIEW_AUDIO_BATCH_FRAMES * (size_t)2];
static size_t audio_batch_count;
static int audio_batch_overflow;
static uint64_t silence_remainder;
static uint64_t field_floor_deadline;
static uint64_t machine_tick_deadline;
static uint64_t field_remainder;
static int frame_sent_this_run;
static int pending_frame_valid;
static uint64_t pending_frame_tick;
static int startup_frame_observed_this_run;
static int startup_marker_logged;
static int first_stop_logged;
/* Set once the guest has stopped; no later run advances the machine. */
static int session_stopped;
static uint32_t held_frame[MACHINE_FRAME_WIDTH * MACHINE_FRAME_HEIGHT];
static int held_frame_valid;
static uint64_t good_frames;
static machine_video_result last_refusal;

static void reset_adapter_clock(void) {
  field_floor_deadline = UINT64_C(0);
  machine_tick_deadline = UINT64_C(0);
  field_remainder = UINT64_C(0);
}

static void reset_adapter_session_flags(void) {
  audio_batch_count = (size_t)0;
  audio_batch_overflow = 0;
  silence_remainder = UINT64_C(0);
  frame_sent_this_run = 0;
  pending_frame_valid = 0;
  pending_frame_tick = UINT64_C(0);
  startup_frame_observed_this_run = 0;
  startup_marker_logged = 0;
  first_stop_logged = 0;
  session_stopped = 0;
  held_frame_valid = 0;
  good_frames = UINT64_C(0);
  last_refusal = MACHINE_VIDEO_NONE;
  reset_adapter_clock();
}

static void log_admission(const char *code) {
  if (log_callback != NULL) {
    log_callback(RETRO_LOG_WARN, "THREEDEUCE_ADMISSION %s\n", code);
  }
}

static void log_first_stop(const char *reason, const char *stage,
                           uint64_t tick) {
  if (!first_stop_logged) {
    first_stop_logged = 1;
    if (log_callback != NULL) {
      log_callback(RETRO_LOG_WARN,
                   "THREEDEUCE_STOP reason=%s stage=%s tick=%" PRIu64
                   "\n",
                   reason, stage, tick);
    }
  }
}

/* Names and counts only: no addresses, words or paths. */
static void log_video(void) {
  if (log_callback != NULL) {
    log_callback(
        RETRO_LOG_INFO,
        "THREEDEUCE_VIDEO frames=%" PRIu64 " last=%s refusal=%s\n",
        good_frames,
        machine_video_result_name(machine_video_status(active_machine)),
        machine_video_result_name(last_refusal));
  }
}

static void capture_log_interface(void) {
  struct retro_log_callback logging;
  logging.log = NULL;
  if (environment_callback != NULL &&
      environment_callback(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging) &&
      logging.log != NULL) {
    log_callback = logging.log;
  }
}

/* Fixed vocabulary and no argument that could carry a path: the line is
   evidence that the core admitted a stock image, not a shell echo. Its only
   caller is retro_load_game, which has already captured the interface after
   proving environment_callback non-NULL. */
static void log_stock_admitted(void) {
  if (log_callback != NULL) {
    log_callback(RETRO_LOG_INFO,
                 "THREEDEUCE_STOCK admitted size=%" PRIu32 "\n",
                 MACHINE_FZ1_ROM_SIZE);
  }
}

static int frame_span_is_safe(size_t stride_pixels, unsigned width,
                              unsigned height) {
  size_t last_row;
  if (width == 0U || height == 0U || stride_pixels < (size_t)width ||
      stride_pixels > SIZE_MAX / sizeof(uint32_t)) {
    return 0;
  }
  if ((size_t)(height - 1U) > (SIZE_MAX - (size_t)width) / stride_pixels) {
    return 0;
  }
  last_row = (size_t)(height - 1U) * stride_pixels;
  return last_row <= SIZE_MAX - (size_t)width;
}

static int is_startup_frame(uint64_t tick, const uint32_t *pixels,
                            size_t stride_pixels, unsigned width,
                            unsigned height) {
  size_t score_row;
  size_t x;
  if (tick != PREVIEW_STARTUP_TICK || pixels == NULL ||
      width != MACHINE_FRAME_WIDTH || height != MACHINE_FRAME_HEIGHT ||
      !frame_span_is_safe(stride_pixels, width, height)) {
    return 0;
  }
  score_row = (size_t)20 * stride_pixels;
  if ((pixels[(size_t)120 * stride_pixels + (size_t)66] &
       UINT32_C(0x00ffffff)) !=
      (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff))) {
    return 0;
  }
  if ((pixels[(size_t)116 * stride_pixels + (size_t)162] &
       UINT32_C(0x00ffffff)) !=
      (SECOND_WINDOW_COLOUR & UINT32_C(0x00ffffff))) {
    return 0;
  }
  if ((pixels[(size_t)0] & UINT32_C(0x00ffffff)) != UINT32_C(0)) {
    return 0;
  }
  for (x = (size_t)28; x <= (size_t)30; x += (size_t)1) {
    if ((pixels[score_row + x] & UINT32_C(0x00ffffff)) !=
        UINT32_C(0xffffff)) {
      return 0;
    }
  }
  for (x = (size_t)300; x <= (size_t)302; x += (size_t)1) {
    if ((pixels[score_row + x] & UINT32_C(0x00ffffff)) !=
        UINT32_C(0xffffff)) {
      return 0;
    }
  }
  return 1;
}

static void RETRO_CALLCONV machine_frame(void *context, uint64_t tick,
                                         const uint32_t *pixels,
                                         uint32_t width, uint32_t height,
                                         size_t stride_pixels) {
  size_t pitch;
  (void)context;
  if (frame_sent_this_run) {
    return;
  }
  frame_sent_this_run = 1;
  if (pixels == NULL || width != MACHINE_FRAME_WIDTH ||
      height != MACHINE_FRAME_HEIGHT ||
      !frame_span_is_safe(stride_pixels, width, height)) {
    return;
  }
  for (pitch = (size_t)0; pitch < (size_t)height; pitch += (size_t)1) {
    (void)memcpy(pending_frame + pitch * (size_t)width,
                 pixels + pitch * stride_pixels,
                 (size_t)width * sizeof(uint32_t));
  }
  pending_frame_tick = tick;
  pending_frame_valid = 1;
  if (is_startup_frame(tick, pixels, stride_pixels, width, height)) {
    startup_frame_observed_this_run = 1;
  }
}

static void RETRO_CALLCONV machine_pcm(void *context, uint64_t tick,
                                       int16_t left, int16_t right,
                                       uint32_t sample_rate) {
  size_t index;
  (void)context;
  (void)tick;
  if (sample_rate != MACHINE_AUDIO_RATE ||
      audio_batch_count >= PREVIEW_AUDIO_BATCH_FRAMES) {
    audio_batch_overflow = 1;
    return;
  }
  index = audio_batch_count * (size_t)2;
  audio_batch[index] = left;
  audio_batch[index + (size_t)1] = right;
  audio_batch_count += (size_t)1;
}

static int next_field_deadline(uint64_t *out_deadline) {
  uint64_t remainder_sum;
  uint64_t carry;
  if (out_deadline == NULL ||
      field_floor_deadline > UINT64_MAX - PREVIEW_FIELD_QUOTIENT) {
    return 0;
  }
  field_floor_deadline += PREVIEW_FIELD_QUOTIENT;
  remainder_sum = field_remainder + PREVIEW_FIELD_REMAINDER;
  carry = remainder_sum / PREVIEW_FIELD_RATE;
  field_remainder = remainder_sum % PREVIEW_FIELD_RATE;
  if (field_floor_deadline > UINT64_MAX - carry) {
    return 0;
  }
  field_floor_deadline += carry;
  machine_tick_deadline = field_floor_deadline;
  if (field_remainder != UINT64_C(0)) {
    if (machine_tick_deadline == UINT64_MAX) {
      return 0;
    }
    machine_tick_deadline += UINT64_C(1);
  }
  *out_deadline = machine_tick_deadline;
  return 1;
}

/* A frontend may pace itself by the audio it is given, so a field without
   guest samples still carries its length in zeros. */
static void fill_silence(void) {
  silence_remainder += PREVIEW_SILENCE_NUMERATOR;
  audio_batch_count = (size_t)(silence_remainder / PREVIEW_FIELD_RATE);
  silence_remainder %= PREVIEW_FIELD_RATE;
  (void)memset(audio_batch, 0,
               audio_batch_count * (size_t)2 * sizeof(audio_batch[0]));
}

static void deliver_audio_batch(void) {
  size_t index;
  if (audio_batch_overflow) {
    log_first_stop("adapter-audio-overflow", "callback",
                   active_machine == NULL ? UINT64_C(0)
                                          : machine_ticks(active_machine));
    return;
  }
  if (audio_batch_count == (size_t)0) {
    fill_silence();
  }
  if (audio_batch_callback != NULL) {
    size_t consumed = audio_batch_callback(audio_batch, audio_batch_count);
    if (consumed > audio_batch_count) {
      log_first_stop("adapter-audio-consumption", "callback",
                     active_machine == NULL ? UINT64_C(0)
                                            : machine_ticks(active_machine));
    }
    return;
  }
  if (audio_sample_callback != NULL) {
    for (index = (size_t)0; index < audio_batch_count; index += (size_t)1) {
      audio_sample_callback(audio_batch[index * (size_t)2],
                            audio_batch[index * (size_t)2 + (size_t)1]);
    }
  }
}

static void send_video(const uint32_t *pixels) {
  if (video_callback != NULL) {
    video_callback(pixels, MACHINE_FRAME_WIDTH, MACHINE_FRAME_HEIGHT,
                   (size_t)MACHINE_FRAME_WIDTH * sizeof(uint32_t));
  }
}

/* Records what the field of this run did, for the held frame and video line. */
static void note_field(void) {
  machine_video_result result = machine_video_status(active_machine);
  if (result != MACHINE_VIDEO_NONE && result != MACHINE_VIDEO_DRAWN) {
    last_refusal = result;
  }
  if (frame_sent_this_run && pending_frame_valid) {
    (void)memcpy(held_frame, pending_frame, sizeof(held_frame));
    held_frame_valid = 1;
    good_frames += UINT64_C(1);
  }
}

static int fixture_matches(const uint8_t *bytes) {
  static uint8_t expected[SECOND_IMAGE_SIZE];
  second_image_build(expected, sizeof(expected));
  return memcmp(bytes, expected, sizeof(expected)) == 0;
}

/* A 1 MiB image is the player's own firmware. It is taken only when the
   launcher opted in, and its content is not compared with anything. */
static int stock_admitted(size_t size) {
  const char *setting = getenv("THREEDEUCE_PREVIEW_STOCK");
  return size == (size_t)MACHINE_FZ1_ROM_SIZE && setting != NULL &&
         strcmp(setting, "1") == 0;
}

void retro_set_environment(retro_environment_t callback) {
  /* The logger is kept until retro_deinit: RetroArch on macOS sets an
     environment without one while a game is loaded. */
  environment_callback = callback;
  capture_log_interface();
}

void retro_set_video_refresh(retro_video_refresh_t callback) {
  video_callback = callback;
}

void retro_set_audio_sample(retro_audio_sample_t callback) {
  audio_sample_callback = callback;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t callback) {
  audio_batch_callback = callback;
}

void retro_set_input_poll(retro_input_poll_t callback) {
  input_poll_callback = callback;
}

void retro_set_input_state(retro_input_state_t callback) {
  input_state_callback = callback;
}

unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_init(void) { capture_log_interface(); }

void retro_deinit(void) {
  if (active_machine != NULL) {
    machine_destroy(active_machine);
    active_machine = NULL;
  }
  log_callback = NULL;
  reset_adapter_session_flags();
}

void retro_get_system_info(struct retro_system_info *info) {
  if (info == NULL) {
    return;
  }
  info->library_name = "Threedeuce";
  info->library_version = "0.1";
  info->valid_extensions = "td3diag";
  info->need_fullpath = false;
  info->block_extract = false;
}

void retro_get_system_av_info(struct retro_system_av_info *info) {
  if (info == NULL) {
    return;
  }
  info->geometry.base_width = MACHINE_FRAME_WIDTH;
  info->geometry.base_height = MACHINE_FRAME_HEIGHT;
  info->geometry.max_width = MACHINE_FRAME_WIDTH;
  info->geometry.max_height = MACHINE_FRAME_HEIGHT;
  info->geometry.aspect_ratio = 4.0F / 3.0F;
  info->timing.fps = 60000.0 / 1001.0;
  info->timing.sample_rate = (double)MACHINE_AUDIO_RATE;
}

static void declare_input(void) {
  static struct retro_input_descriptor descriptors[] = {
      {0U, RETRO_DEVICE_JOYPAD, 0U, RETRO_DEVICE_ID_JOYPAD_A, "A button"},
      {0U, 0U, 0U, 0U, NULL}};
  (void)environment_callback(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS,
                             descriptors);
}

bool retro_load_game(const struct retro_game_info *game) {
  enum retro_pixel_format pixel_format = RETRO_PIXEL_FORMAT_XRGB8888;
  machine *candidate = NULL;
  machine_status load_status;
  int stock;
  if (game == NULL || game->data == NULL) {
    log_admission("absent");
    return false;
  }
  stock = stock_admitted(game->size);
  if (!stock && game->size != MACHINE_ROM_SIZE) {
    log_admission("invalid-length");
    return false;
  }
  if (!stock && !fixture_matches((const uint8_t *)game->data)) {
    log_admission("invalid-content");
    return false;
  }
  if (environment_callback == NULL ||
      !environment_callback(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT,
                            &pixel_format)) {
    log_admission("pixel-format-unsupported");
    return false;
  }
  capture_log_interface();
  if (machine_create(&candidate) != MACHINE_STATUS_OK || candidate == NULL) {
    log_admission("machine-unavailable");
    return false;
  }
  load_status = machine_load_firmware(candidate, (const uint8_t *)game->data,
                                      game->size);
  if (load_status != MACHINE_STATUS_OK) {
    machine_destroy(candidate);
    log_admission("machine-load-refused");
    return false;
  }
  if (active_machine != NULL) {
    machine_destroy(active_machine);
  }
  active_machine = candidate;
  reset_adapter_session_flags();
  if (stock) {
    log_stock_admitted();
  }
  declare_input();
  return true;
}

bool retro_load_game_special(unsigned game_type,
                             const struct retro_game_info *info,
                             size_t num_info) {
  (void)game_type;
  (void)info;
  (void)num_info;
  return false;
}

void retro_unload_game(void) {
  if (active_machine != NULL) {
    machine_destroy(active_machine);
    active_machine = NULL;
  }
  reset_adapter_session_flags();
}

void retro_reset(void) {
  if (active_machine != NULL) {
    (void)machine_reset(active_machine);
  }
  reset_adapter_session_flags();
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
  if (port == 0U) {
    controller_device = device == RETRO_DEVICE_JOYPAD
                            ? RETRO_DEVICE_JOYPAD
                            : RETRO_DEVICE_NONE;
  }
}

void retro_run(void) {
  machine_status status;
  machine_stop stop;
  machine_sinks sinks;
  uint64_t deadline;
  uint64_t current_tick;
  uint64_t budget;
  if (input_poll_callback != NULL) {
    input_poll_callback();
  }
  if (active_machine == NULL) {
    send_video(blank_frame);
    return;
  }
  /* Checked before the deadline: the stopped machine's tick no longer moves,
     so the field budget would grow and blank the picture. */
  if (session_stopped) {
    send_video(held_frame_valid ? held_frame : blank_frame);
    audio_batch_count = (size_t)0;
    audio_batch_overflow = 0;
    deliver_audio_batch();
    return;
  }
  {
    int pressed = 0;
    if (input_state_callback != NULL &&
        controller_device == RETRO_DEVICE_JOYPAD) {
      pressed = input_state_callback(0U, RETRO_DEVICE_JOYPAD, 0U,
                                     RETRO_DEVICE_ID_JOYPAD_A) != 0;
    }
    (void)machine_set_logical_a(active_machine, pressed ? 1 : 0);
  }
  if (!next_field_deadline(&deadline)) {
    log_first_stop("clock-overflow", "budget", machine_ticks(active_machine));
    if (video_callback != NULL) {
      video_callback(blank_frame, MACHINE_FRAME_WIDTH, MACHINE_FRAME_HEIGHT,
                     (size_t)MACHINE_FRAME_WIDTH * sizeof(uint32_t));
    }
    return;
  }
  current_tick = machine_ticks(active_machine);
  if (deadline < current_tick) {
    log_first_stop("clock-regressed", "budget", current_tick);
    if (video_callback != NULL) {
      video_callback(blank_frame, MACHINE_FRAME_WIDTH, MACHINE_FRAME_HEIGHT,
                     (size_t)MACHINE_FRAME_WIDTH * sizeof(uint32_t));
    }
    return;
  }
  budget = deadline - current_tick;
  if (budget > UINT64_C(208542)) {
    log_first_stop("field-budget-exceeded", "budget", current_tick);
    if (video_callback != NULL) {
      video_callback(blank_frame, MACHINE_FRAME_WIDTH, MACHINE_FRAME_HEIGHT,
                     (size_t)MACHINE_FRAME_WIDTH * sizeof(uint32_t));
    }
    return;
  }
  audio_batch_count = (size_t)0;
  audio_batch_overflow = 0;
  frame_sent_this_run = 0;
  pending_frame_valid = 0;
  pending_frame_tick = UINT64_C(0);
  startup_frame_observed_this_run = 0;
  sinks.frame = machine_frame;
  sinks.pcm = machine_pcm;
  sinks.context = NULL;
  status = machine_advance_observed(active_machine, budget, NULL, NULL, &sinks,
                                    &stop);
  note_field();
  if (status != MACHINE_STATUS_BUDGET || stop.tick != deadline) {
    log_first_stop(machine_status_name(status), machine_stage_name(stop.stage),
                   stop.tick);
  }
  if (status != MACHINE_STATUS_BUDGET) {
    session_stopped = 1;
    log_video();
    send_video(held_frame_valid ? held_frame : blank_frame);
  } else if (stop.tick == deadline && frame_sent_this_run &&
             pending_frame_valid) {
    send_video(pending_frame);
  } else {
    send_video(blank_frame);
  }
  if (status == MACHINE_STATUS_BUDGET && stop.tick == deadline &&
      pending_frame_tick == PREVIEW_STARTUP_TICK &&
      startup_frame_observed_this_run && !startup_marker_logged &&
      video_callback != NULL) {
    if (log_callback == NULL) {
      capture_log_interface();
    }
    startup_marker_logged = 1;
    if (log_callback != NULL) {
      log_callback(RETRO_LOG_INFO,
                   "THREEDEUCE_STARTUP frame=blue tick=%" PRIu64 "\n",
                   PREVIEW_STARTUP_TICK);
    }
  }
  deliver_audio_batch();
}

size_t retro_serialize_size(void) { return (size_t)0; }

bool retro_serialize(void *data, size_t size) {
  (void)data;
  (void)size;
  return false;
}

bool retro_unserialize(const void *data, size_t size) {
  (void)data;
  (void)size;
  return false;
}

void retro_cheat_reset(void) {}

void retro_cheat_set(unsigned index, bool enabled, const char *code) {
  (void)index;
  (void)enabled;
  (void)code;
}

unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }

void *retro_get_memory_data(unsigned id) {
  (void)id;
  return NULL;
}

size_t retro_get_memory_size(unsigned id) {
  (void)id;
  return (size_t)0;
}
