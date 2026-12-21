#include "../fixtures/second_image.h"
#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECOND_PACKET_ADDR UINT32_C(0x00001000)
#define SECOND_CANARY_ADDR UINT32_C(0x00001004)
#define SECOND_STATE_ADDR UINT32_C(0x00001100)
#define SECOND_SCORE_ADDR UINT32_C(0x00001104)
#define SECOND_LIVES_ADDR UINT32_C(0x00001108)
#define SECOND_CHARGE_ADDR UINT32_C(0x0000110c)
#define SECOND_WINDOW_ADDR UINT32_C(0x00001110)
#define SECOND_DIR_ADDR UINT32_C(0x00001114)
/* 0x1118 holds the latched pressed state for this field; the guest keeps the
   previous value in a register for edge detection, so the word is not a
   "previous pressed" value. */
#define SECOND_PRESSED_ADDR UINT32_C(0x00001118)
#define SECOND_RESULT_ADDR UINT32_C(0x0000111c)
#define SECOND_RESTART_ADDR UINT32_C(0x00001120)
#define SECOND_RESTART_COUNT_ADDR UINT32_C(0x00001124)
#define SECOND_CUE_COUNT_ADDR UINT32_C(0x00001128)
#define SECOND_CUE_PHASE_ADDR UINT32_C(0x0000112c)
#define SECOND_CUE_KIND_ADDR UINT32_C(0x00001130)
#define SECOND_FIRST_FIELD UINT64_C(208542)
#define SECOND_MAX_FRAMES ((size_t)256)
#define SECOND_MAX_SAMPLES ((size_t)262144)
#define SECOND_MARKER_COLUMNS ((size_t)192)
#define SECOND_SCORE_COLUMNS ((size_t)16)
#define SECOND_LIVES_COLUMNS ((size_t)8)

#define BLACK UINT32_C(0xff000000)
#define WHITE UINT32_C(0xffffffff)

/* 3x5 glyph rows, one 15-character string per digit. */
#define GLYPH_ZERO "111101101101111"
#define GLYPH_ONE "010110010010111"
#define GLYPH_THREE "111001111001111"

typedef struct second_observations {
  size_t frames;
  uint64_t frame_ticks[SECOND_MAX_FRAMES];
  uint32_t marker_row[SECOND_MAX_FRAMES][SECOND_MARKER_COLUMNS];
  uint32_t window_row[SECOND_MAX_FRAMES][SECOND_MARKER_COLUMNS];
  size_t window_runs[SECOND_MAX_FRAMES];
  uint32_t background[SECOND_MAX_FRAMES];
  uint32_t outside[SECOND_MAX_FRAMES];
  uint32_t score[SECOND_MAX_FRAMES][5][SECOND_SCORE_COLUMNS];
  uint32_t lives[SECOND_MAX_FRAMES][5][SECOND_LIVES_COLUMNS];
  size_t samples;
  uint64_t sample_ticks[SECOND_MAX_SAMPLES];
  int16_t left[SECOND_MAX_SAMPLES];
  int16_t right[SECOND_MAX_SAMPLES];
  uint32_t sample_rate;
  int overflow;
} second_observations;

static second_observations seen;
static second_observations split_seen;
static unsigned failures;

#define REQUIRE(condition, label)                                             \
  do {                                                                        \
    if (!(condition)) {                                                       \
      (void)fprintf(stderr, "FAIL: %s\n", (label));                           \
      failures += 1U;                                                         \
    }                                                                         \
  } while (0)

static uint64_t field_tick(uint64_t frame) {
  return (frame * UINT64_C(12512500000) + UINT64_C(59999)) / UINT64_C(60000);
}

static void observe_frame(void *context, uint64_t tick, const uint32_t *pixels,
                          uint32_t width, uint32_t height,
                          size_t stride_pixels) {
  second_observations *observations = (second_observations *)context;
  size_t frame_index = observations->frames;
  size_t row;
  size_t column;
  if (width != MACHINE_FRAME_WIDTH || height != MACHINE_FRAME_HEIGHT ||
      stride_pixels != (size_t)320 || pixels == NULL ||
      frame_index >= SECOND_MAX_FRAMES) {
    observations->overflow = 1;
    return;
  }
  observations->frame_ticks[frame_index] = tick;
  for (column = (size_t)0; column < SECOND_MARKER_COLUMNS;
       column += (size_t)1) {
    observations->marker_row[frame_index][column] =
        pixels[(size_t)120 * stride_pixels + (size_t)64 + column];
    observations->window_row[frame_index][column] =
        pixels[(size_t)116 * stride_pixels + (size_t)64 + column];
  }
  {
    /* The window is drawn on row 116. Count its colour runs across the whole
       row so a wrapped duplicate left of the target is visible here. */
    size_t x;
    size_t runs = (size_t)0;
    int in_run = 0;
    for (x = (size_t)0; x < (size_t)width; x += (size_t)1) {
      int is_window =
          (pixels[(size_t)116 * stride_pixels + x] & UINT32_C(0x00ffffff)) ==
          (SECOND_WINDOW_COLOUR & UINT32_C(0x00ffffff));
      if (is_window && !in_run) {
        runs += (size_t)1;
        in_run = 1;
      } else if (!is_window) {
        in_run = 0;
      }
    }
    observations->window_runs[frame_index] = runs;
  }
  observations->background[frame_index] = pixels[(size_t)0];
  observations->outside[frame_index] =
      pixels[(size_t)120 * stride_pixels + (size_t)32];
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    for (column = (size_t)0; column < SECOND_SCORE_COLUMNS;
         column += (size_t)1) {
      observations->score[frame_index][row][column] =
          pixels[((size_t)16 + row) * stride_pixels + (size_t)16 + column];
    }
    for (column = (size_t)0; column < SECOND_LIVES_COLUMNS;
         column += (size_t)1) {
      observations->lives[frame_index][row][column] =
          pixels[((size_t)16 + row) * stride_pixels + (size_t)296 + column];
    }
  }
  observations->frames += (size_t)1;
}

