#define _POSIX_C_SOURCE 200809L

#include "../fixtures/second_image.h"
#include "../fixtures/stock_image.h"
#include "../third_party/libretro/libretro.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_SIZE ((size_t)524288)
#define MAX_FRAMES ((size_t)512)
#define MAX_AUDIO_FRAMES ((size_t)524288)
#define EXPECTED_FRAME_WIDTH ((unsigned)320)
#define EXPECTED_FRAME_HEIGHT ((unsigned)240)
#define SCORE_ROWS ((size_t)5)
#define SCORE_COLUMNS ((size_t)16)
#define LIVES_ROWS ((size_t)5)
#define LIVES_COLUMNS ((size_t)8)
/* The marker is sampled across its full travel and the window across its full
   travel, both inclusive. */
#define MARKER_FIRST_X ((size_t)64)
#define MARKER_LAST_X ((size_t)(64 + 6 * 31 + 5))
#define WINDOW_FIRST_X ((size_t)64)
#define WINDOW_LAST_X ((size_t)(64 + 6 * 29 + 17))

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
  size_t marker_x[MAX_FRAMES];
  uint32_t marker_colour[MAX_FRAMES];
  size_t window_x[MAX_FRAMES];
  size_t window_runs[MAX_FRAMES];
  uint32_t background[MAX_FRAMES];
  uint32_t outside[MAX_FRAMES];
  uint32_t score[MAX_FRAMES][SCORE_ROWS][SCORE_COLUMNS];
  uint32_t lives[MAX_FRAMES][LIVES_ROWS][LIVES_COLUMNS];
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
static size_t first_audible_index(size_t start);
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
    size_t x;
    seen.marker_x[frame_index] = (size_t)0;
    seen.marker_colour[frame_index] = UINT32_C(0);
    for (x = MARKER_FIRST_X; x <= MARKER_LAST_X; x += (size_t)1) {
      uint32_t colour =
          pixels[(size_t)120 * stride + x] & UINT32_C(0x00ffffff);
      if (colour == (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff)) ||
          colour == (SECOND_HIT_COLOUR & UINT32_C(0x00ffffff)) ||
          colour == (SECOND_MISS_COLOUR & UINT32_C(0x00ffffff)) ||
          colour == (SECOND_OVER_COLOUR & UINT32_C(0x00ffffff))) {
        seen.marker_x[frame_index] = x;
        seen.marker_colour[frame_index] = colour;
        break;
      }
    }
    seen.window_x[frame_index] = (size_t)0;
    seen.window_runs[frame_index] = (size_t)0;
    {
      /* The window is drawn on row 116. Count its colour runs across the whole
         row so a wrapped duplicate left of the target cannot hide; the run
         start is recorded only when the frame shows exactly one. */
      size_t run_start = (size_t)0;
      int in_run = 0;
      for (x = (size_t)0; x < (size_t)EXPECTED_FRAME_WIDTH; x += (size_t)1) {
        int is_window =
            (pixels[(size_t)116 * stride + x] & UINT32_C(0x00ffffff)) ==
            (SECOND_WINDOW_COLOUR & UINT32_C(0x00ffffff));
        if (is_window && !in_run) {
          run_start = x;
          seen.window_runs[frame_index] += (size_t)1;
          in_run = 1;
        } else if (!is_window) {
          in_run = 0;
        }
      }
      if (seen.window_runs[frame_index] == (size_t)1) {
        seen.window_x[frame_index] = run_start;
      }
    }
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
    for (row = (size_t)0; row < LIVES_ROWS; row += (size_t)1) {
      for (column = (size_t)0; column < LIVES_COLUMNS; column += (size_t)1) {
        seen.lives[frame_index][row][column] =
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

static int second_pixel_is(size_t frame_number, size_t x, size_t y,
                           uint32_t expected) {
  size_t index;
  uint32_t wanted = expected & UINT32_C(0x00ffffff);
  if (frame_number == (size_t)0 || frame_number > seen.frames) {
    return 0;
  }
  index = frame_number - (size_t)1;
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
      return seen.lives[index][y - (size_t)16][x - (size_t)296] == wanted;
    }
  }
  return 0;
}

/* rows is five top-to-bottom 3-character rows; '1' is the lit colour. */
static const char GLYPH_ZERO[] = "111101101101111";
static const char GLYPH_ONE[] = "010110010010111";
static const char GLYPH_TWO[] = "111001111100111";
static const char GLYPH_THREE[] = "111001111001111";

