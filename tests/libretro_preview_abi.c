#define _POSIX_C_SOURCE 200809L

#include "../fixtures/stock_image.h"
#include "../third_party/libretro/libretro.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_SIZE ((size_t)524288)
#define MAX_FRAMES ((size_t)128)
#define MAX_AUDIO_FRAMES ((size_t)131072)
#define EXPECTED_FRAME_WIDTH ((unsigned)320)
#define EXPECTED_FRAME_HEIGHT ((unsigned)240)
#define SCORE_ROWS ((size_t)5)
#define SCORE_COLUMNS ((size_t)16)
#define STREAK_ROWS ((size_t)5)
#define STREAK_COLUMNS ((size_t)8)

typedef unsigned (*api_version_fn)(void);
typedef void (*set_environment_fn)(retro_environment_t);
typedef void (*set_video_fn)(retro_video_refresh_t);
typedef void (*set_audio_fn)(retro_audio_sample_t);
typedef void (*set_audio_batch_fn)(retro_audio_sample_batch_t);
typedef void (*set_input_poll_fn)(retro_input_poll_t);
typedef void (*set_input_state_fn)(retro_input_state_t);
typedef void (*init_fn)(void);
typedef void (*deinit_fn)(void);
typedef void (*get_system_info_fn)(struct retro_system_info *);
typedef void (*get_av_info_fn)(struct retro_system_av_info *);
typedef bool (*load_game_fn)(const struct retro_game_info *);
typedef void (*unload_game_fn)(void);
typedef void (*reset_fn)(void);
typedef void (*run_fn)(void);
typedef void (*set_controller_fn)(unsigned, unsigned);
typedef size_t (*serialize_size_fn)(void);
typedef bool (*serialize_fn)(void *, size_t);
typedef bool (*unserialize_fn)(const void *, size_t);
typedef void (*cheat_reset_fn)(void);
typedef void (*cheat_set_fn)(unsigned, bool, const char *);
typedef void *(*memory_data_fn)(unsigned);
typedef size_t (*memory_size_fn)(unsigned);
typedef unsigned (*region_fn)(void);
typedef bool (*load_special_fn)(unsigned, const struct retro_game_info *,
                                size_t);

typedef struct preview_api {
  api_version_fn api_version;
  set_environment_fn set_environment;
  set_video_fn set_video;
  set_audio_fn set_audio;
  set_audio_batch_fn set_audio_batch;
  set_input_poll_fn set_input_poll;
  set_input_state_fn set_input_state;
  init_fn init;
  deinit_fn deinit;
  get_system_info_fn get_system_info;
  get_av_info_fn get_av_info;
  load_game_fn load_game;
  unload_game_fn unload_game;
  reset_fn reset;
  run_fn run;
  set_controller_fn set_controller;
  serialize_size_fn serialize_size;
  serialize_fn serialize;
  unserialize_fn unserialize;
  cheat_reset_fn cheat_reset;
  cheat_set_fn cheat_set;
  memory_data_fn memory_data;
  memory_size_fn memory_size;
  region_fn region;
  load_special_fn load_special;
} preview_api;

typedef struct observations {
  size_t frames;
  uint32_t marker[MAX_FRAMES];
  uint32_t background[MAX_FRAMES];
  uint32_t outside[MAX_FRAMES];
  uint32_t score[MAX_FRAMES][SCORE_ROWS][SCORE_COLUMNS];
  uint32_t streak[MAX_FRAMES][STREAK_ROWS][STREAK_COLUMNS];
  size_t frame_audio_totals[MAX_FRAMES];
  size_t audio_frames;
  int16_t left[MAX_AUDIO_FRAMES];
  int16_t right[MAX_AUDIO_FRAMES];
  size_t batch_calls;
  size_t scalar_calls;
  unsigned bad_video;
  unsigned bad_audio;
  unsigned input_polls;
  unsigned input_reads;
  unsigned read_before_poll;
  unsigned wrong_input_query;
} observations;

static preview_api api;
static observations seen;
static unsigned failures;
static int reject_pixel_format;
static int controller_pressed;
static int input_polled;
static int return_short_audio_batch;
static uint32_t last_frame[(size_t)EXPECTED_FRAME_WIDTH *
                          (size_t)EXPECTED_FRAME_HEIGHT];
static int declared_a_button;
static char captured_logs[8192];
static size_t captured_logs_length;

static size_t log_count(const char *needle);
static void clear_logs(void);
static void keep_frame(void);
static int frame_is_kept(void);
static int audio_is_silent_from(size_t start);
static int audio_is_silent_range(size_t start, size_t end);
static int pcm_is_cue(size_t start_index, size_t first_half_period,
                      size_t second_half_period);

#define REQUIRE(condition, label)                                             \
  do {                                                                         \
    if (!(condition)) {                                                        \
      (void)fprintf(stderr, "FAIL: %s\n", (label));                          \
      failures += 1U;                                                         \
    }                                                                          \
  } while (0)

static void capture_log(enum retro_log_level level, const char *format, ...) {
  va_list arguments;
  int written;
  (void)level;
  if (captured_logs_length >= sizeof(captured_logs)) {
    return;
  }
  va_start(arguments, format);
  written = vsnprintf(captured_logs + captured_logs_length,
                      sizeof(captured_logs) - captured_logs_length, format,
                      arguments);
  va_end(arguments);
  if (written > 0) {
    size_t amount = (size_t)written;
    if (amount >= sizeof(captured_logs) - captured_logs_length) {
      captured_logs_length = sizeof(captured_logs);
    } else {
      captured_logs_length += amount;
    }
  }
}

static bool RETRO_CALLCONV environment(unsigned command, void *data) {
  if (command == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT) {
    enum retro_pixel_format *format = (enum retro_pixel_format *)data;
    return !reject_pixel_format && format != NULL &&
           *format == RETRO_PIXEL_FORMAT_XRGB8888;
  }
  if (command == RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS) {
    const struct retro_input_descriptor *descriptors =
        (const struct retro_input_descriptor *)data;
    declared_a_button =
        descriptors != NULL && descriptors[0].description != NULL &&
        descriptors[0].port == 0U &&
        descriptors[0].device == RETRO_DEVICE_JOYPAD &&
        descriptors[0].index == 0U &&
        descriptors[0].id == RETRO_DEVICE_ID_JOYPAD_A &&
        descriptors[1].description == NULL;
    return true;
  }
  if (command == RETRO_ENVIRONMENT_GET_LOG_INTERFACE) {
    struct retro_log_callback *logging =
        (struct retro_log_callback *)data;
    if (logging == NULL) {
      return false;
    }
    logging->log = capture_log;
    return true;
  }
  if (command == RETRO_ENVIRONMENT_GET_CAN_DUPE) {
    bool *can_dupe = (bool *)data;
    if (can_dupe == NULL) {
      return false;
    }
    *can_dupe = false;
    return true;
  }
  if (command == RETRO_ENVIRONMENT_GET_INPUT_BITMASKS) {
    bool *supported = (bool *)data;
    if (supported == NULL) {
      return false;
    }
    *supported = true;
    return true;
  }
  return false;
}