static void observe_pcm(void *context, uint64_t tick, int16_t left,
                        int16_t right, uint32_t sample_rate) {
  second_observations *observations = (second_observations *)context;
  size_t sample_index = observations->samples;
  if (sample_index >= SECOND_MAX_SAMPLES) {
    observations->overflow = 1;
    return;
  }
  observations->sample_ticks[sample_index] = tick;
  observations->left[sample_index] = left;
  observations->right[sample_index] = right;
  observations->sample_rate = sample_rate;
  observations->samples += (size_t)1;
}

static machine_sinks make_sinks(second_observations *observations) {
  machine_sinks sinks;
  sinks.frame = observe_frame;
  sinks.pcm = observe_pcm;
  sinks.context = observations;
  return sinks;
}

static int read_word(machine *instance, uint32_t address, uint32_t expected) {
  uint32_t actual = UINT32_C(0);
  return machine_inspect_word(instance, address, &actual) == MACHINE_STATUS_OK &&
         actual == expected;
}

static uint32_t read_value(machine *instance, uint32_t address) {
  uint32_t actual = UINT32_C(0);
  if (machine_inspect_word(instance, address, &actual) != MACHINE_STATUS_OK) {
    return UINT32_C(0xffffffff);
  }
  return actual;
}

static void put_word(uint8_t *image, size_t offset, uint32_t value) {
  image[offset] = (uint8_t)(value >> 24U);
  image[offset + (size_t)1] = (uint8_t)(value >> 16U);
  image[offset + (size_t)2] = (uint8_t)(value >> 8U);
  image[offset + (size_t)3] = (uint8_t)value;
}

static int advance_to(machine *instance, uint64_t target,
                      second_observations *observations) {
  machine_stop stop;
  uint64_t current = machine_ticks(instance);
  machine_sinks sinks = make_sinks(observations);
  if (target < current || target - current >= UINT64_C(10000000)) {
    return 0;
  }
  return machine_advance_observed(instance, target - current, NULL, NULL,
                                  &sinks, &stop) == MACHINE_STATUS_BUDGET &&
         stop.tick == target;
}

static int advance_split_to(machine *instance, uint64_t target,
                            second_observations *observations) {
  static const uint64_t chunks[] = {UINT64_C(1), UINT64_C(17),
                                    UINT64_C(12345), UINT64_C(4096),
                                    UINT64_C(65537)};
  machine_sinks sinks = make_sinks(observations);
  size_t chunk_index = (size_t)0;
  machine_stop stop;
  while (machine_ticks(instance) < target) {
    uint64_t remaining = target - machine_ticks(instance);
    uint64_t amount = chunks[chunk_index %
                             (sizeof(chunks) / sizeof(chunks[0]))];
    if (amount > remaining) {
      amount = remaining;
    }
    if (machine_advance_observed(instance, amount, NULL, NULL, &sinks, &stop) !=
            MACHINE_STATUS_BUDGET ||
        stop.tick != machine_ticks(instance)) {
      return 0;
    }
    chunk_index += (size_t)1;
  }
  return machine_ticks(instance) == target;
}

static int same_observations(const second_observations *left,
                             const second_observations *right) {
  size_t index;
  size_t row;
  size_t column;
  if (left->frames != right->frames || left->samples != right->samples ||
      left->sample_rate != right->sample_rate ||
      left->overflow != right->overflow) {
    return 0;
  }
  for (index = (size_t)0; index < left->frames; index += (size_t)1) {
    if (left->frame_ticks[index] != right->frame_ticks[index] ||
        left->background[index] != right->background[index] ||
        left->outside[index] != right->outside[index] ||
        left->window_runs[index] != right->window_runs[index]) {
      return 0;
    }
    for (column = (size_t)0; column < SECOND_MARKER_COLUMNS;
         column += (size_t)1) {
      if (left->marker_row[index][column] !=
          right->marker_row[index][column] ||
          left->window_row[index][column] !=
              right->window_row[index][column]) {
        return 0;
      }
    }
    for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
      for (column = (size_t)0; column < SECOND_SCORE_COLUMNS;
           column += (size_t)1) {
        if (left->score[index][row][column] !=
            right->score[index][row][column]) {
          return 0;
        }
      }
      for (column = (size_t)0; column < SECOND_LIVES_COLUMNS;
           column += (size_t)1) {
        if (left->lives[index][row][column] !=
            right->lives[index][row][column]) {
          return 0;
        }
      }
    }
  }
  for (index = (size_t)0; index < left->samples; index += (size_t)1) {
    if (left->sample_ticks[index] != right->sample_ticks[index] ||
        left->left[index] != right->left[index] ||
        left->right[index] != right->right[index]) {
      return 0;
    }
  }
  return 1;
}

static machine *new_second_machine(const uint8_t *image) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_load_firmware(instance, image, SECOND_IMAGE_SIZE) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

static uint32_t marker_at(const second_observations *observations,
                          size_t frame, uint32_t charge) {
  size_t column;
  if (frame >= observations->frames || charge > SECOND_CHARGE_MAX) {
    return UINT32_C(0xffffffff);
  }
  column = (size_t)6 * charge + (size_t)2;
  if (column >= SECOND_MARKER_COLUMNS) {
    return UINT32_C(0xffffffff);
  }
  return observations->marker_row[frame][column];
}

static uint32_t window_at(const second_observations *observations,
                          size_t frame, uint32_t window) {
  size_t column;
  if (frame >= observations->frames || window > SECOND_WINDOW_MAX) {
    return UINT32_C(0xffffffff);
  }
  column = (size_t)6 * window + (size_t)2;
  if (column >= SECOND_MARKER_COLUMNS) {
    return UINT32_C(0xffffffff);
  }
  return observations->window_row[frame][column];
}

static int silent_before(const second_observations *observations,
                         uint64_t through_tick) {
  size_t index;
  for (index = (size_t)0; index < observations->samples; index += (size_t)1) {
    if (observations->sample_ticks[index] <= through_tick &&
        (observations->left[index] != 0 || observations->right[index] != 0)) {
      return 0;
    }
  }
  return 1;
}