static int second_glyph_is(size_t frame_number, size_t x, const char *rows,
                           uint32_t lit, uint32_t unlit) {
  size_t row;
  size_t column;
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    for (column = (size_t)0; column < (size_t)3; column += (size_t)1) {
      uint32_t expected = rows[row * (size_t)3 + column] == '1' ? lit : unlit;
      if (!second_pixel_is(frame_number, x + column, (size_t)16 + row,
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
  {
    uint8_t *expected = (uint8_t *)malloc(FIXTURE_SIZE);
    REQUIRE(expected != NULL, "authored fixture expectation allocation");
    if (expected != NULL) {
      second_image_build(expected, FIXTURE_SIZE);
      REQUIRE(memcmp(bytes, expected, FIXTURE_SIZE) == 0,
              "the fixture file is the authored second image");
      (void)free(expected);
    }
  }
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

static void check_second_admission(const char *fixture_path) {
  size_t index;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "authored fixture admission");
    return;
  }
  /* The stock start line is stock-only: an authored admission must not log
     it, even though it also succeeds. Asserted before any clear_logs(). */
  REQUIRE(log_count("THREEDEUCE_STOCK ") == (size_t)0,
          "an authored admission logs no stock start line");
  check_unsupported_abi();
  api.reset();
  clear_observations();
  controller_pressed = 0;
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
  for (index = (size_t)0; index < (size_t)7; index += (size_t)1) {
    api.run();
  }
  REQUIRE(seen.frames == (size_t)7, "one video callback per field");
  REQUIRE(seen.marker_x[0] == (size_t)64 &&
              seen.marker_colour[0] ==
                  (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff)),
          "frame 1 marker is the blue charge marker at 64");
  REQUIRE(seen.window_x[0] == (size_t)160,
          "frame 1 window is the amber window at 160");
  REQUIRE(second_pixel_is((size_t)1, (size_t)0, (size_t)0,
                          UINT32_C(0xFF000000)),
          "frame 1 background is black");
  REQUIRE(second_pixel_is((size_t)1, (size_t)28, (size_t)20,
                          UINT32_C(0xFFFFFFFF)) &&
              second_pixel_is((size_t)1, (size_t)29, (size_t)20,
                              UINT32_C(0xFFFFFFFF)) &&
              second_pixel_is((size_t)1, (size_t)30, (size_t)20,
                              UINT32_C(0xFFFFFFFF)),
          "frame 1 score 0 bottom row is white at x=28..30");
  REQUIRE(second_pixel_is((size_t)1, (size_t)300, (size_t)20,
                          UINT32_C(0xFFFFFFFF)) &&
              second_pixel_is((size_t)1, (size_t)301, (size_t)20,
                              UINT32_C(0xFFFFFFFF)) &&
              second_pixel_is((size_t)1, (size_t)302, (size_t)20,
                              UINT32_C(0xFFFFFFFF)),
          "frame 1 lives 3 bottom row is white at x=300..302");
  REQUIRE(audio_is_silent_from((size_t)0), "first fields are silent");
  REQUIRE(strstr(captured_logs,
                 "THREEDEUCE_STARTUP frame=blue tick=208542") != NULL,
          "guest-derived startup marker logged after pixel verification");
  REQUIRE(strstr(captured_logs, fixture_path) == NULL,
          "core startup and refusal logs omit host paths");
  for (index = (size_t)0; index < seen.frames; index += (size_t)1) {
    REQUIRE(seen.window_runs[index] == (size_t)1,
            "each admission frame shows exactly one amber window run");
  }
  api.unload_game();
}

static void start_second_fields(void) {
  api.reset();
  clear_observations();
  controller_pressed = 0;
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
}

static void run_second_fields(size_t fields) {
  size_t index;
  size_t base = seen.frames;
  for (index = (size_t)0; index < fields; index += (size_t)1) {
    api.run();
  }
  REQUIRE(seen.frames == base + fields, "one video callback per field");
  REQUIRE(seen.bad_video == 0U, "video geometry and byte pitch");
  REQUIRE(seen.bad_audio == 0U, "bounded audio callback input");
  REQUIRE(seen.input_polls == seen.frames,
          "input polled once on every run");
  REQUIRE(seen.input_reads == seen.frames,
          "port-zero A sampled once per run");
  REQUIRE(seen.read_before_poll == 0U, "input poll precedes input read");
  REQUIRE(seen.wrong_input_query == 0U, "only port-zero RetroPad A queried");
  for (index = base; index < seen.frames; index += (size_t)1) {
    REQUIRE(seen.window_runs[index] == (size_t)1,
            "each frame shows exactly one amber window run");
  }
}

static int marker_colour_is(size_t frame_number, uint32_t expected) {
  if (frame_number == (size_t)0 || frame_number > seen.frames) {
    return 0;
  }
  return seen.marker_colour[frame_number - (size_t)1] ==
         (expected & UINT32_C(0x00ffffff));
}

/* Press at frame 2 and release inside the band at frame 22: the hit is drawn
   at frame 23. */
static void run_to_hit_result(void) {
  start_second_fields();
  run_second_fields((size_t)1);
  controller_pressed = 1;
  run_second_fields((size_t)1);
  run_second_fields((size_t)19);
  controller_pressed = 0;
  run_second_fields((size_t)1);
  run_second_fields((size_t)1);
}

/* Press at frame 2 and release outside the band at frame 21: the miss is
   drawn at frame 22. */
static void run_to_miss_result(void) {
  start_second_fields();
  run_second_fields((size_t)1);
  controller_pressed = 1;
  run_second_fields((size_t)1);
  run_second_fields((size_t)18);
  controller_pressed = 0;
  run_second_fields((size_t)1);
  run_second_fields((size_t)1);
}

/* Three misses with the witness's pacing: RUN_OVER is drawn at frame 46. */
static void run_to_run_over(void) {
  start_second_fields();
  run_second_fields((size_t)1);
  controller_pressed = 1;
  run_second_fields((size_t)1);
  controller_pressed = 0;
  run_second_fields((size_t)14);
  controller_pressed = 1;
  run_second_fields((size_t)1);
  controller_pressed = 0;
  run_second_fields((size_t)14);
  controller_pressed = 1;
  run_second_fields((size_t)1);
  controller_pressed = 0;
  run_second_fields((size_t)14);
}

static void check_second_charge(const char *fixture_path) {
  static const size_t expected_marker[] = {
      (size_t)64, (size_t)64, (size_t)64,  (size_t)70, (size_t)76,
      (size_t)82, (size_t)88, (size_t)94,  (size_t)100, (size_t)106};
  size_t index;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the charge");
    return;
  }
  start_second_fields();
  run_second_fields((size_t)1);
  controller_pressed = 1;
  run_second_fields((size_t)9);
  for (index = (size_t)0;
       index < sizeof(expected_marker) / sizeof(expected_marker[0]);
       index += (size_t)1) {
    REQUIRE(seen.marker_x[index] == expected_marker[index],
            "the charge marker advances six pixels per field");
    REQUIRE(seen.marker_colour[index] ==
                (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff)),
            "the charge marker stays the marker colour");
  }
  REQUIRE(second_glyph_is((size_t)10, (size_t)28, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the charge leaves score 0");
  REQUIRE(second_glyph_is((size_t)10, (size_t)300, GLYPH_THREE,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the charge leaves lives 3");
  REQUIRE(audio_is_silent_from((size_t)0), "the charge is silent");
  api.unload_game();
}

static void check_second_hit(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the hit frame");
    return;
  }
  run_to_hit_result();
  REQUIRE(marker_colour_is((size_t)23, SECOND_HIT_COLOUR),
          "frame 23 is the hit colour");
  REQUIRE(seen.marker_x[22] == (size_t)184,
          "the hit marker is at charge 20");
  REQUIRE(second_glyph_is((size_t)23, (size_t)28, GLYPH_ONE,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the hit score renders the digit 1");
  REQUIRE(second_glyph_is((size_t)23, (size_t)300, GLYPH_THREE,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the hit leaves lives 3");
  REQUIRE(seen.window_x[22] == (size_t)184,
          "the frozen window is at position 20");
  run_second_fields((size_t)17);
  cue_start = first_audible_index(seen.frame_audio_totals[22]);
  REQUIRE(cue_start > seen.frame_audio_totals[22],
          "the hit cue starts after the result frame's audio boundary");
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the hit cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)25, (size_t)10),
          "the hit cue is 4000 ascending pairs with silence after it");
  api.unload_game();
}

static void check_second_miss(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the miss frame");
    return;
  }
  run_to_miss_result();
  REQUIRE(marker_colour_is((size_t)22, SECOND_MISS_COLOUR),
          "frame 22 is the miss colour");
  REQUIRE(seen.marker_x[21] == (size_t)178,
          "the miss marker is at charge 19");
  REQUIRE(second_glyph_is((size_t)22, (size_t)28, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the miss leaves score 0");
  REQUIRE(second_glyph_is((size_t)22, (size_t)300, GLYPH_TWO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the miss renders lives 2");
  REQUIRE(seen.window_x[21] == (size_t)190,
          "the frozen window is at position 21");
  run_second_fields((size_t)18);
  cue_start = first_audible_index(seen.frame_audio_totals[21]);
  REQUIRE(cue_start > seen.frame_audio_totals[21],
          "the miss cue starts after the result frame's audio boundary");
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the miss cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)50, (size_t)100),
          "the miss cue is 4000 descending pairs with silence after it");
  api.unload_game();
}

static void check_second_lives_run_over(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the run-over");
    return;
  }
  run_to_run_over();
  REQUIRE(marker_colour_is((size_t)34, SECOND_MISS_COLOUR),
          "the third miss result shows the miss colour");
  REQUIRE(marker_colour_is((size_t)46, SECOND_OVER_COLOUR),
          "frame 46 shows the run-over colour");
  REQUIRE(second_glyph_is((size_t)46, (size_t)300, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the run-over renders lives 0");
  REQUIRE(second_glyph_is((size_t)46, (size_t)28, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the run-over leaves score 0");
  REQUIRE(seen.window_x[45] == (size_t)214,
          "the run-over window is frozen at position 25");
  run_second_fields((size_t)2);
  REQUIRE(marker_colour_is((size_t)48, SECOND_OVER_COLOUR),
          "the run-over colour holds");
  REQUIRE(seen.window_x[47] == seen.window_x[45],
          "the run-over window stays put");
  api.unload_game();
}

static void check_second_restart(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the restart");
    return;
  }
  run_to_run_over();
  controller_pressed = 1;
  run_second_fields((size_t)29);
  REQUIRE(marker_colour_is((size_t)75, SECOND_OVER_COLOUR),
          "29 held latches do not restart");
  run_second_fields((size_t)1);
  REQUIRE(marker_colour_is((size_t)76, SECOND_OVER_COLOUR),
          "the restart threshold is not crossed early");
  run_second_fields((size_t)1);
  REQUIRE(seen.marker_x[76] == (size_t)64,
          "the restart returns the marker to charge 0");
  REQUIRE(marker_colour_is((size_t)77, SECOND_MARKER_COLOUR),
          "the restart returns the marker colour");
  REQUIRE(seen.window_x[76] == (size_t)160,
          "the restart returns the window to position 16");
  REQUIRE(second_glyph_is((size_t)77, (size_t)28, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)) &&
              second_glyph_is((size_t)77, (size_t)300, GLYPH_THREE,
                              UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the restart redraws score 0 and lives 3");
  REQUIRE(audio_is_silent_from(seen.frame_audio_totals[76]),
          "the restart fields are silent");
  api.unload_game();
}

static void check_second_reset(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the reset");
    return;
  }
  run_to_hit_result();
  REQUIRE(marker_colour_is((size_t)23, SECOND_HIT_COLOUR),
          "the session scores before the reset");
  REQUIRE(second_glyph_is((size_t)23, (size_t)28, GLYPH_ONE,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the session scores 1 before the reset");
  clear_logs();
  api.reset();
  clear_observations();
  controller_pressed = 0;
  api.run();
  REQUIRE(seen.frames == (size_t)1, "the reset runs one field");
  REQUIRE(seen.marker_x[0] == (size_t)64 &&
              marker_colour_is((size_t)1, SECOND_MARKER_COLOUR),
          "the reset returns the marker to charge 0");
  REQUIRE(seen.window_x[0] == (size_t)160,
          "the reset returns the window to position 16");
  REQUIRE(second_glyph_is((size_t)1, (size_t)28, GLYPH_ZERO,
                          UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)) &&
              second_glyph_is((size_t)1, (size_t)300, GLYPH_THREE,
                              UINT32_C(0xFFFFFFFF), UINT32_C(0xFF000000)),
          "the reset redraws score 0 and lives 3");
  REQUIRE(seen.audio_frames == (size_t)735 && audio_is_silent_from((size_t)0),
          "the reset field carries 735 silent audio frames");
  REQUIRE(log_count("THREEDEUCE_ADMISSION") == (size_t)0,
          "the reset does not reload the content");
  api.unload_game();
}

static void check_second_replacement_preserved(const char *fixture_path) {
  size_t cue_start;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the refused replacement");
    return;
  }
  run_to_hit_result();
  REQUIRE(seen.frames == (size_t)23,
          "the hit session runs to frame 23");
  REQUIRE(marker_colour_is((size_t)23, SECOND_HIT_COLOUR),
          "frame 23 is the hit colour before the replacement");
  keep_frame();
  REQUIRE(load_mutated_fixture(fixture_path),
          "a same-size modified replacement is refused");
  REQUIRE(seen.frames == (size_t)23,
          "the refused replacement runs no fields");
  REQUIRE(frame_is_kept(),
          "the refused replacement leaves the last good frame untouched");
  run_second_fields((size_t)17);
  REQUIRE(seen.frames == (size_t)40,
          "the running session continues from frame 23 to frame 40");
  REQUIRE(marker_colour_is((size_t)23, SECOND_HIT_COLOUR),
          "the result frame is unchanged after the refusal");
  REQUIRE(marker_colour_is((size_t)35, SECOND_MARKER_COLOUR),
          "the next idle frame is unaffected");
  cue_start = first_audible_index(seen.frame_audio_totals[22]);
  REQUIRE(audio_is_silent_range((size_t)0, cue_start),
          "every sample before the continued hit cue is zero");
  REQUIRE(pcm_is_cue(cue_start, (size_t)25, (size_t)10),
          "the hit cue plays in the continued session");
  api.unload_game();
}

static void check_second_scalar_audio(const char *fixture_path) {
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for the scalar audio control");
    return;
  }
  api.set_audio_batch(NULL);
  api.set_audio(audio_sample);
  start_second_fields();
  run_second_fields((size_t)7);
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

static void check_second_controller_removal(const char *fixture_path) {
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
  REQUIRE(seen.marker_x[6] == (size_t)64 &&
              marker_colour_is((size_t)7, SECOND_MARKER_COLOUR),
          "frame 7 is the marker colour without a controller");
  REQUIRE(audio_is_silent_from((size_t)0),
          "controller removal leaves audio silent");
  REQUIRE(seen.bad_video == 0U && seen.bad_audio == 0U,
          "controller removal keeps the callbacks bounded");
  api.unload_game();
  api.set_controller(0U, RETRO_DEVICE_JOYPAD);
}

static void check_withheld_input_negative_control(const char *fixture_path) {
  size_t frame_number;
  size_t window_min = WINDOW_LAST_X;
  size_t window_max = WINDOW_FIRST_X;
  int moved = 0;
  int unexpected = 0;
  if (!load_fixture_path(fixture_path, 1)) {
    REQUIRE(0, "fixture admission for withheld-input negative control");
    return;
  }
  start_second_fields();
  run_second_fields((size_t)73);
  REQUIRE(seen.marker_x[0] == (size_t)64 &&
              marker_colour_is((size_t)1, SECOND_MARKER_COLOUR),
          "withheld A leaves frame 1 at the marker colour");
  for (frame_number = (size_t)1; frame_number <= seen.frames;
       frame_number += (size_t)1) {
    size_t index = frame_number - (size_t)1;
    if (seen.marker_x[index] != (size_t)64 ||
        seen.marker_colour[index] !=
            (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff))) {
      unexpected = 1;
    }
    if (seen.window_x[index] < WINDOW_FIRST_X ||
        seen.window_x[index] > (size_t)(64 + 6 * 29)) {
      unexpected = 1;
    }
    if (seen.window_x[index] > window_max) {
      window_max = seen.window_x[index];
    }
    if (seen.window_x[index] < window_min) {
      window_min = seen.window_x[index];
    }
    if (seen.window_x[index] != (size_t)160) {
      moved = 1;
    }
  }
  REQUIRE(!unexpected,
          "withheld A never shows a hit, miss or run-over colour");
  REQUIRE(moved, "the window advances with no press");
  REQUIRE(window_max >= (size_t)(64 + 6 * 28) &&
              window_min <= (size_t)(64 + 6 * 2),
          "the window bounces at both ends");
  REQUIRE(audio_is_silent_from((size_t)0),
          "withheld A is silent for the whole run");
  api.unload_game();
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
  REQUIRE(seen.frames == (size_t)1 && seen.marker_x[0] == (size_t)64 &&
              seen.marker_colour[0] ==
                  (SECOND_MARKER_COLOUR & UINT32_C(0x00ffffff)) &&
              seen.window_x[0] == (size_t)160 &&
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

/* The first non-zero stereo pair at or after start, or audio_frames. */
static size_t first_audible_index(size_t start) {
  size_t index = start;
  while (index < seen.audio_frames && seen.left[index] == 0 &&
         seen.right[index] == 0) {
    index += (size_t)1;
  }
  return index;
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
  check_second_admission(argv[2]);
  check_second_charge(argv[2]);
  check_second_hit(argv[2]);
  check_second_miss(argv[2]);
  check_second_lives_run_over(argv[2]);
  check_second_restart(argv[2]);
  check_second_reset(argv[2]);
  check_second_replacement_preserved(argv[2]);
  check_second_scalar_audio(argv[2]);
  check_second_controller_removal(argv[2]);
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