static void RETRO_CALLCONV video_refresh(const void *data, unsigned width,
                                         unsigned height, size_t pitch) {
  size_t frame_index = seen.frames;
  size_t row;
  size_t column;
  if (data == NULL || width != EXPECTED_FRAME_WIDTH ||
      height != EXPECTED_FRAME_HEIGHT || pitch != (size_t)width * 4U ||
      frame_index >= MAX_FRAMES) {
    seen.bad_video += 1U;
    return;
  }
  {
    const uint32_t *pixels = (const uint32_t *)data;
    size_t stride = pitch / sizeof(uint32_t);
    seen.marker[frame_index] =
        pixels[(size_t)120 * stride + (size_t)160] & UINT32_C(0x00ffffff);
    seen.background[frame_index] =
        pixels[(size_t)0] & UINT32_C(0x00ffffff);
    seen.outside[frame_index] =
        pixels[(size_t)120 * stride + (size_t)32] & UINT32_C(0x00ffffff);
    for (row = (size_t)0; row < SCORE_ROWS; row += (size_t)1) {
      for (column = (size_t)0; column < SCORE_COLUMNS; column += (size_t)1) {
        seen.score[frame_index][row][column] =
            pixels[((size_t)16 + row) * stride + (size_t)16 + column] &
            UINT32_C(0x00ffffff);
      }
    }
    for (row = (size_t)0; row < STREAK_ROWS; row += (size_t)1) {
      for (column = (size_t)0; column < STREAK_COLUMNS; column += (size_t)1) {
        seen.streak[frame_index][row][column] =
            pixels[((size_t)16 + row) * stride + (size_t)296 + column] &
            UINT32_C(0x00ffffff);
      }
    }
  }
  (void)memcpy(last_frame, data, sizeof(last_frame));
  seen.frame_audio_totals[frame_index] = seen.audio_frames;
  seen.frames += (size_t)1;
}

static void store_audio(int16_t left, int16_t right) {
  if (seen.audio_frames >= MAX_AUDIO_FRAMES) {
    seen.bad_audio += 1U;
    return;
  }
  seen.left[seen.audio_frames] = left;
  seen.right[seen.audio_frames] = right;
  seen.audio_frames += (size_t)1;
}

static void RETRO_CALLCONV audio_sample(int16_t left, int16_t right) {
  seen.scalar_calls += (size_t)1;
  store_audio(left, right);
}

static size_t RETRO_CALLCONV audio_batch(const int16_t *data, size_t frames) {
  size_t index;
  size_t consumed = frames;
  seen.batch_calls += (size_t)1;
  if (data == NULL || frames > MAX_AUDIO_FRAMES - seen.audio_frames) {
    seen.bad_audio += 1U;
    return (size_t)0;
  }
  if (return_short_audio_batch && consumed != (size_t)0) {
    consumed -= (size_t)1;
  }
  for (index = (size_t)0; index < consumed; index += (size_t)1) {
    store_audio(data[index * (size_t)2], data[index * (size_t)2 + (size_t)1]);
  }
  return consumed;
}

static void RETRO_CALLCONV input_poll(void) {
  seen.input_polls += 1U;
  input_polled = 1;
}

static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device,
                                          unsigned index, unsigned id) {
  if (!input_polled) {
    seen.read_before_poll += 1U;
  }
  input_polled = 0;
  seen.input_reads += 1U;
  if (port != 0U || device != RETRO_DEVICE_JOYPAD || index != 0U ||
      id != RETRO_DEVICE_ID_JOYPAD_A) {
    seen.wrong_input_query += 1U;
    return 0;
  }
  return controller_pressed ? (int16_t)1 : (int16_t)0;
}

static int load_symbol(void *module, const char *name, void *destination,
                       size_t destination_size) {
  void *symbol = dlsym(module, name);
  if (symbol == NULL || destination_size != sizeof(symbol)) {
    (void)fprintf(stderr, "missing or incompatible ABI symbol: %s\n", name);
    return 0;
  }
  (void)memcpy(destination, &symbol, destination_size);
  return 1;
}

#define LOAD(field, symbol)                                                    \
  do {                                                                         \
    if (!load_symbol(module, symbol, &api.field, sizeof(api.field))) {         \
      return 0;                                                                \
    }                                                                          \
  } while (0)

static int load_api(void *module) {
  LOAD(api_version, "retro_api_version");
  LOAD(set_environment, "retro_set_environment");
  LOAD(set_video, "retro_set_video_refresh");
  LOAD(set_audio, "retro_set_audio_sample");
  LOAD(set_audio_batch, "retro_set_audio_sample_batch");
  LOAD(set_input_poll, "retro_set_input_poll");
  LOAD(set_input_state, "retro_set_input_state");
  LOAD(init, "retro_init");
  LOAD(deinit, "retro_deinit");
  LOAD(get_system_info, "retro_get_system_info");
  LOAD(get_av_info, "retro_get_system_av_info");
  LOAD(load_game, "retro_load_game");
  LOAD(unload_game, "retro_unload_game");
  LOAD(reset, "retro_reset");
  LOAD(run, "retro_run");
  LOAD(set_controller, "retro_set_controller_port_device");
  LOAD(serialize_size, "retro_serialize_size");
  LOAD(serialize, "retro_serialize");
  LOAD(unserialize, "retro_unserialize");
  LOAD(cheat_reset, "retro_cheat_reset");
  LOAD(cheat_set, "retro_cheat_set");
  LOAD(memory_data, "retro_get_memory_data");
  LOAD(memory_size, "retro_get_memory_size");
  LOAD(region, "retro_get_region");
  LOAD(load_special, "retro_load_game_special");
  return 1;
}

#undef LOAD

static uint8_t *read_fixture(const char *path) {
  FILE *input = fopen(path, "rb");
  uint8_t *bytes;
  size_t count;
  int extra;
  if (input == NULL) {
    (void)fprintf(stderr, "fixture open failed\n");
    return NULL;
  }
  bytes = (uint8_t *)malloc(FIXTURE_SIZE);
  if (bytes == NULL) {
    (void)fclose(input);
    (void)fprintf(stderr, "fixture allocation failed\n");
    return NULL;
  }
  count = fread(bytes, (size_t)1, FIXTURE_SIZE, input);
  if (count != FIXTURE_SIZE || ferror(input) != 0) {
    (void)fclose(input);
    (void)free(bytes);
    (void)fprintf(stderr, "fixture size or read failed\n");
    return NULL;
  }
  extra = fgetc(input);
  {
    int read_failed = ferror(input) != 0;
    int close_failed = fclose(input) != 0;
    if (extra != EOF || read_failed || close_failed) {
      (void)free(bytes);
      (void)fprintf(stderr, "fixture size or read failed\n");
      return NULL;
    }
  }
  return bytes;
}