static int silent_after(const second_observations *observations,
                        uint64_t through_tick) {
  size_t index;
  for (index = (size_t)0; index < observations->samples; index += (size_t)1) {
    if (observations->sample_ticks[index] > through_tick &&
        (observations->left[index] != 0 || observations->right[index] != 0)) {
      return 0;
    }
  }
  return 1;
}

/* Checks a cue that begins after after_tick and ends before through_tick:
   exactly 4000 non-zero pairs, both channels equal, the documented half-period
   runs, first +4096 and last -4096, and silence on every sample outside the
   cue. kind 1 is the hit cue (25 then 10); kind 2 is the miss cue (50 then
   100). */
static int cue_matches(const second_observations *observations,
                       uint64_t after_tick, uint64_t through_tick,
                       uint32_t kind) {
  size_t index;
  size_t count = (size_t)0;
  size_t position = (size_t)0;
  int16_t first = 0;
  int16_t last = 0;
  int ok = 1;
  for (index = (size_t)0; index < observations->samples;
       index += (size_t)1) {
    int16_t sample = observations->left[index];
    if (observations->sample_ticks[index] <= after_tick ||
        observations->sample_ticks[index] > through_tick) {
      if (observations->left[index] != 0 || observations->right[index] != 0) {
        ok = 0;
      }
      continue;
    }
    if (sample == 0 && observations->right[index] == 0) {
      continue;
    }
    if (observations->left[index] != observations->right[index]) {
      ok = 0;
    }
    if (count == (size_t)0) {
      first = sample;
    }
    last = sample;
    {
      size_t half = kind == UINT32_C(1)
                        ? (position < (size_t)2000 ? (size_t)25 : (size_t)10)
                        : (position < (size_t)2000 ? (size_t)50 : (size_t)100);
      size_t within = position < (size_t)2000 ? position
                                              : position - (size_t)2000;
      int16_t expected = (within / half) % (size_t)2 == (size_t)0
                             ? INT16_C(4096)
                             : INT16_C(-4096);
      if (sample != expected) {
        ok = 0;
      }
    }
    count += (size_t)1;
    position += (size_t)1;
  }
  return ok && count == (size_t)4000 && first == INT16_C(4096) &&
         last == INT16_C(-4096);
}

static int second_glyph_is(const uint32_t *field, size_t stride, size_t base,
                           const char *rows) {
  size_t row;
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    size_t column;
    for (column = (size_t)0; column < (size_t)3; column += (size_t)1) {
      uint32_t expected = rows[row * (size_t)3 + column] == '1' ? WHITE
                                                                : BLACK;
      if (field[row * stride + base + column] != expected) {
        return 0;
      }
    }
  }
  return 1;
}

/* The 3x5 glyph table, one 15-character row string per digit. */
static const char *const second_glyph_rows[10] = {
    GLYPH_ZERO,        GLYPH_ONE,         "111001111100111",
    "111001111001111", "101101111001001", "111100111001111",
    "111100111101111", "111001010010010", "111101111101111",
    "111101111001111"};

/* Checks the exact lit pixels of a right-aligned, leading-zero-suppressed
   field for a value that fits the field's digit capacity. */
static int field_is(const uint32_t *field, size_t stride, size_t width,
                    uint32_t value) {
  size_t digits = (size_t)1;
  uint32_t remaining = value;
  size_t row;
  size_t column;
  while (remaining >= UINT32_C(10)) {
    remaining /= UINT32_C(10);
    digits += (size_t)1;
  }
  if (digits * (size_t)4 > width) {
    return 0;
  }
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    for (column = (size_t)0; column < width; column += (size_t)1) {
      int lit = 0;
      size_t position;
      for (position = (size_t)0; position < digits; position += (size_t)1) {
        size_t start = width - (digits - position) * (size_t)4;
        if (column >= start && column < start + (size_t)3) {
          uint32_t divisor = UINT32_C(1);
          uint32_t digit;
          size_t step;
          for (step = position + (size_t)1; step < digits; step += (size_t)1) {
            divisor *= UINT32_C(10);
          }
          digit = (value / divisor) % UINT32_C(10);
          if (second_glyph_rows[digit][row * (size_t)3 +
                                       (column - start)] == '1') {
            lit = 1;
          }
        }
      }
      if (field[row * stride + column] != (lit ? WHITE : BLACK)) {
        return 0;
      }
    }
  }
  return 1;
}

static int hold_until_release(machine *instance, uint64_t press,
                              uint64_t release) {
  if (!advance_to(instance, field_tick(press - UINT64_C(1)), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 1) != MACHINE_STATUS_OK) {
    return 0;
  }
  if (!advance_to(instance, field_tick(press), &seen)) {
    return 0;
  }
  if (release > press + UINT64_C(1)) {
    if (!advance_to(instance, field_tick(release - UINT64_C(1)), &seen)) {
      return 0;
    }
  }
  if (machine_set_logical_a(instance, 0) != MACHINE_STATUS_OK) {
    return 0;
  }
  if (!advance_to(instance, field_tick(release), &seen)) {
    return 0;
  }
  return advance_to(instance, field_tick(release + UINT64_C(1)), &seen);
}

/* Three misses with the documented pacing leave the run over at field 46: the
   third miss result begins at field 34 and lasts SECOND_RESULT_TOGGLES field
   latches. */
static int reach_run_over(machine *instance) {
  if (!advance_to(instance, field_tick(1), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 1) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(2), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 0) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(3), &seen) ||
      !advance_to(instance, field_tick(16), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 1) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(17), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 0) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(18), &seen) ||
      !advance_to(instance, field_tick(31), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 1) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(32), &seen)) {
    return 0;
  }
  if (machine_set_logical_a(instance, 0) != MACHINE_STATUS_OK ||
      !advance_to(instance, field_tick(33), &seen) ||
      !advance_to(instance,
                  field_tick(UINT64_C(34) + SECOND_RESULT_TOGGLES), &seen)) {
    return 0;
  }
  return 1;
}

static void test_first_frame(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  machine *split;
  if (image == NULL) {
    REQUIRE(0, "second fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  split = new_second_machine(image);
  if (instance == NULL || split == NULL) {
    REQUIRE(0, "second machine admission");
    machine_destroy(instance);
    machine_destroy(split);
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  (void)memset(&split_seen, 0, sizeof(split_seen));
  REQUIRE(advance_to(instance, SECOND_FIRST_FIELD, &seen),
          "first field reaches the exact guest work boundary");
  REQUIRE(advance_split_to(split, SECOND_FIRST_FIELD, &split_seen),
          "split replay reaches the first field");
  REQUIRE(seen.frames == (size_t)1 &&
              seen.frame_ticks[0] == SECOND_FIRST_FIELD,
          "first valid VDL callback lands on the first field boundary");
  REQUIRE(same_observations(&seen, &split_seen),
          "whole and split first-field callbacks match exactly");
  REQUIRE(marker_at(&seen, 0, 0) == SECOND_MARKER_COLOUR,
          "first frame marker at charge 0 is the marker colour");
  REQUIRE(window_at(&seen, 0, SECOND_WINDOW_START) == SECOND_WINDOW_COLOUR,
          "first frame window at position 16 is the window colour");
  REQUIRE(seen.window_runs[0] == (size_t)1,
          "first frame shows exactly one amber window run");
  REQUIRE(seen.marker_row[0][6] == SECOND_TRACK_COLOUR,
          "first frame shows the dim track beside the marker");
  REQUIRE(seen.background[0] == BLACK, "first frame background is black");
  REQUIRE(seen.outside[0] == BLACK, "first frame outside the meter is black");
  REQUIRE(seen.score[0][4][12] == WHITE && seen.score[0][4][13] == WHITE &&
              seen.score[0][4][14] == WHITE,
          "score 0 bottom row is white at x=28..30");
  REQUIRE(seen.lives[0][4][4] == WHITE && seen.lives[0][4][5] == WHITE &&
              seen.lives[0][4][6] == WHITE,
          "lives 3 bottom row is white at x=300..302");
  REQUIRE(second_glyph_is(&seen.lives[0][0][0], SECOND_LIVES_COLUMNS,
                          (size_t)4, GLYPH_THREE),
          "lives field renders the digit 3");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
          "first frame state is READY");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)),
          "first frame score is zero");
  REQUIRE(read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START),
          "first frame lives is three");
  REQUIRE(read_word(instance, SECOND_CHARGE_ADDR, UINT32_C(0)),
          "first frame charge is zero");
  REQUIRE(read_word(instance, SECOND_WINDOW_ADDR, SECOND_WINDOW_START),
          "first frame window is 16");
  REQUIRE(read_word(instance, SECOND_DIR_ADDR, UINT32_C(1)),
          "first frame window direction is one");
  REQUIRE(read_word(instance, SECOND_PACKET_ADDR, UINT32_C(0x80000000)),
          "first Player Bus field latches the released packet");
  REQUIRE(read_word(instance, SECOND_CANARY_ADDR, UINT32_C(0x0000005a)),
          "four-byte Player Bus transfer preserves the adjacent canary");
  REQUIRE(seen.sample_rate == UINT32_C(44100),
          "PCM observation declares 44.1 kHz sample rate");
  REQUIRE(seen.samples > (size_t)0 && !seen.overflow,
          "first field produces a bounded PCM observation stream");
  REQUIRE(silent_before(&seen, SECOND_FIRST_FIELD),
          "the first frame is silent");
  machine_destroy(instance);
  machine_destroy(split);
  (void)free(image);
}

static void test_charge(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  uint64_t frame;
  if (image == NULL) {
    REQUIRE(0, "charge fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "charge machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(1), &seen), "charge: first field");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "charge: press is pending before the frame-2 latch");
  for (frame = UINT64_C(2); frame <= UINT64_C(34); frame += UINT64_C(1)) {
    uint32_t charge;
    uint32_t expected = frame >= UINT64_C(3)
                            ? (uint32_t)(frame - UINT64_C(3))
                            : UINT32_C(0);
    REQUIRE(advance_to(instance, field_tick(frame), &seen),
            "charge: advance to the next field");
    charge = read_value(instance, SECOND_CHARGE_ADDR);
    REQUIRE(charge == expected, "charge increments once per field latch");
    REQUIRE(marker_at(&seen, (size_t)(frame - UINT64_C(1)), charge) ==
                SECOND_MARKER_COLOUR,
            "the marker is observable at every charge");
    REQUIRE(window_at(&seen, (size_t)(frame - UINT64_C(1)),
                      read_value(instance, SECOND_WINDOW_ADDR)) ==
                SECOND_WINDOW_COLOUR,
            "the window is observable at every position");
    REQUIRE(seen.window_runs[(size_t)(frame - UINT64_C(1))] == (size_t)1,
            "the frame shows exactly one amber window run");
  }
  /* Field 34 reaches the documented maximum; further latches hold it there. */
  REQUIRE(read_word(instance, SECOND_CHARGE_ADDR, SECOND_CHARGE_MAX),
          "charge: the charge reaches the documented maximum");
  REQUIRE(marker_at(&seen, (size_t)33, SECOND_CHARGE_MAX) ==
              SECOND_MARKER_COLOUR,
          "the marker is observable at the maximum charge");
  for (frame = UINT64_C(35); frame <= UINT64_C(36); frame += UINT64_C(1)) {
    REQUIRE(advance_to(instance, field_tick(frame), &seen),
            "charge: hold past the maximum");
    REQUIRE(read_word(instance, SECOND_CHARGE_ADDR, SECOND_CHARGE_MAX),
            "charge: further latches keep the charge at the maximum");
    REQUIRE(marker_at(&seen, (size_t)(frame - UINT64_C(1)),
                      SECOND_CHARGE_MAX) == SECOND_MARKER_COLOUR,
            "the marker stays visible at the maximum charge");
    REQUIRE(seen.window_runs[(size_t)(frame - UINT64_C(1))] == (size_t)1,
            "the frame shows exactly one amber window run");
  }
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_CHARGING),
          "charge: state is CHARGING while A is held");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START),
          "charge: score and lives are unchanged");
  machine_destroy(instance);
  (void)free(image);
}