static bool load_fixture_path(const char *path, int retain_buffer) {
  uint8_t *bytes = read_fixture(path);
  struct retro_game_info game;
  bool result;
  if (bytes == NULL) {
    return false;
  }
  game.path = NULL;
  game.data = bytes;
  game.size = FIXTURE_SIZE;
  game.meta = NULL;
  result = api.load_game(&game);
  if (retain_buffer) {
    (void)memset(bytes, 0, FIXTURE_SIZE);
  }
  (void)free(bytes);
  return result;
}

static void clear_observations(void) {
  (void)memset(&seen, 0, sizeof(seen));
  input_polled = 0;
}

static int game_pixel_is(size_t frame_number, size_t x, size_t y,
                         uint32_t expected) {
  size_t index;
  uint32_t wanted = expected & UINT32_C(0x00ffffff);
  if (frame_number == (size_t)0 || frame_number > seen.frames) {
    return 0;
  }
  index = frame_number - (size_t)1;
  if (x == (size_t)160 && y == (size_t)120) {
    return seen.marker[index] == wanted;
  }
  if (x == (size_t)0 && y == (size_t)0) {
    return seen.background[index] == wanted;
  }
  if (x == (size_t)32 && y == (size_t)120) {
    return seen.outside[index] == wanted;
  }
  if (y >= (size_t)16 && y <= (size_t)20) {
    if (x >= (size_t)16 && x <= (size_t)31) {
      return seen.score[index][y - (size_t)16][x - (size_t)16] == wanted;
    }
    if (x >= (size_t)296 && x <= (size_t)303) {
      return seen.streak[index][y - (size_t)16][x - (size_t)296] == wanted;
    }
  }
  return 0;
}

/* rows is five top-to-bottom 3-character rows; '1' is the lit colour. */
static const char GLYPH_ZERO[] = "111101101101111";
static const char GLYPH_ONE[] = "010110010010111";

static int game_glyph_is(size_t frame_number, size_t x, const char *rows,
                         uint32_t lit, uint32_t unlit) {
  size_t row;
  size_t column;
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    for (column = (size_t)0; column < (size_t)3; column += (size_t)1) {
      uint32_t expected = rows[row * (size_t)3 + column] == '1' ? lit : unlit;
      if (!game_pixel_is(frame_number, x + column, (size_t)16 + row,
                         expected)) {
        return 0;
      }
    }
  }
  return 1;
}

static int load_mutated_fixture(const char *path) {
  uint8_t *bytes = read_fixture(path);
  struct retro_game_info game;
  bool loaded;
  if (bytes == NULL) {
    return 0;
  }
  bytes[FIXTURE_SIZE - (size_t)1] ^= UINT8_C(1);
  game.path = NULL;
  game.data = bytes;
  game.size = FIXTURE_SIZE;
  game.meta = NULL;
  loaded = api.load_game(&game);
  (void)free(bytes);
  return loaded ? 0 : 1;
}

static void continue_game_fields(size_t fields, int press_from,
                                 int release_from) {
  static const size_t expected_audio_totals[] = {
      (size_t)735, (size_t)1471, (size_t)2207,
      (size_t)2942, (size_t)3678, (size_t)4414};
  size_t base_frames = seen.frames;
  size_t index;
  for (index = (size_t)0; index < fields; index += (size_t)1) {
    size_t frame_number = seen.frames + (size_t)1;
    controller_pressed =
        press_from != 0 && frame_number >= (size_t)press_from &&
        (release_from == 0 || frame_number < (size_t)release_from);
    api.run();
    if (frame_number <= sizeof(expected_audio_totals) /
                            sizeof(expected_audio_totals[0])) {
      REQUIRE(seen.audio_frames == expected_audio_totals[frame_number - 1],
              "cumulative stereo frame count");
    }
  }
  REQUIRE(seen.frames == base_frames + fields,
          "one video callback per field");
  REQUIRE(seen.bad_video == 0U, "video geometry and byte pitch");
  REQUIRE(seen.bad_audio == 0U, "bounded audio callback input");
  REQUIRE(seen.input_polls == seen.frames,
          "input polled once on every run");
  REQUIRE(seen.input_reads == seen.frames,
          "port-zero A sampled once per run");
  REQUIRE(seen.read_before_poll == 0U, "input poll precedes input read");
  REQUIRE(seen.wrong_input_query == 0U, "only port-zero RetroPad A queried");
}

static void start_game_fields(size_t fields, int press_from, int release_from) {
  api.reset();
  clear_observations();
  controller_pressed = 0;
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  continue_game_fields(fields, press_from, release_from);
}

static void check_metadata(void) {
  struct retro_system_info system;
  struct retro_system_av_info av;
  (void)memset(&system, 0, sizeof(system));
  (void)memset(&av, 0, sizeof(av));
  REQUIRE(api.api_version() == RETRO_API_VERSION, "libretro API version 1");
  api.get_system_info(&system);
  REQUIRE(system.library_name != NULL &&
              strcmp(system.library_name, "Threedeuce") == 0,
          "distinct core identity");
  REQUIRE(system.valid_extensions != NULL &&
              strcmp(system.valid_extensions, "td3diag") == 0,
          "single diagnostic extension");
  REQUIRE(!system.need_fullpath, "frontend-owned content bytes");
  REQUIRE(!system.block_extract, "archive extraction permitted");
  api.get_av_info(&av);
  REQUIRE(av.geometry.base_width == EXPECTED_FRAME_WIDTH &&
              av.geometry.base_height == EXPECTED_FRAME_HEIGHT &&
              av.geometry.max_width == EXPECTED_FRAME_WIDTH &&
              av.geometry.max_height == EXPECTED_FRAME_HEIGHT,
          "fixed 320 by 240 geometry");
  REQUIRE(av.geometry.aspect_ratio == (4.0F / 3.0F), "4:3 aspect ratio");
  REQUIRE(av.timing.fps == (60000.0 / 1001.0), "field rate");
  REQUIRE(av.timing.sample_rate == 44100.0, "stereo audio sample rate");
  REQUIRE(api.region() == RETRO_REGION_NTSC, "NTSC region");
}

static void check_unsupported_abi(void) {
  uint8_t state[8] = {0U};
  REQUIRE(api.serialize_size() == (size_t)0, "save-state size is zero");
  REQUIRE(!api.serialize(state, sizeof(state)), "save serialization refused");
  REQUIRE(!api.unserialize(state, sizeof(state)), "save restore refused");
  REQUIRE(api.memory_data(RETRO_MEMORY_SYSTEM_RAM) == NULL,
          "system memory is not exposed");
  REQUIRE(api.memory_size(RETRO_MEMORY_SYSTEM_RAM) == (size_t)0,
          "system memory size is zero");
  REQUIRE(api.memory_data(RETRO_MEMORY_SAVE_RAM) == NULL,
          "save memory is not exposed");
  REQUIRE(api.memory_size(RETRO_MEMORY_SAVE_RAM) == (size_t)0,
          "save memory size is zero");
  REQUIRE(!api.load_special(0U, NULL, (size_t)0),
          "special-content operation refused");
  api.cheat_reset();
  api.cheat_set(0U, true, "unsupported");
}