static void test_release_without_press(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "no-press fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "no-press machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(5), &seen),
          "no-press: advance to the frame before the pulse");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
              machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "no-press: A is set and cleared before the latch");
  REQUIRE(advance_to(instance, field_tick(6), &seen),
          "no-press: the latch sees the released state");
  REQUIRE(read_word(instance, SECOND_CHARGE_ADDR, UINT32_C(0)),
          "no-press: the charge stays zero");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
          "no-press: state stays READY");
  REQUIRE(advance_to(instance, field_tick(10), &seen),
          "no-press: advance past the pulse");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY) &&
              read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START),
          "no-press: no hit and no miss occur");
  REQUIRE(silent_before(&seen, field_tick(10)), "no-press: PCM is silent");
  machine_destroy(instance);
  (void)free(image);
}

static void test_window_motion(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  uint64_t frame;
  uint32_t previous = SECOND_WINDOW_START;
  if (image == NULL) {
    REQUIRE(0, "window fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "window machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(1), &seen), "window: first field");
  for (frame = UINT64_C(2); frame <= UINT64_C(45); frame += UINT64_C(1)) {
    uint32_t window;
    uint32_t direction;
    int delta;
    REQUIRE(advance_to(instance, field_tick(frame), &seen),
            "window: advance one field");
    window = read_value(instance, SECOND_WINDOW_ADDR);
    direction = read_value(instance, SECOND_DIR_ADDR);
    delta = (int)window - (int)previous;
    REQUIRE(delta == 1 || delta == -1,
            "window moves one position per field latch");
    REQUIRE(window <= SECOND_WINDOW_MAX, "window stays within its range");
    REQUIRE(window_at(&seen, (size_t)(frame - UINT64_C(1)), window) ==
                SECOND_WINDOW_COLOUR,
            "the window is observable at every position");
    REQUIRE(seen.window_runs[(size_t)(frame - UINT64_C(1))] == (size_t)1,
            "the frame shows exactly one amber window run");
    if (previous == SECOND_WINDOW_MAX) {
      REQUIRE(direction == UINT32_C(0xffffffff),
              "window direction reverses at 29");
    }
    if (previous == SECOND_WINDOW_MIN) {
      REQUIRE(direction == UINT32_C(1), "window direction reverses at 0");
    }
    previous = window;
  }
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
          "window: the window moves with no press");
  machine_destroy(instance);
  (void)free(image);
}

static void test_release_hit(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  uint32_t charge;
  uint32_t window;
  if (image == NULL) {
    REQUIRE(0, "hit fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "hit machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
          "hit: hold A and release inside the window");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_HIT),
          "hit: state is HIT");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(1)),
          "hit: score increments once");
  REQUIRE(read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START),
          "hit: lives are unchanged");
  charge = read_value(instance, SECOND_CHARGE_ADDR);
  window = read_value(instance, SECOND_WINDOW_ADDR);
  REQUIRE(charge == UINT32_C(20) && window == UINT32_C(20),
          "hit: the release lands on the low edge of the band");
  REQUIRE(charge >= window &&
              charge <= window + SECOND_WINDOW_WIDTH - UINT32_C(1),
          "hit: the release lands inside the documented band width");
  REQUIRE(marker_at(&seen, (size_t)22, charge) == SECOND_HIT_COLOUR,
          "hit: the marker shows the hit colour at the release position");
  REQUIRE(window_at(&seen, (size_t)22, window) == SECOND_WINDOW_COLOUR,
          "hit: the frozen window is still visible");
  REQUIRE(advance_to(instance, field_tick(40), &seen),
          "hit: advance through the result and the cue");
  REQUIRE(cue_matches(&seen, field_tick(22), field_tick(40), UINT32_C(1)),
          "hit: the 4000-pair rising cue plays with silence around it");
  machine_destroy(instance);
  (void)free(image);
}

static void test_release_edge(void) {
  static const uint64_t releases[4] = {UINT64_C(22), UINT64_C(23),
                                       UINT64_C(21), UINT64_C(24)};
  static const int expected[4] = {1, 1, 0, 0};
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  size_t index;
  if (image == NULL) {
    REQUIRE(0, "edge fixture allocation");
    return;
  }
  for (index = (size_t)0; index < (size_t)4; index += (size_t)1) {
    machine *instance;
    second_image_build(image, SECOND_IMAGE_SIZE);
    instance = new_second_machine(image);
    if (instance == NULL) {
      REQUIRE(0, "edge machine admission");
      continue;
    }
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), releases[index]),
            "edge: hold A and release at the tested position");
    if (expected[index] != 0) {
      uint32_t charge = read_value(instance, SECOND_CHARGE_ADDR);
      REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_HIT),
              "edge: both band edges are hits");
      REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(1)),
              "edge: the edge hit scores");
      REQUIRE(marker_at(&seen, (size_t)releases[index], charge) ==
                  SECOND_HIT_COLOUR,
              "edge: the edge hit shows the hit colour");
    } else {
      uint32_t charge = read_value(instance, SECOND_CHARGE_ADDR);
      REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
              "edge: one position outside the band is a miss");
      REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)),
              "edge: the outside release does not score");
      REQUIRE(marker_at(&seen, (size_t)releases[index], charge) ==
                  SECOND_MISS_COLOUR,
              "edge: the outside release shows the miss colour");
    }
    machine_destroy(instance);
  }
  (void)free(image);
}

static void test_release_miss(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  uint32_t charge;
  if (image == NULL) {
    REQUIRE(0, "miss fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "miss machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(21)),
          "miss: hold A and release outside the window");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
          "miss: state is MISS");
  REQUIRE(read_word(instance, SECOND_LIVES_ADDR, UINT32_C(2)),
          "miss: lives decrement by one");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)),
          "miss: the score is unchanged");
  charge = read_value(instance, SECOND_CHARGE_ADDR);
  REQUIRE(marker_at(&seen, (size_t)21, charge) == SECOND_MISS_COLOUR,
          "miss: the marker shows the miss colour at the release position");
  REQUIRE(advance_to(instance, field_tick(40), &seen),
          "miss: advance through the result and the cue");
  REQUIRE(cue_matches(&seen, field_tick(21), field_tick(40), UINT32_C(2)),
          "miss: the 4000-pair falling cue plays with silence around it");
  machine_destroy(instance);
  (void)free(image);
}

static void test_lives_run_over(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  uint32_t charge;
  if (image == NULL) {
    REQUIRE(0, "run-over fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "run-over machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(reach_run_over(instance), "run-over: three misses end the run");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_RUN_OVER),
          "run-over: state is RUN_OVER");
  REQUIRE(read_word(instance, SECOND_LIVES_ADDR, UINT32_C(0)),
          "run-over: lives reach zero");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)),
          "run-over: the score is unchanged");
  charge = read_value(instance, SECOND_CHARGE_ADDR);
  REQUIRE(marker_at(&seen, (size_t)45, charge) == SECOND_OVER_COLOUR,
          "run-over: the marker shows the run-over colour");
  REQUIRE(field_is(&seen.lives[45][0][0], SECOND_LIVES_COLUMNS,
                   SECOND_LIVES_COLUMNS, UINT32_C(0)),
          "run-over: the lives field renders the digit 0");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(reach_run_over(instance), "restart: reach RUN_OVER");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart: the hold press is pending");
  REQUIRE(advance_to(instance, field_tick(76), &seen),
          "restart: 29 consecutive pressed latches");
  REQUIRE(read_word(instance, SECOND_RESTART_COUNT_ADDR, UINT32_C(0)),
          "restart: 29 latches do not restart");
  REQUIRE(read_word(instance, SECOND_RESTART_ADDR,
                    SECOND_RESTART_LATCHES - UINT32_C(1)),
          "restart: one latch short of the threshold does not restart");
  REQUIRE(advance_to(instance, field_tick(77), &seen),
          "restart: the final consecutive pressed latch");
  REQUIRE(read_word(instance, SECOND_RESTART_COUNT_ADDR, UINT32_C(1)),
          "restart: the 30th latch restarts");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
          "restart: state returns to READY");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START) &&
              read_word(instance, SECOND_CHARGE_ADDR, UINT32_C(0)) &&
              read_word(instance, SECOND_WINDOW_ADDR, SECOND_WINDOW_START) &&
              read_word(instance, SECOND_DIR_ADDR, UINT32_C(1)),
          "restart: score, lives, charge, window and direction reset");
  REQUIRE(read_word(instance, SECOND_CUE_KIND_ADDR, UINT32_C(0)),
          "restart: the cue is cleared");
  REQUIRE(marker_at(&seen, (size_t)76, UINT32_C(0)) == SECOND_MARKER_COLOUR,
          "restart: the marker returns to charge 0 in the marker colour");
  REQUIRE(field_is(&seen.score[76][0][0], SECOND_SCORE_COLUMNS,
                   SECOND_SCORE_COLUMNS, UINT32_C(0)) &&
              field_is(&seen.lives[76][0][0], SECOND_LIVES_COLUMNS,
                       SECOND_LIVES_COLUMNS, SECOND_LIVES_START),
          "restart: the score and lives fields are redrawn");
  REQUIRE(silent_after(&seen, field_tick(76)), "restart: PCM is silent");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart_requires_run_over(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart-prior fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart-prior machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  /* Two misses, then hold A during the third miss's result so the hold
     begins before RUN_OVER. */
  REQUIRE(advance_to(instance, field_tick(1), &seen), "prior: first field");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(2), &seen) &&
              machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(3), &seen) &&
              advance_to(instance, field_tick(16), &seen),
          "prior: first miss");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(17), &seen) &&
              machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(18), &seen) &&
              advance_to(instance, field_tick(31), &seen),
          "prior: second miss");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(32), &seen) &&
              machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(33), &seen) &&
              advance_to(instance, field_tick(34), &seen),
          "prior: third miss");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
          "prior: the hold begins during the MISS result");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
              advance_to(instance, field_tick(40), &seen),
          "prior: hold A during the result");
  REQUIRE(advance_to(instance, field_tick(46), &seen),
          "prior: the result ends in RUN_OVER");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_RUN_OVER),
          "prior: state is RUN_OVER");
  REQUIRE(advance_to(instance, field_tick(77), &seen),
          "prior: hold through 30 latches in RUN_OVER");
  REQUIRE(read_word(instance, SECOND_RESTART_COUNT_ADDR, UINT32_C(0)),
          "prior: a hold begun before RUN_OVER does not restart");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_RUN_OVER),
          "prior: state stays RUN_OVER");
  machine_destroy(instance);
  (void)free(image);
}

static void test_held_charge(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "held fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "held machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
          "held: score a hit");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(1)),
          "held: the hit scores once");
  REQUIRE(advance_to(instance, field_tick(25), &seen),
          "held: advance into the result");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "held: hold A through the result");
  REQUIRE(advance_to(instance, field_tick(40), &seen),
          "held: the result ends");
  REQUIRE(advance_to(instance, field_tick(70), &seen),
          "held: hold through the following fields");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, UINT32_C(1)),
          "held: the held packet never scores twice");
  REQUIRE(read_word(instance, SECOND_RESTART_COUNT_ADDR, UINT32_C(0)),
          "held: a held A never restarts from READY");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
          "held: state stays READY while A is held");
  machine_destroy(instance);
  (void)free(image);
}