static void check_initial_rejections(const char *fixture_path) {
  struct retro_game_info game;
  uint8_t *bytes = read_fixture(fixture_path);
  REQUIRE(!api.load_game(NULL), "no-game load refused");
  (void)memset(&game, 0, sizeof(game));
  game.data = NULL;
  game.size = FIXTURE_SIZE;
  REQUIRE(!api.load_game(&game), "null content refused");
  REQUIRE(bytes != NULL, "fixture read for negative controls");
  if (bytes == NULL) {
    return;
  }
  game.data = bytes;
  game.size = FIXTURE_SIZE - (size_t)1;
  REQUIRE(!api.load_game(&game), "short content refused before span read");
  (void)free(bytes);
  REQUIRE(load_mutated_fixture(fixture_path),
          "same-size modified content refused");
  REQUIRE(strstr(captured_logs, fixture_path) == NULL,
          "admission diagnostics do not disclose fixture path");
  clear_observations();
  api.run();
  REQUIRE(seen.frames == (size_t)1 && seen.bad_video == 0U,
          "rejected initial loads produce safe blank video");
}

static void check_game_admission(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "authored fixture admission");
    return;
  }
  /* The stock start line is stock-only: an authored admission must not log
     it, even though it also succeeds. Asserted before any clear_logs(). */
  REQUIRE(log_count("THREEDEUCE_STOCK ") == (size_t)0,
          "an authored admission logs no stock start line");
  check_unsupported_abi();
  start_game_fields((size_t)7, 0, 0);
  REQUIRE(game_pixel_is((size_t)1, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 1 marker is idle blue");
  REQUIRE(game_pixel_is((size_t)1, (size_t)0, (size_t)0,
                        UINT32_C(0xFF000000)),
          "frame 1 background is black");
  REQUIRE(game_pixel_is((size_t)1, (size_t)28, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)29, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)30, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "frame 1 score 0 bottom row is white at x=28..30");
  REQUIRE(game_pixel_is((size_t)1, (size_t)300, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)301, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)302, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "frame 1 streak 0 bottom row is white at x=300..302");
  REQUIRE(audio_is_silent_from((size_t)0), "first fields are silent");
  REQUIRE(strstr(captured_logs,
                 "THREEDEUCE_STARTUP frame=blue tick=208542") != NULL,
          "guest-derived startup marker logged after pixel verification");
  REQUIRE(strstr(captured_logs, fixture_path) == NULL,
          "core startup and refusal logs omit host paths");
  api.unload_game();
}

static void check_game_idle_and_prompt(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the idle and prompt frames");
    return;
  }
  start_game_fields((size_t)31, 0, 0);
  REQUIRE(game_pixel_is((size_t)1, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 1 marker is idle blue");
  REQUIRE(game_pixel_is((size_t)1, (size_t)28, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)29, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)30, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "frame 1 score 0 bottom row is white at x=28..30");
  REQUIRE(game_pixel_is((size_t)1, (size_t)300, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)301, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)302, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "frame 1 streak 0 bottom row is white at x=300..302");
  REQUIRE(game_pixel_is((size_t)30, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 30 is still idle blue");
  REQUIRE(game_pixel_is((size_t)31, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "frame 31 is prompt amber");
  REQUIRE(audio_is_silent_from((size_t)0),
          "the idle and prompt fields are silent");
  api.unload_game();
}

static void check_game_hit(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the hit frame");
    return;
  }
  start_game_fields((size_t)53, 40, 42);
  REQUIRE(game_pixel_is((size_t)40, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "frame 40 still shows the prompt");
  REQUIRE(game_pixel_is((size_t)41, (size_t)160, (size_t)120,
                        UINT32_C(0xFF00E060)),
          "frame 41 is hit green");
  REQUIRE(game_glyph_is((size_t)41, (size_t)28, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 41 score renders the digit 1");
  REQUIRE(game_glyph_is((size_t)41, (size_t)300, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 41 streak renders the digit 1");
  REQUIRE(game_pixel_is((size_t)53, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 53 is idle blue again");
  /* The press latches at frame 40 and the guest observes it in the run after
     that scanout, so the cue's first sample is the second sample of frame
     41's audio block. */
  cue_start = seen.frame_audio_totals[40] + (size_t)1;
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the hit cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)25, (size_t)10),
          "the hit cue is 4000 ascending pairs with silence after it");
  api.unload_game();
}

static void check_game_early_miss(const char *fixture_path) {
  size_t frame_number;
  size_t cue_start;
  int amber_seen = 0;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the early miss frame");
    return;
  }
  start_game_fields((size_t)43, 30, 32);
  REQUIRE(game_pixel_is((size_t)30, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 30 is still idle blue before the early press");
  REQUIRE(game_pixel_is((size_t)31, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFF3030)),
          "frame 31 is miss red on the early press");
  for (frame_number = (size_t)1; frame_number <= seen.frames;
       frame_number += (size_t)1) {
    if (game_pixel_is(frame_number, (size_t)160, (size_t)120,
                      UINT32_C(0xFFFFB000))) {
      amber_seen = 1;
    }
  }
  REQUIRE(!amber_seen, "an early press never shows an amber frame");
  REQUIRE(game_glyph_is((size_t)31, (size_t)28, GLYPH_ZERO,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 31 score still renders the digit 0");
  REQUIRE(game_glyph_is((size_t)31, (size_t)300, GLYPH_ZERO,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 31 streak renders the digit 0");
  cue_start = seen.frame_audio_totals[30];
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the early miss cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)50, (size_t)100),
          "the early miss cue is 4000 descending pairs with silence after it");
  api.unload_game();
}

static void check_game_no_press_miss(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the no-press miss frame");
    return;
  }
  start_game_fields((size_t)73, 0, 0);
  REQUIRE(game_pixel_is((size_t)60, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "frame 60 is the last prompt frame");
  REQUIRE(game_pixel_is((size_t)61, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFF3030)),
          "frame 61 is miss red when the window expires");
  REQUIRE(game_glyph_is((size_t)61, (size_t)28, GLYPH_ZERO,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 61 score still renders the digit 0");
  REQUIRE(game_glyph_is((size_t)61, (size_t)300, GLYPH_ZERO,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "frame 61 streak renders the digit 0");
  REQUIRE(game_pixel_is((size_t)73, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 73 is idle blue again");
  cue_start = seen.frame_audio_totals[60];
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the no-press miss cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)50, (size_t)100),
          "the no-press miss cue is 4000 descending pairs with silence after "
          "it");
  api.unload_game();
}

static void check_game_held(const char *fixture_path) {
  size_t frame_number;
  size_t cue_start;
  size_t green_frames = (size_t)0;
  size_t first_green = (size_t)0;
  size_t last_green = (size_t)0;
  int prompt_before_100 = 0;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the held button");
    return;
  }
  start_game_fields((size_t)100, 40, 70);
  REQUIRE(game_pixel_is((size_t)40, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "frame 40 is the prompt before the held press");
  REQUIRE(game_pixel_is((size_t)41, (size_t)160, (size_t)120,
                        UINT32_C(0xFF00E060)),
          "the held press scores at frame 41");
  REQUIRE(game_glyph_is((size_t)41, (size_t)28, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)) &&
              game_glyph_is((size_t)41, (size_t)300, GLYPH_ONE,
                            UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the held press shows score 1 and streak 1");
  REQUIRE(game_pixel_is((size_t)52, (size_t)160, (size_t)120,
                        UINT32_C(0xFF00E060)),
          "frame 52 is the last hit frame");
  REQUIRE(game_pixel_is((size_t)53, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 53 is idle blue while A stays held");
  for (frame_number = (size_t)1; frame_number <= (size_t)99;
       frame_number += (size_t)1) {
    if (game_pixel_is(frame_number, (size_t)160, (size_t)120,
                      UINT32_C(0xFF00E060))) {
      green_frames += (size_t)1;
      if (first_green == (size_t)0) {
        first_green = frame_number;
      }
      last_green = frame_number;
    }
  }
  REQUIRE(green_frames == (size_t)12 && first_green == (size_t)41 &&
              last_green == (size_t)52,
          "the held button produces exactly one 12-frame hit");
  for (frame_number = (size_t)53; frame_number <= (size_t)99;
       frame_number += (size_t)1) {
    if (game_pixel_is(frame_number, (size_t)160, (size_t)120,
                      UINT32_C(0xFFFFB000))) {
      prompt_before_100 = 1;
    }
  }
  REQUIRE(!prompt_before_100, "the next prompt does not open before frame 100");
  REQUIRE(game_pixel_is((size_t)100, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "the next prompt opens at frame 100");
  REQUIRE(game_glyph_is((size_t)99, (size_t)28, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)) &&
              game_glyph_is((size_t)99, (size_t)300, GLYPH_ONE,
                            UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "score and streak stay 1 while A is held");
  cue_start = seen.frame_audio_totals[40] + (size_t)1;
  REQUIRE(pcm_is_cue(cue_start, (size_t)25, (size_t)10),
          "the held button plays the hit cue exactly once");
  api.unload_game();
}

static void check_game_replacement_preserved(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the refused replacement");
    return;
  }
  start_game_fields((size_t)31, 0, 0);
  REQUIRE(seen.frames == (size_t)31,
          "the prompt session runs to frame 31");
  REQUIRE(game_pixel_is((size_t)31, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "frame 31 is prompt amber before the replacement");
  keep_frame();
  REQUIRE(load_mutated_fixture(fixture_path),
          "a same-size modified replacement is refused");
  REQUIRE(seen.frames == (size_t)31,
          "the refused replacement runs no fields");
  REQUIRE(frame_is_kept(),
          "the refused replacement leaves the last good frame untouched");
  continue_game_fields((size_t)10, 40, 42);
  REQUIRE(seen.frames == (size_t)41,
          "the running session continues from frame 31 to frame 41");
  REQUIRE(game_pixel_is((size_t)41, (size_t)160, (size_t)120,
                        UINT32_C(0xFF00E060)),
          "frame 41 is hit green after the refused replacement");
  REQUIRE(game_glyph_is((size_t)41, (size_t)28, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)) &&
              game_glyph_is((size_t)41, (size_t)300, GLYPH_ONE,
                            UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the continued session shows score 1 and streak 1");
  /* The cue is 5.44 fields long, so the session runs through the result
     frame before the whole cue can be observed. */
  continue_game_fields((size_t)12, 0, 0);
  REQUIRE(seen.frames == (size_t)53,
          "the continued session reaches the end of the result frame");
  REQUIRE(game_pixel_is((size_t)53, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 53 is idle blue in the continued session");
  cue_start = seen.frame_audio_totals[40] + (size_t)1;
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the continued hit cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)25, (size_t)10),
          "the hit cue plays in the continued session");
  api.unload_game();
}

static void check_game_reset(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the reset");
    return;
  }
  start_game_fields((size_t)41, 40, 42);
  REQUIRE(game_pixel_is((size_t)41, (size_t)160, (size_t)120,
                        UINT32_C(0xFF00E060)),
          "the session reaches the hit frame before the reset");
  REQUIRE(game_glyph_is((size_t)41, (size_t)28, GLYPH_ONE,
                        UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the session scores 1 before the reset");
  clear_logs();
  api.reset();
  clear_observations();
  controller_pressed = 0;
  api.run();
  REQUIRE(seen.frames == (size_t)1, "the reset runs one field");
  REQUIRE(game_pixel_is((size_t)1, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "the reset returns to frame 1 idle blue");
  REQUIRE(game_pixel_is((size_t)1, (size_t)28, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)29, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)30, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "the reset score 0 bottom row is white at x=28..30");
  REQUIRE(game_pixel_is((size_t)1, (size_t)300, (size_t)20,
                        UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)301, (size_t)20,
                            UINT32_C(0xFFFFFFFF)) &&
              game_pixel_is((size_t)1, (size_t)302, (size_t)20,
                            UINT32_C(0xFFFFFFFF)),
          "the reset streak 0 bottom row is white at x=300..302");
  REQUIRE(seen.audio_frames == (size_t)735 && audio_is_silent_from((size_t)0),
          "the reset field carries 735 silent audio frames");
  REQUIRE(log_count("THREEDEUCE_ADMISSION") == (size_t)0,
          "the reset does not reload the content");
  api.unload_game();
}

static void check_game_scalar_audio(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the scalar audio control");
    return;
  }
  api.set_audio_batch(NULL);
  api.set_audio(audio_sample);
  start_game_fields((size_t)7, 0, 0);
  REQUIRE(seen.batch_calls == (size_t)0,
          "scalar audio makes no batch calls");
  REQUIRE(seen.scalar_calls == seen.audio_frames,
          "every scalar callback stores one stereo frame");
  REQUIRE(seen.audio_frames == (size_t)5150,
          "seven fields deliver their sample frames once");
  REQUIRE(audio_is_silent_from((size_t)0), "the scalar fields are silent");
  api.unload_game();
  api.set_audio_batch(audio_batch);
}

static void check_game_controller_removal(const char *fixture_path) {
  size_t run;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the controller removal control");
    return;
  }
  clear_observations();
  controller_pressed = 0;
  api.set_audio_batch(audio_batch);
  api.set_audio(audio_sample);
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  api.reset();
  for (run = (size_t)0; run < (size_t)3; run += (size_t)1) {
    api.run();
  }
  api.set_controller(0U, RETRO_DEVICE_NONE);
  for (run = (size_t)0; run < (size_t)4; run += (size_t)1) {
    api.run();
  }
  REQUIRE(seen.input_polls == 7U,
          "controller removal keeps polling input");
  REQUIRE(seen.input_reads == 3U,
          "controller removal stops reading input");
  REQUIRE(seen.frames == (size_t)7,
          "controller removal keeps sending fields");
  REQUIRE(game_pixel_is((size_t)7, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "frame 7 is idle blue without a controller");
  REQUIRE(audio_is_silent_from((size_t)0),
          "controller removal leaves audio silent");
  REQUIRE(seen.bad_video == 0U && seen.bad_audio == 0U,
          "controller removal keeps the callbacks bounded");
  api.unload_game();
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
}

static void check_format_refusal(const char *fixture_path) {
  uint8_t *bytes = read_fixture(fixture_path);
  struct retro_game_info game;
  if (bytes == NULL) {
    REQUIRE(0, "fixture read for format refusal");
    return;
  }
  api.unload_game();
  game.path = NULL;
  game.data = bytes;
  game.size = FIXTURE_SIZE;
  game.meta = NULL;
  reject_pixel_format = 1;
  REQUIRE(!api.load_game(&game), "XRGB8888 negotiation failure refused");
  reject_pixel_format = 0;
  REQUIRE(load_fixture_path(fixture_path, 1),
          "format refusal leaves adapter ready for a later load");
  (void)free(bytes);
}

static void check_withheld_input_negative_control(const char *fixture_path) {
  size_t frame_number;
  size_t cue_start;
  int early_amber = 0;
  int hit_seen = 0;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for withheld-input negative control");
    return;
  }
  start_game_fields((size_t)73, 0, 0);
  REQUIRE(game_pixel_is((size_t)1, (size_t)160, (size_t)120,
                        UINT32_C(0xFF4080FF)),
          "withheld A leaves frame 1 idle blue");
  for (frame_number = (size_t)1; frame_number <= (size_t)30;
       frame_number += (size_t)1) {
    if (game_pixel_is(frame_number, (size_t)160, (size_t)120,
                      UINT32_C(0xFFFFB000))) {
      early_amber = 1;
    }
  }
  for (frame_number = (size_t)1; frame_number <= seen.frames;
       frame_number += (size_t)1) {
    if (game_pixel_is(frame_number, (size_t)160, (size_t)120,
                      UINT32_C(0x00E060))) {
      hit_seen = 1;
    }
  }
  REQUIRE(!early_amber, "withheld A never shows amber before frame 31");
  REQUIRE(!hit_seen, "withheld A never shows the hit colour");
  REQUIRE(game_pixel_is((size_t)31, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFFB000)),
          "withheld A still opens the prompt at frame 31");
  REQUIRE(game_pixel_is((size_t)61, (size_t)160, (size_t)120,
                        UINT32_C(0xFFFF3030)),
          "withheld A misses at frame 61");
  cue_start = seen.frame_audio_totals[60];
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "withheld A is silent through the prompt");
  REQUIRE(pcm_is_cue(cue_start, (size_t)50, (size_t)100),
          "withheld A plays only the miss cue at frame 61");
  api.unload_game();
}

static void check_replay_lifecycle(const char *fixture_path) {
  api.unload_game();
  api.deinit();
  api.init();
  REQUIRE(load_fixture_path(fixture_path, 1),
          "load after unload starts a fresh machine");
  clear_observations();
  controller_pressed = 0;
  api.set_audio_batch(audio_batch);
  api.set_audio(audio_sample);
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  api.run();
  REQUIRE(seen.frames == (size_t)1 &&
              game_pixel_is((size_t)1, (size_t)160, (size_t)120,
                            UINT32_C(0xFF4080FF)) &&
              seen.audio_frames == (size_t)735,
          "new load resets guest clock and adapter flags");
  api.unload_game();
}

static void check_short_batch_consumption(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for short batch control");
    return;
  }
  clear_observations();
  controller_pressed = 0;
  api.set_audio_batch(audio_batch);
  api.set_audio(audio_sample);
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  return_short_audio_batch = 1;
  api.run();
  api.run();
  return_short_audio_batch = 0;
  REQUIRE(seen.batch_calls == (size_t)2,
          "short batch consumption is not replayed");
  REQUIRE(seen.audio_frames == (size_t)1469,
          "short batch consumption drops only unconsumed callback frames");
  REQUIRE(seen.frames == (size_t)2, "short audio does not delay guest fields");
  api.unload_game();
}

static uint8_t *build_stock(const stock_image_options *options) {
  uint8_t *bytes = (uint8_t *)malloc(STOCK_IMAGE_SIZE);
  if (bytes != NULL) {
    stock_image_build(bytes, STOCK_IMAGE_SIZE, options);
  }
  return bytes;
}

/* setting is the opt-in variable's value, or NULL to leave it unset. */
static bool load_bytes(const uint8_t *bytes, size_t size, const char *setting) {
  struct retro_game_info game;
  bool loaded;
  game.path = NULL;
  game.data = bytes;
  game.size = size;
  game.meta = NULL;
  if (setting != NULL && setenv("THREEDEUCE_PREVIEW_STOCK", setting, 1) != 0) {
    return false;
  }
  loaded = api.load_game(&game);
  (void)unsetenv("THREEDEUCE_PREVIEW_STOCK");
  return loaded;
}

/* The authored stock-form picture, by its five marked pixels and one colour
   everywhere else. */
static int stock_picture_shown(void) {
  static const struct {
    size_t x;
    size_t y;
    uint32_t colour;
  } marks[] = {{0U, 0U, UINT32_C(0xff17f524)},
               {1U, 0U, UINT32_C(0xff2ce645)},
               {0U, 1U, UINT32_C(0xff41d766)},
               {0U, 2U, UINT32_C(0xff56c887)},
               {319U, 239U, UINT32_C(0xffe96942)}};
  size_t x;
  size_t y;
  size_t mark;
  for (y = (size_t)0; y < (size_t)EXPECTED_FRAME_HEIGHT; y += (size_t)1) {
    for (x = (size_t)0; x < (size_t)EXPECTED_FRAME_WIDTH; x += (size_t)1) {
      uint32_t expected = UINT32_C(0xff10ff03);
      for (mark = (size_t)0; mark < sizeof(marks) / sizeof(marks[0]);
           mark += (size_t)1) {
        if (marks[mark].x == x && marks[mark].y == y) {
          expected = marks[mark].colour;
        }
      }
      if (last_frame[y * (size_t)EXPECTED_FRAME_WIDTH + x] != expected) {
        return 0;
      }
    }
  }
  return 1;
}

static uint32_t kept_frame[(size_t)EXPECTED_FRAME_WIDTH *
                          (size_t)EXPECTED_FRAME_HEIGHT];

static void clear_logs(void) {
  captured_logs_length = (size_t)0;
  captured_logs[0] = '\0';
}

static size_t log_count(const char *needle) {
  const char *at = captured_logs;
  size_t count = (size_t)0;
  while ((at = strstr(at, needle)) != NULL) {
    count += (size_t)1;
    at += strlen(needle);
  }
  return count;
}

static void keep_frame(void) {
  (void)memcpy(kept_frame, last_frame, sizeof(kept_frame));
}

static int frame_is_kept(void) {
  return memcmp(kept_frame, last_frame, sizeof(kept_frame)) == 0;
}

static int audio_is_silent_range(size_t start, size_t end) {
  size_t index;
  if (start > end || end > seen.audio_frames) {
    return 0;
  }
  for (index = start; index < end; index += (size_t)1) {
    if (seen.left[index] != 0 || seen.right[index] != 0) {
      return 0;
    }
  }
  return 1;
}

static int audio_is_silent_from(size_t start) {
  return audio_is_silent_range(start, seen.audio_frames);
}

/* Checks a cue that starts exactly at start_index: 4000 non-zero stereo
   pairs with equal channels, the documented half-period runs, first +4096,
   last -4096, and silence on every sample after it. */
static int pcm_is_cue(size_t start_index, size_t first_half_period,
                      size_t second_half_period) {
  size_t index;
  if (first_half_period == (size_t)0 || second_half_period == (size_t)0 ||
      start_index > seen.audio_frames ||
      seen.audio_frames - start_index < (size_t)4000) {
    return 0;
  }
  for (index = (size_t)0; index < (size_t)4000; index += (size_t)1) {
    size_t half_period =
        index < (size_t)2000 ? first_half_period : second_half_period;
    size_t within =
        index < (size_t)2000 ? index : index - (size_t)2000;
    int16_t expected = (within / half_period) % (size_t)2 == (size_t)0
                           ? INT16_C(4096)
                           : INT16_C(-4096);
    if (seen.left[start_index + index] != expected ||
        seen.right[start_index + index] != expected) {
      return 0;
    }
  }
  return audio_is_silent_from(start_index + (size_t)4000);
}

static int frame_is_blank(void) {
  size_t index;
  for (index = (size_t)0; index < sizeof(last_frame) / sizeof(last_frame[0]);
       index += (size_t)1) {
    if (last_frame[index] != UINT32_C(0)) {
      return 0;
    }
  }
  return 1;
}

/* Loads the authored 1 MiB guest built with these options, opted in. */
static int load_stock(const stock_image_options *options) {
  uint8_t *bytes = build_stock(options);
  bool loaded;
  if (bytes == NULL) {
    return 0;
  }
  api.unload_game();
  clear_logs();
  declared_a_button = 0;
  loaded = load_bytes(bytes, STOCK_IMAGE_SIZE, "1");
  (void)free(bytes);
  clear_observations();
  controller_pressed = 0;
  api.set_audio_batch(audio_batch);
  api.set_audio(audio_sample);
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  return loaded ? 1 : 0;
}

static void check_stock_admission(const char *fixture_path) {
  stock_image_options options = stock_image_default_options();
  uint8_t *bytes = build_stock(&options);
  uint8_t *fixture = read_fixture(fixture_path);
  if (bytes == NULL || fixture == NULL) {
    REQUIRE(0, "admission control allocation");
    (void)free(bytes);
    (void)free(fixture);
    return;
  }
  api.unload_game();
  clear_logs();
  REQUIRE(!load_bytes(bytes, STOCK_IMAGE_SIZE, NULL),
          "1 MiB content refused without the opt-in");
  REQUIRE(!load_bytes(bytes, STOCK_IMAGE_SIZE, "0"),
          "1 MiB content refused when the opt-in is not 1");
  REQUIRE(log_count("THREEDEUCE_ADMISSION invalid-length") == (size_t)2,
          "1 MiB refusals without the opt-in name the length");
  REQUIRE(log_count("THREEDEUCE_STOCK ") == (size_t)0,
          "refusals without the opt-in log no stock start line");
  clear_logs();
  REQUIRE(load_bytes(bytes, STOCK_IMAGE_SIZE, "1"),
          "1 MiB content admitted with the opt-in");
  REQUIRE(log_count("THREEDEUCE_STOCK admitted size=1048576") == (size_t)1,
          "stock admission logs the fixed start line exactly once");
  REQUIRE(strstr(captured_logs, fixture_path) == NULL &&
              strchr(captured_logs, '/') == NULL,
          "the stock start line carries no path");
  api.unload_game();
  clear_logs();
  fixture[FIXTURE_SIZE - (size_t)1] ^= UINT8_C(1);
  REQUIRE(!load_bytes(fixture, FIXTURE_SIZE, "1") &&
              log_count("THREEDEUCE_ADMISSION invalid-content") == (size_t)1,
          "the opt-in does not admit a modified 512 KiB image");
  REQUIRE(log_count("THREEDEUCE_STOCK ") == (size_t)0,
          "the modified-content refusal logs no stock start line");
  (void)free(bytes);
  (void)free(fixture);
}

/* The guest ends in an unmapped write between fields 3 and 4. */
static void check_stock_held_frame(void) {
  /* The diagnostic's sound program with no input: the running guest produces
     PCM, all of it silent. */
  static const stock_image_word sound[] = {
      {UINT32_C(0x03301800), UINT32_C(0x9bff8023)},
      {UINT32_C(0x03301804), UINT32_C(0x9bfe8022)},
      {UINT32_C(0x03301808), UINT32_C(0x81c00000)}};
  stock_image_options options = stock_image_default_options();
  size_t run;
  size_t audio_at_stop;
  options.overrides = sound;
  options.override_count = sizeof(sound) / sizeof(sound[0]);
  if (!load_stock(&options)) {
    REQUIRE(0, "1 MiB content admitted with the opt-in");
    return;
  }
  REQUIRE(declared_a_button, "load declares the port-zero A descriptor");
  REQUIRE(log_count("THREEDEUCE_STOCK admitted size=1048576") == (size_t)1,
          "the opted-in stock load logs the start line once");
  for (run = (size_t)0; run < (size_t)3; run += (size_t)1) {
    api.run();
    REQUIRE(stock_picture_shown(), "stock-form list draws the authored picture");
  }
  keep_frame();
  REQUIRE(log_count("THREEDEUCE_STOP ") == (size_t)0,
          "guest still runs after three fields");
  api.run();
  REQUIRE(frame_is_kept(), "the stopping run sends the last good frame");
  audio_at_stop = seen.audio_frames;
  REQUIRE(audio_at_stop > (size_t)2000, "the running guest produces PCM");
  for (run = (size_t)4; run < (size_t)7; run += (size_t)1) {
    api.run();
    REQUIRE(frame_is_kept(), "runs after the stop repeat the last good frame");
  }
  REQUIRE(seen.frames == (size_t)7 && seen.input_polls == 7U,
          "a stopped session still sends video and polls input");
  /* Three fields of 735.735 frames each. */
  REQUIRE(seen.audio_frames == audio_at_stop + (size_t)2207 &&
              audio_is_silent_from(audio_at_stop),
          "only zero samples, at the field rate, after the stop");
  REQUIRE(log_count("THREEDEUCE_STOP reason=data-unmapped ") == (size_t)1,
          "guest stop logged once");
  REQUIRE(log_count("THREEDEUCE_VIDEO frames=3 last=drawn refusal=none\n") ==
              (size_t)1,
          "video line logged once after three frames");
  api.reset();
  clear_observations();
  api.run();
  REQUIRE(stock_picture_shown() && seen.audio_frames == (size_t)735,
          "reset leaves the stopped state");
  api.unload_game();
}

static bool RETRO_CALLCONV quiet_environment(unsigned command, void *data) {
  (void)command;
  (void)data;
  return false;
}

/* RetroArch on macOS sets such an environment again while a game is loaded. */
static void check_stock_environment_swap(void) {
  stock_image_options options = stock_image_default_options();
  size_t run;
  if (!load_stock(&options)) {
    REQUIRE(0, "admission for the environment swap");
    return;
  }
  api.set_environment(quiet_environment);
  for (run = (size_t)0; run < (size_t)5; run += (size_t)1) {
    api.run();
  }
  REQUIRE(log_count("THREEDEUCE_STOP reason=data-unmapped ") == (size_t)1,
          "stop logged after an environment without a logger");
  REQUIRE(log_count("THREEDEUCE_VIDEO frames=3 last=drawn refusal=none\n") ==
              (size_t)1,
          "video line logged after an environment without a logger");
  api.unload_game();
  api.set_environment(environment);
}

static void check_stock_no_frame(void) {
  stock_image_options options = stock_image_default_options();
  size_t run;
  options.first_delay = UINT32_C(0); /* Stops before field 1. */
  if (!load_stock(&options)) {
    REQUIRE(0, "admission for the early stop");
    return;
  }
  for (run = (size_t)0; run < (size_t)4; run += (size_t)1) {
    api.run();
    REQUIRE(frame_is_blank(), "no good frame sends blank");
  }
  REQUIRE(seen.frames == (size_t)4, "one video callback per run");
  REQUIRE(log_count("THREEDEUCE_VIDEO frames=0 last=none refusal=none\n") ==
              (size_t)1,
          "video line for a stop before any field");
  api.unload_game();
}

static void check_stock_late_refusal(void) {
  stock_image_options options = stock_image_default_options();
  size_t run;
  options.first_delay = UINT32_C(250000); /* Between fields 2 and 3. */
  options.second_delay = UINT32_C(110000);
  options.late_address = STOCK_ENTRY_PICTURE;
  options.late_value = STOCK_PICTURE_CONTROL | UINT32_C(0x00040000);
  if (!load_stock(&options)) {
    REQUIRE(0, "admission for the late refusal");
    return;
  }
  api.run();
  api.run();
  REQUIRE(stock_picture_shown(), "picture before the list turns invalid");
  /* This guest arms no sound program. */
  REQUIRE(seen.audio_frames == (size_t)1471 && audio_is_silent_from((size_t)0),
          "a running guest without sound gets silence at the field rate");
  keep_frame();
  api.run();
  REQUIRE(frame_is_blank() && log_count("THREEDEUCE_STOP ") == (size_t)0,
          "a refused list shows blank while the guest runs");
  for (run = (size_t)3; run < (size_t)6; run += (size_t)1) {
    api.run();
    REQUIRE(frame_is_kept(), "after the stop the last good frame returns");
  }
  REQUIRE(log_count("THREEDEUCE_VIDEO frames=2 last=control-bits "
                    "refusal=control-bits\n") == (size_t)1,
          "video line names the refusal");
  api.unload_game();
}

/* The guest changes one pixel pair between fields 1 and 2, then stops, so the
   held picture has to be the latest good one. */
static void check_stock_held_latest(void) {
  static uint32_t first[(size_t)EXPECTED_FRAME_WIDTH *
                        (size_t)EXPECTED_FRAME_HEIGHT];
  stock_image_options options = stock_image_default_options();
  size_t run;
  options.first_delay = UINT32_C(150000); /* Between fields 1 and 2. */
  options.second_delay = STOCK_DEFAULT_DELAY - options.first_delay;
  options.late_address = STOCK_BITMAP;
  options.late_value = (stock_image_pixel(13U, 14U, 15U) << 16U) |
                       stock_image_pixel(7U, 8U, 9U);
  if (!load_stock(&options)) {
    REQUIRE(0, "admission for the changed picture");
    return;
  }
  api.run();
  REQUIRE(stock_picture_shown(), "picture before the late write");
  (void)memcpy(first, last_frame, sizeof(first));
  api.run();
  REQUIRE(!frame_is_blank() &&
              memcmp(first, last_frame, sizeof(first)) != 0 &&
              log_count("THREEDEUCE_STOP ") == (size_t)0,
          "the second field shows the changed picture");
  keep_frame();
  for (run = (size_t)2; run < (size_t)6; run += (size_t)1) {
    api.run();
    REQUIRE(frame_is_kept(), "the latest good picture is held");
  }
  REQUIRE(log_count("THREEDEUCE_STOP reason=data-unmapped ") == (size_t)1,
          "the changed-picture guest stopped");
  api.unload_game();
}

int main(int argc, char **argv) {
  void *module;
  if (argc != 3) {
    (void)fprintf(stderr, "usage: libretro_preview_abi CORE FIXTURE\n");
    return 2;
  }
  module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (module == NULL) {
    (void)fprintf(stderr, "installed core could not be opened\n");
    return 1;
  }
  if (!load_api(module)) {
    (void)dlclose(module);
    return 1;
  }
  if (unsetenv("THREEDEUCE_PREVIEW_STOCK") != 0) {
    (void)fprintf(stderr, "environment could not be cleared\n");
    return 1;
  }
  api.set_environment(environment);
  api.set_video(video_refresh);
  api.set_audio(audio_sample);
  api.set_audio_batch(audio_batch);
  api.set_input_poll(input_poll);
  api.set_input_state(input_state);
  api.init();
  check_metadata();
  check_initial_rejections(argv[2]);
  check_game_admission(argv[2]);
  check_game_idle_and_prompt(argv[2]);
  check_game_hit(argv[2]);
  check_game_early_miss(argv[2]);
  check_game_no_press_miss(argv[2]);
  check_game_held(argv[2]);
  check_game_replacement_preserved(argv[2]);
  check_game_reset(argv[2]);
  check_game_scalar_audio(argv[2]);
  check_game_controller_removal(argv[2]);
  check_format_refusal(argv[2]);
  check_withheld_input_negative_control(argv[2]);
  check_replay_lifecycle(argv[2]);
  check_short_batch_consumption(argv[2]);
  check_stock_admission(argv[2]);
  check_stock_held_frame();
  check_stock_environment_swap();
  check_stock_no_frame();
  check_stock_late_refusal();
  check_stock_held_latest();
  api.deinit();
  REQUIRE(dlclose(module) == 0, "module unloads cleanly");
  if (failures != 0U) {
    (void)fprintf(stderr, "libretro ABI checks: %u failure(s)\n", failures);
    return 1;
  }
  (void)printf("libretro ABI checks: pass\n");
  return 0;
}