static void test_determinism(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *whole;
  machine *split;
  static const uint64_t checkpoints[] = {
      UINT64_C(1),  UINT64_C(2),  UINT64_C(3),  UINT64_C(20),
      UINT64_C(21), UINT64_C(22), UINT64_C(23), UINT64_C(24),
      UINT64_C(30), UINT64_C(35), UINT64_C(36), UINT64_C(37),
      UINT64_C(40)};
  static const uint32_t word_addresses[] = {
      SECOND_STATE_ADDR,         SECOND_SCORE_ADDR,
      SECOND_LIVES_ADDR,         SECOND_CHARGE_ADDR,
      SECOND_WINDOW_ADDR,        SECOND_DIR_ADDR,
      SECOND_PRESSED_ADDR,       SECOND_RESULT_ADDR,
      SECOND_RESTART_ADDR,       SECOND_RESTART_COUNT_ADDR,
      SECOND_CUE_COUNT_ADDR,     SECOND_CUE_KIND_ADDR};
  size_t index;
  if (image == NULL) {
    REQUIRE(0, "determinism fixture allocation");
    return;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  whole = new_second_machine(image);
  split = new_second_machine(image);
  if (whole == NULL || split == NULL) {
    REQUIRE(0, "determinism machine admission");
    machine_destroy(whole);
    machine_destroy(split);
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  (void)memset(&split_seen, 0, sizeof(split_seen));
  for (index = (size_t)0;
       index < sizeof(checkpoints) / sizeof(checkpoints[0]);
       index += (size_t)1) {
    uint64_t target = field_tick(checkpoints[index]);
    size_t word;
    REQUIRE(advance_to(whole, target, &seen),
            "determinism: whole replay reaches the checkpoint");
    REQUIRE(advance_split_to(split, target, &split_seen),
            "determinism: split replay reaches the checkpoint");
    for (word = (size_t)0;
         word < sizeof(word_addresses) / sizeof(word_addresses[0]);
         word += (size_t)1) {
      REQUIRE(read_value(whole, word_addresses[word]) ==
                  read_value(split, word_addresses[word]),
              "determinism: inspected words match at every checkpoint");
    }
    if (checkpoints[index] == UINT64_C(1)) {
      REQUIRE(machine_set_logical_a(whole, 1) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 1) == MACHINE_STATUS_OK,
              "determinism: press is pending on both machines");
    }
    if (checkpoints[index] == UINT64_C(21)) {
      REQUIRE(machine_set_logical_a(whole, 0) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 0) == MACHINE_STATUS_OK,
              "determinism: release is pending on both machines");
    }
    if (checkpoints[index] == UINT64_C(35)) {
      REQUIRE(machine_set_logical_a(whole, 1) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 1) == MACHINE_STATUS_OK,
              "determinism: second press is pending on both machines");
    }
    if (checkpoints[index] == UINT64_C(36)) {
      REQUIRE(machine_set_logical_a(whole, 0) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 0) == MACHINE_STATUS_OK,
              "determinism: second release is pending on both machines");
    }
  }
  REQUIRE(same_observations(&seen, &split_seen),
          "determinism: whole and split frames and PCM match exactly");
  REQUIRE(read_value(whole, SECOND_STATE_ADDR) == SECOND_STATE_MISS &&
              read_value(whole, SECOND_SCORE_ADDR) == UINT32_C(1) &&
              read_value(whole, SECOND_LIVES_ADDR) == UINT32_C(2),
          "determinism: the fixed sequence ends with one hit and one miss");
  machine_destroy(whole);
  machine_destroy(split);
  (void)free(image);
}

static void test_digit_states(void) {
  static const uint32_t scores[] = {UINT32_C(0), UINT32_C(1), UINT32_C(9),
                                    UINT32_C(10)};
  static const uint32_t lives[] = {UINT32_C(3), UINT32_C(3), UINT32_C(3),
                                   UINT32_C(0)};
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  size_t index;
  if (image == NULL) {
    REQUIRE(0, "digit fixture allocation");
    return;
  }
  for (index = (size_t)0; index < sizeof(scores) / sizeof(scores[0]);
       index += (size_t)1) {
    machine *instance;
    second_image_build_seeded(image, SECOND_IMAGE_SIZE, scores[index],
                              lives[index]);
    instance = new_second_machine(image);
    if (instance == NULL) {
      REQUIRE(0, "digit machine admission");
      continue;
    }
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, SECOND_FIRST_FIELD, &seen),
            "digit: the seeded first frame");
    REQUIRE(field_is(&seen.score[0][0][0], SECOND_SCORE_COLUMNS,
                     SECOND_SCORE_COLUMNS, scores[index]),
            "digit: the seeded score renders exactly");
    REQUIRE(field_is(&seen.lives[0][0][0], SECOND_LIVES_COLUMNS,
                     SECOND_LIVES_COLUMNS, lives[index]),
            "digit: the seeded lives render exactly");
    machine_destroy(instance);
  }
  (void)free(image);
}

/* A seeded score at the documented maximum stays there after a scoring hit,
   so the guest's score clamp is exercised without a long hit-only run. */
static void test_score_cap(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "score cap fixture allocation");
    return;
  }
  second_image_build_seeded(image, SECOND_IMAGE_SIZE, SECOND_SCORE_MAX,
                            SECOND_LIVES_START);
  instance = new_second_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "score cap machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
          "score cap: hold and release inside the band");
  REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_HIT),
          "score cap: the release scores");
  REQUIRE(read_word(instance, SECOND_SCORE_ADDR, SECOND_SCORE_MAX),
          "score cap: a hit at the maximum leaves the score capped");
  machine_destroy(instance);
  (void)free(image);
}

/* Runs a mutation sequence: build the image, plant the word, admit it. */
static machine *mutated_machine(uint8_t *image, size_t offset,
                                uint32_t value) {
  second_image_build(image, SECOND_IMAGE_SIZE);
  put_word(image, offset, value);
  return new_second_machine(image);
}

static void test_mutations(void) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "mutation fixture allocation");
    return;
  }

  /* 1. No charge increment: a release at the expected hit position misses. */
  instance = mutated_machine(image, SECOND_MUT_CHARGE_OFFSET,
                             SECOND_MUT_CHARGE_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
            "no charge: hold and release");
    REQUIRE(read_word(instance, SECOND_CHARGE_ADDR, UINT32_C(0)),
            "no charge: the charge stays zero");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS) &&
                read_word(instance, SECOND_SCORE_ADDR, UINT32_C(0)),
            "no charge: the release inside the band cannot score");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no charge machine admission");
  }

  /* 2. No window motion: the window stays at 16 and the expected release
     misses. */
  instance = mutated_machine(image, SECOND_MUT_WINDOW_OFFSET,
                             SECOND_MUT_WINDOW_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
            "no window: hold and release");
    REQUIRE(read_word(instance, SECOND_WINDOW_ADDR, SECOND_WINDOW_START),
            "no window: the window stays at 16");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
            "no window: the expected release position misses");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no window machine admission");
  }

  /* 3. No hit comparison: an in-band release falls into the miss branch. */
  instance = mutated_machine(image, SECOND_MUT_HIT_OFFSET,
                             SECOND_MUT_HIT_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
            "no hit: hold and release inside the band");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
            "no hit: the in-band release becomes a miss");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no hit machine admission");
  }

  /* 4. No miss branch: an above-band release falls through to the hit. */
  instance = mutated_machine(image, SECOND_MUT_MISS_OFFSET,
                             SECOND_MUT_MISS_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(24)),
            "no miss: hold and release above the band");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_HIT) &&
                read_word(instance, SECOND_SCORE_ADDR, UINT32_C(1)),
            "no miss: the above-band release becomes a hit");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no miss machine admission");
  }

  /* 5. No lives decrement: three misses never end the run. */
  instance = mutated_machine(image, SECOND_MUT_LIVES_OFFSET,
                             SECOND_MUT_LIVES_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(reach_run_over(instance), "no lives: three misses run");
    REQUIRE(read_word(instance, SECOND_LIVES_ADDR, SECOND_LIVES_START),
            "no lives: lives never decrement");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_READY),
            "no lives: the run never ends");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no lives machine admission");
  }

  /* 6. No restart threshold: 30 latches leave the restart count at zero. */
  instance = mutated_machine(image, SECOND_MUT_RESTART_OFFSET,
                             SECOND_MUT_RESTART_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(reach_run_over(instance), "no restart: reach RUN_OVER");
    REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
                advance_to(instance, field_tick(77), &seen),
            "no restart: hold through 30 latches");
    REQUIRE(read_word(instance, SECOND_RESTART_COUNT_ADDR, UINT32_C(0)),
            "no restart: the restart count stays zero");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_RUN_OVER),
            "no restart: state stays RUN_OVER");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no restart machine admission");
  }

  /* 7. No miss cue: the miss is silent. */
  instance = mutated_machine(image, SECOND_MUT_MISS_CUE_OFFSET,
                             SECOND_MUT_MISS_CUE_VALUE);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(21)),
            "no miss cue: hold and release outside the band");
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_MISS),
            "no miss cue: the miss state is still shown");
    REQUIRE(silent_after(&seen, field_tick(21)),
            "no miss cue: the miss is silent");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no miss cue machine admission");
  }

  /* 8. No marker colour: the marker stays the marker colour through a hit. */
  instance = mutated_machine(image, SECOND_MUT_MARKER_OFFSET,
                             SECOND_MUT_MARKER_VALUE);
  if (instance != NULL) {
    uint32_t charge;
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(hold_until_release(instance, UINT64_C(2), UINT64_C(22)),
            "no marker: score a hit");
    charge = read_value(instance, SECOND_CHARGE_ADDR);
    REQUIRE(read_word(instance, SECOND_STATE_ADDR, SECOND_STATE_HIT),
            "no marker: state is still HIT");
    REQUIRE(marker_at(&seen, (size_t)22, charge) == SECOND_MARKER_COLOUR,
            "no marker: the marker stays the marker colour");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no marker machine admission");
  }

  /* 9. No charge cap: the charge drifts past its documented maximum, and the
     witness refuses the out-of-range marker sample instead of reading past
     the row. */
  instance = mutated_machine(image, SECOND_MUT_CAP_OFFSET,
                             SECOND_MUT_CAP_VALUE);
  if (instance != NULL) {
    uint32_t charge;
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(1), &seen), "no cap: first field");
    REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
            "no cap: press is pending");
    REQUIRE(advance_to(instance, field_tick(35), &seen),
            "no cap: hold past the documented maximum");
    charge = read_value(instance, SECOND_CHARGE_ADDR);
    REQUIRE(charge == SECOND_CHARGE_MAX + UINT32_C(1),
            "no cap: the charge drifts past its maximum");
    REQUIRE(marker_at(&seen, (size_t)34, charge) == UINT32_C(0xffffffff),
            "no cap: the out-of-range marker sample is refused");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no cap machine admission");
  }

  (void)free(image);
}

static int write_fixture(const char *path) {
  uint8_t *image = (uint8_t *)malloc(SECOND_IMAGE_SIZE);
  FILE *file;
  size_t written;
  int close_status;
  if (image == NULL) {
    return 0;
  }
  second_image_build(image, SECOND_IMAGE_SIZE);
  file = fopen(path, "wb");
  if (file == NULL) {
    (void)free(image);
    return 0;
  }
  written = fwrite(image, (size_t)1, SECOND_IMAGE_SIZE, file);
  close_status = fclose(file);
  (void)free(image);
  return written == SECOND_IMAGE_SIZE && close_status == 0;
}

static void run_quick(void) {
  test_first_frame();
  test_charge();
  test_release_without_press();
  test_window_motion();
  test_release_hit();
  test_release_edge();
  test_release_miss();
  test_lives_run_over();
  test_restart();
  test_restart_requires_run_over();
  test_held_charge();
  test_determinism();
  test_mutations();
}

static void run_full(void) {
  run_quick();
  test_digit_states();
  test_score_cap();
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 2 && strcmp(argv[1], "--quick") == 0) {
    run_quick();
    if (failures != 0U) {
      (void)fprintf(stderr, "second witness: %u assertion(s) failed\n",
                    failures);
      return EXIT_FAILURE;
    }
    (void)puts("second witness: pass");
    return EXIT_SUCCESS;
  }
  if (argc != 1) {
    (void)fprintf(stderr,
                  "usage: second_witness [--quick|--write-fixture PATH]\n");
    return EXIT_FAILURE;
  }
  run_full();
  if (failures != 0U) {
    (void)fprintf(stderr, "second witness: %u assertion(s) failed\n",
                  failures);
    return EXIT_FAILURE;
  }
  (void)puts("second witness: pass");
  return EXIT_SUCCESS;
}
