#include "../fixtures/game_image.h"
#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_PACKET_ADDR UINT32_C(0x00001000)
#define GAME_CANARY_ADDR UINT32_C(0x00001004)
#define GAME_STATE_ADDR UINT32_C(0x00001100)
#define GAME_SCORE_ADDR UINT32_C(0x00001104)
#define GAME_STREAK_ADDR UINT32_C(0x00001108)
#define GAME_PREV_ADDR UINT32_C(0x0000110c)
#define GAME_RESTART_ADDR UINT32_C(0x00001110)
#define GAME_FIRST_FIELD UINT64_C(208542)
#define GAME_MAX_FRAMES ((size_t)256)
#define GAME_MAX_SAMPLES ((size_t)262144)
#define GAME_SCORE_COLUMNS ((size_t)16)
#define GAME_STREAK_COLUMNS ((size_t)8)

#define IDLE_BLUE UINT32_C(0xff4080ff)
#define PROMPT_AMBER UINT32_C(0xffffb000)
#define HIT_GREEN UINT32_C(0xff00e060)
#define MISS_RED UINT32_C(0xffff3030)
#define WHITE UINT32_C(0xffffffff)
#define BLACK UINT32_C(0xff000000)

#define STATE_IDLE UINT32_C(0)
#define STATE_PROMPT UINT32_C(1)
#define STATE_HIT UINT32_C(2)
#define STATE_MISS UINT32_C(3)

/* One-word mutations of the authored guest, each removing a single condition.
   The offset is the instruction's image offset; the value is the replacement. */
#define GAME_MUT_WINDOW_CHECK_OFFSET ((size_t)0x300)
#define GAME_MUT_WINDOW_CHECK_VALUE UINT32_C(0xea00003d) /* always stay PROMPT */
#define GAME_MUT_EDGE_CHECK_OFFSET ((size_t)0x258)
#define GAME_MUT_EDGE_CHECK_VALUE UINT32_C(0xe1a01002) /* r1 = pressed, no edge */
#define GAME_MUT_REARM_OFFSET ((size_t)0x20c)
#define GAME_MUT_REARM_VALUE UINT32_C(0xe1a00000) /* drop the PBUS destination */
#define GAME_MUT_RESTART_OFFSET ((size_t)0x8e0)
#define GAME_MUT_RESTART_VALUE UINT32_C(0xea00001a) /* always skip the reset */
#define GAME_MUT_MISS_CUE_OFFSET ((size_t)0x384)
#define GAME_MUT_MISS_CUE_VALUE UINT32_C(0xea00000f) /* skip the cue setup */
#define GAME_MUT_MARKER_COLOUR_OFFSET ((size_t)0x2d8)
#define GAME_MUT_MARKER_COLOUR_VALUE UINT32_C(0xe1a00000) /* no prompt colour */

typedef struct game_observations {
  size_t frames;
  uint64_t frame_ticks[GAME_MAX_FRAMES];
  uint32_t marker[GAME_MAX_FRAMES];
  uint32_t background[GAME_MAX_FRAMES];
  uint32_t outside[GAME_MAX_FRAMES];
  uint32_t score[GAME_MAX_FRAMES][5][GAME_SCORE_COLUMNS];
  uint32_t streak[GAME_MAX_FRAMES][5][GAME_STREAK_COLUMNS];
  size_t samples;
  uint64_t sample_ticks[GAME_MAX_SAMPLES];
  int16_t left[GAME_MAX_SAMPLES];
  int16_t right[GAME_MAX_SAMPLES];
  uint32_t sample_rate;
  int overflow;
} game_observations;

static game_observations seen;
static game_observations split_seen;
static unsigned failures;

#define REQUIRE(condition, label)                                             \
  do {                                                                         \
    if (!(condition)) {                                                        \
      (void)fprintf(stderr, "FAIL: %s\n", (label));                           \
      failures += 1U;                                                          \
    }                                                                          \
  } while (0)

static uint64_t field_tick(uint64_t frame) {
  return (frame * UINT64_C(12512500000) + UINT64_C(59999)) / UINT64_C(60000);
}

static void observe_frame(void *context, uint64_t tick,
                          const uint32_t *pixels, uint32_t width,
                          uint32_t height, size_t stride_pixels) {
  game_observations *observations = (game_observations *)context;
  size_t frame_index = observations->frames;
  size_t row;
  size_t column;
  if (width != MACHINE_FRAME_WIDTH || height != MACHINE_FRAME_HEIGHT ||
      stride_pixels != (size_t)320 || pixels == NULL ||
      frame_index >= GAME_MAX_FRAMES) {
    observations->overflow = 1;
    return;
  }
  observations->frame_ticks[frame_index] = tick;
  observations->marker[frame_index] =
      pixels[(size_t)120 * stride_pixels + (size_t)160];
  observations->background[frame_index] = pixels[(size_t)0];
  observations->outside[frame_index] =
      pixels[(size_t)120 * stride_pixels + (size_t)32];
  for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
    for (column = (size_t)0; column < GAME_SCORE_COLUMNS;
         column += (size_t)1) {
      observations->score[frame_index][row][column] =
          pixels[((size_t)16 + row) * stride_pixels + (size_t)16 + column];
    }
    for (column = (size_t)0; column < GAME_STREAK_COLUMNS;
         column += (size_t)1) {
      observations->streak[frame_index][row][column] =
          pixels[((size_t)16 + row) * stride_pixels + (size_t)296 + column];
    }
  }
  observations->frames += (size_t)1;
}

static void observe_pcm(void *context, uint64_t tick, int16_t left,
                        int16_t right, uint32_t sample_rate) {
  game_observations *observations = (game_observations *)context;
  size_t sample_index = observations->samples;
  if (sample_index >= GAME_MAX_SAMPLES) {
    observations->overflow = 1;
    return;
  }
  observations->sample_ticks[sample_index] = tick;
  observations->left[sample_index] = left;
  observations->right[sample_index] = right;
  observations->sample_rate = sample_rate;
  observations->samples += (size_t)1;
}

static machine_sinks make_sinks(game_observations *observations) {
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
                      game_observations *observations) {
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
                            game_observations *observations) {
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

static int same_observations(const game_observations *left,
                             const game_observations *right) {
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
        left->marker[index] != right->marker[index] ||
        left->background[index] != right->background[index] ||
        left->outside[index] != right->outside[index]) {
      return 0;
    }
    for (row = (size_t)0; row < (size_t)5; row += (size_t)1) {
      for (column = (size_t)0; column < GAME_SCORE_COLUMNS;
           column += (size_t)1) {
        if (left->score[index][row][column] !=
            right->score[index][row][column]) {
          return 0;
        }
      }
      for (column = (size_t)0; column < GAME_STREAK_COLUMNS;
           column += (size_t)1) {
        if (left->streak[index][row][column] !=
            right->streak[index][row][column]) {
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

static machine *new_game_machine(const uint8_t *image) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_load_firmware(instance, image, GAME_IMAGE_SIZE) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

static int silent_before(const game_observations *observations,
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

/* Checks a cue that begins after after_tick and ends before through_tick:
   exactly 4000 non-zero pairs, both channels equal, the documented ascending
   or descending half-period runs, first +4096 and last -4096, and silence on
   every sample outside the cue. */
static int cue_matches(const game_observations *observations,
                       uint64_t after_tick, uint64_t through_tick, int hit) {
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
      size_t half = hit ? (position < (size_t)2000 ? (size_t)25 : (size_t)10)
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

static int glyph_is(const uint32_t *field, size_t stride, size_t base,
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

static int glyph1_is(const uint32_t *field, size_t stride, size_t base) {
  return glyph_is(field, stride, base, "010110010010111");
}

static int glyph0_is(const uint32_t *field, size_t stride, size_t base) {
  return glyph_is(field, stride, base, "111101101101111");
}

static int glyph3_is(const uint32_t *field, size_t stride, size_t base) {
  return glyph_is(field, stride, base, "111001111001111");
}

/* The UI-SPEC 3x5 glyph table, one 15-character row string per digit. */
static const char *const game_glyph_rows[10] = {
    "111101101101111", "010110010010111", "111001111100111",
    "111001111001111", "101101111001001", "111100111001111",
    "111100111101111", "111001010010010", "111101111101111",
    "111101111001111"};

/* Checks the exact lit pixels of a right-aligned, leading-zero-suppressed
   field for a value that fits the field's digit capacity. Every column of the
   full field is checked, so a shrinking digit count leaves no ghost pixels. */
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
          if (game_glyph_rows[digit][row * (size_t)3 +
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

static int silent_after(const game_observations *observations,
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

static void test_first_frame(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  machine *split;
  size_t column;
  if (image == NULL) {
    REQUIRE(0, "game fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  split = new_game_machine(image);
  if (instance == NULL || split == NULL) {
    REQUIRE(0, "game machine admission");
    machine_destroy(instance);
    machine_destroy(split);
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  (void)memset(&split_seen, 0, sizeof(split_seen));
  REQUIRE(advance_to(instance, GAME_FIRST_FIELD, &seen),
          "first field reaches exact guest work boundary");
  REQUIRE(advance_split_to(split, GAME_FIRST_FIELD, &split_seen),
          "split replay reaches the first field");
  REQUIRE(seen.frames == (size_t)1 &&
              seen.frame_ticks[0] == GAME_FIRST_FIELD,
          "first valid VDL callback lands on the first field boundary");
  REQUIRE(same_observations(&seen, &split_seen),
          "whole and split first-field callbacks match exactly");
  REQUIRE(seen.marker[0] == IDLE_BLUE, "first frame marker is idle blue");
  REQUIRE(seen.background[0] == BLACK, "first frame background is black");
  REQUIRE(seen.outside[0] == BLACK, "first frame outside the marker is black");
  REQUIRE(seen.score[0][4][12] == WHITE && seen.score[0][4][13] == WHITE &&
              seen.score[0][4][14] == WHITE,
          "score 0 bottom row is white at x=28..30");
  REQUIRE(seen.streak[0][4][4] == WHITE && seen.streak[0][4][5] == WHITE &&
              seen.streak[0][4][6] == WHITE,
          "streak 0 bottom row is white at x=300..302");
  for (column = (size_t)0; column < GAME_SCORE_COLUMNS; column += (size_t)1) {
    if (column != (size_t)12 && column != (size_t)13 &&
        column != (size_t)14) {
      REQUIRE(seen.score[0][4][column] == BLACK,
              "score 0 field has no stray lit bottom-row pixel");
    }
  }
  for (column = (size_t)0; column < GAME_STREAK_COLUMNS; column += (size_t)1) {
    if (column != (size_t)4 && column != (size_t)5 && column != (size_t)6) {
      REQUIRE(seen.streak[0][4][column] == BLACK,
              "streak 0 field has no stray lit bottom-row pixel");
    }
  }
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "first frame state is IDLE");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)),
          "first frame score is zero");
  REQUIRE(read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "first frame streak is zero");
  REQUIRE(read_word(instance, GAME_PACKET_ADDR, UINT32_C(0x80000000)),
          "first Player Bus field latches the released packet");
  REQUIRE(read_word(instance, GAME_CANARY_ADDR, UINT32_C(0x0000005a)),
          "four-byte Player Bus transfer preserves the adjacent canary");
  REQUIRE(seen.sample_rate == UINT32_C(44100),
          "PCM observation declares 44.1 kHz sample rate");
  REQUIRE(seen.samples > (size_t)0 && !seen.overflow,
          "first field produces a bounded PCM observation stream");
  REQUIRE(silent_before(&seen, GAME_FIRST_FIELD),
          "idle wait and first frame are silent");
  machine_destroy(instance);
  machine_destroy(split);
  (void)free(image);
}

static void test_prompt(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "prompt fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "prompt machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(30)), &seen),
          "advance to the last idle frame");
  REQUIRE(seen.frames == (size_t)30 && seen.marker[29] == IDLE_BLUE,
          "frame 30 is still idle blue");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "frame 30 state is IDLE");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
          "advance to the first prompt frame");
  REQUIRE(seen.frames == (size_t)31 && seen.marker[30] == PROMPT_AMBER,
          "frame 31 is prompt amber");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_PROMPT),
          "frame 31 state is PROMPT");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "prompt leaves the score and streak unchanged");
  REQUIRE(silent_before(&seen, field_tick(UINT64_C(31))),
          "the prompt is silent");
  machine_destroy(instance);
  (void)free(image);
}

static void test_in_window_hit(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "hit fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "hit machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "advance to the frame before the press");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "press is pending before the frame-40 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen),
          "frame 40 latches the press");
  REQUIRE(seen.marker[39] == PROMPT_AMBER,
          "frame 40 scanout still shows the prompt");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "frame 41 shows the hit");
  REQUIRE(seen.marker[40] == HIT_GREEN, "frame 41 is hit green");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_HIT),
          "state is HIT");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(1)),
          "score and streak both reach 1");
  REQUIRE(glyph1_is(&seen.score[40][0][0], GAME_SCORE_COLUMNS, (size_t)12) &&
              glyph1_is(&seen.streak[40][0][0], GAME_STREAK_COLUMNS,
                        (size_t)4),
          "score and streak render the digit 1");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "release is pending before the frame-42 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(42)), &seen),
          "frame 42 latches the release");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(53)), &seen),
          "advance through the result frame");
  REQUIRE(seen.marker[52] == IDLE_BLUE, "frame 53 is idle blue");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "state returns to IDLE");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(1)),
          "score and streak persist through the result frame");
  REQUIRE(cue_matches(&seen, field_tick(UINT64_C(40)),
                      field_tick(UINT64_C(53)), 1),
          "hit cue is 4000 ascending pairs with silence around it");
  machine_destroy(instance);
  (void)free(image);
}

static void test_out_of_window(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "early miss fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "early miss machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(29)), &seen),
          "advance to the frame before the early press");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "early press is pending before the frame-30 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(30)), &seen),
          "frame 30 latches the early press");
  REQUIRE(seen.marker[29] == IDLE_BLUE,
          "frame 30 scanout is still idle blue");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "frame 30 state is still IDLE");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
          "frame 31 shows the early miss");
  REQUIRE(seen.marker[30] == MISS_RED, "frame 31 is miss red");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_MISS),
          "state is MISS");
  REQUIRE(read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "early miss resets the streak");
  REQUIRE(seen.marker[29] != PROMPT_AMBER && seen.marker[30] != PROMPT_AMBER,
          "an early press never shows an amber frame");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "release is pending before the frame-32 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(32)), &seen),
          "frame 32 latches the release");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(43)), &seen),
          "advance through the miss result frame");
  REQUIRE(seen.marker[42] == IDLE_BLUE, "frame 43 is idle blue");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "state returns to IDLE after the early miss");
  REQUIRE(cue_matches(&seen, field_tick(UINT64_C(30)),
                      field_tick(UINT64_C(43)), 0),
          "early miss cue is 4000 descending pairs with silence around it");
  machine_destroy(instance);
  (void)free(image);
}

static void test_no_press(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "no-press fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "no-press machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
          "advance to the prompt");
  REQUIRE(seen.marker[30] == PROMPT_AMBER, "frame 31 is prompt amber");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(61)), &seen),
          "advance through the press window");
  REQUIRE(seen.marker[60] == MISS_RED, "frame 61 is miss red");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_MISS),
          "state is MISS after the window expires");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "expiry leaves score 0 and streak 0");
  REQUIRE(glyph0_is(&seen.streak[60][0][0], GAME_STREAK_COLUMNS, (size_t)4),
          "streak field still renders the digit 0");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(73)), &seen),
          "advance through the miss result frame");
  REQUIRE(seen.marker[72] == IDLE_BLUE, "frame 73 is idle blue");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "state returns to IDLE after the miss");
  REQUIRE(cue_matches(&seen, field_tick(UINT64_C(60)),
                      field_tick(UINT64_C(73)), 0),
          "no-press miss cue is 4000 descending pairs with silence around it");
  machine_destroy(instance);
  (void)free(image);
}

static void test_held(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "held fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "held machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "advance to the frame before the held press");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "held press is pending before the frame-40 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen),
          "frame 40 latches the held press");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "frame 41 shows the single hit");
  REQUIRE(seen.marker[40] == HIT_GREEN, "frame 41 is hit green");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(1)),
          "held press scores exactly once");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(53)), &seen),
          "advance through the result frame while A stays held");
  REQUIRE(seen.marker[52] == IDLE_BLUE && seen.marker[52] != HIT_GREEN,
          "frame 53 is idle blue");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(1)),
          "the held packet never scores a second time");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(60)), &seen),
          "hold through the last window frame");
  REQUIRE(seen.marker[59] == IDLE_BLUE,
          "no prompt opens while A is held");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "state stays IDLE while A is held");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(69)), &seen),
          "advance to the frame before the release");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "release is pending before the frame-70 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(70)), &seen),
          "frame 70 latches the release");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(100)), &seen),
          "advance to the next prompt");
  REQUIRE(seen.marker[99] == PROMPT_AMBER, "frame 100 is prompt amber");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_PROMPT),
          "the next prompt opens after the release");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(1)),
          "the delayed prompt keeps the single hit's score and streak");
  machine_destroy(instance);
  (void)free(image);
}

static void test_window_boundary(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "window-boundary fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "window-boundary hit machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(59)), &seen),
          "advance to the frame before the last window press");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "last-window press is pending before the frame-60 latch");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(60)), &seen),
          "frame 60 latches the last-window press");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(61)), &seen),
          "frame 61 shows the last-window hit");
  REQUIRE(seen.marker[60] == HIT_GREEN,
          "a press at frame 60 is a hit visible at frame 61");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_HIT) &&
              read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)),
          "the last-window press scores");
  machine_destroy(instance);

  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "window-boundary miss machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
          "advance to the prompt for the no-press boundary");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(61)), &seen),
          "advance through the window with no press");
  REQUIRE(seen.marker[60] == MISS_RED,
          "no press at frame 60 is a miss at frame 61");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_MISS) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "the boundary miss resets the streak");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "restart: advance to the hit setup");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart: hit press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen),
          "restart: hit press latches");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "restart: hit is visible");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)),
          "restart: setup scores once");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "restart: release is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(42)), &seen),
          "restart: release latches");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(53)), &seen),
          "restart: result returns to idle");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "restart: state is idle before the hold");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(59)), &seen),
          "restart: advance to the eligible hold");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart: hold press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(60)), &seen),
          "restart: eligible hold starts");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(90)), &seen),
          "restart: 30 consecutive pressed latches");
  REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(1)),
          "restart: counter increments");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "restart: state returns to idle");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "restart: score and streak clear");
  REQUIRE(seen.marker[89] == IDLE_BLUE, "restart: frame is idle blue");
  REQUIRE(field_is(&seen.score[89][0][0], GAME_SCORE_COLUMNS,
                   GAME_SCORE_COLUMNS, UINT32_C(0)),
          "restart: score field shows 0");
  REQUIRE(field_is(&seen.streak[89][0][0], GAME_STREAK_COLUMNS,
                   GAME_STREAK_COLUMNS, UINT32_C(0)),
          "restart: streak field shows 0");
  REQUIRE(silent_after(&seen, field_tick(UINT64_C(89))),
          "restart: PCM is silent after the reset");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart_boundary(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart boundary fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart boundary machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "restart boundary: advance to the hit setup");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart boundary: hit press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen),
          "restart boundary: hit press latches");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "restart boundary: hit is visible");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "restart boundary: release is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(42)), &seen),
          "restart boundary: release latches");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(53)), &seen),
          "restart boundary: result returns to idle");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(59)), &seen),
          "restart boundary: advance to the eligible hold");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart boundary: hold press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(60)), &seen),
          "restart boundary: eligible hold starts");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(89)), &seen),
          "restart boundary: 29 consecutive pressed latches");
  REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(0)),
          "restart boundary: 29 latches do not restart");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)),
          "restart boundary: 29 latches keep the score");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(90)), &seen),
          "restart boundary: 30 consecutive pressed latches");
  REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(1)),
          "restart boundary: the 30th latch restarts");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)),
          "restart boundary: the 30th latch clears the score");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart_requires_prior_result(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart prior fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart prior machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart prior: hold press is pending from reset");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(1)), &seen),
          "restart prior: first field latches the hold");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(2)), &seen),
          "restart prior: early miss is visible");
  REQUIRE(seen.marker[1] == MISS_RED,
          "restart prior: a hold from reset starts as an early miss");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
          "restart prior: 30 consecutive pressed latches");
  REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(0)),
          "restart prior: no prior result means no restart");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(0)),
          "restart prior: score and streak stay 0");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_IDLE),
          "restart prior: state returns to idle without a restart");
  machine_destroy(instance);
  (void)free(image);
}

static void test_restart_in_result(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "restart in result fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "restart in result machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "restart in result: advance to the hit setup");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart in result: hit press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen),
          "restart in result: hit press latches");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "restart in result: hit is visible");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "restart in result: release is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(42)), &seen),
          "restart in result: release latches");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "restart in result: hold press is pending in HIT");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(43)), &seen),
          "restart in result: hold starts in HIT");
  REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_HIT),
          "restart in result: state is HIT at the hold start");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(73)), &seen),
          "restart in result: hold through 30 latches");
  REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(0)),
          "restart in result: a hold started in HIT does not restart");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)),
          "restart in result: the score is kept");
  machine_destroy(instance);
  (void)free(image);
}

static void test_digit_glyph_3(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "digit glyph fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  instance = new_game_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "digit glyph machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&seen, 0, sizeof(seen));
  REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
          "digit glyph: advance to the first hit");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "digit glyph: first press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(41)), &seen),
          "digit glyph: first hit");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "digit glyph: first release is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(42)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(53)), &seen),
          "digit glyph: first result");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(91)), &seen),
          "digit glyph: advance to the second hit");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "digit glyph: second press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(92)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(93)), &seen),
          "digit glyph: second hit");
  REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
          "digit glyph: second release is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(94)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(105)), &seen),
          "digit glyph: second result");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(143)), &seen),
          "digit glyph: advance to the third hit");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "digit glyph: third press is pending");
  REQUIRE(advance_to(instance, field_tick(UINT64_C(144)), &seen) &&
              advance_to(instance, field_tick(UINT64_C(145)), &seen),
          "digit glyph: third hit");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(3)) &&
              read_word(instance, GAME_STREAK_ADDR, UINT32_C(3)),
          "digit glyph: score and streak reach 3");
  REQUIRE(glyph3_is(&seen.score[144][0][0], GAME_SCORE_COLUMNS, (size_t)12) &&
              glyph3_is(&seen.streak[144][0][0], GAME_STREAK_COLUMNS,
                        (size_t)4),
          "digit glyph: the 3 glyph is drawn across all five rows");
  REQUIRE(field_is(&seen.score[144][0][0], GAME_SCORE_COLUMNS,
                   GAME_SCORE_COLUMNS, UINT32_C(3)) &&
              field_is(&seen.streak[144][0][0], GAME_STREAK_COLUMNS,
                       GAME_STREAK_COLUMNS, UINT32_C(3)),
          "digit glyph: the full fields show 3 with no ghost pixels");
  machine_destroy(instance);
  (void)free(image);
}

static void test_digit_counts(void) {
  static const uint32_t values[] = {UINT32_C(9), UINT32_C(10), UINT32_C(99),
                                    UINT32_C(100), UINT32_C(9999)};
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  size_t index;
  if (image == NULL) {
    REQUIRE(0, "digit counts fixture allocation");
    return;
  }
  for (index = (size_t)0; index < sizeof(values) / sizeof(values[0]);
       index += (size_t)1) {
    uint32_t value = values[index];
    uint32_t streak = value > UINT32_C(99) ? UINT32_C(99) : value;
    machine *instance;
    game_image_build_seeded(image, GAME_IMAGE_SIZE, value, streak);
    instance = new_game_machine(image);
    if (instance == NULL) {
      REQUIRE(0, "digit counts machine admission");
      continue;
    }
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, GAME_FIRST_FIELD, &seen),
            "digit counts: first frame");
    REQUIRE(field_is(&seen.score[0][0][0], GAME_SCORE_COLUMNS,
                     GAME_SCORE_COLUMNS, value),
            "digit counts: the seeded score renders exactly");
    REQUIRE(field_is(&seen.streak[0][0][0], GAME_STREAK_COLUMNS,
                     GAME_STREAK_COLUMNS, streak),
            "digit counts: the seeded streak renders exactly");
    if (value == UINT32_C(9999)) {
      REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen),
              "digit counts: advance to the saturating hit");
      REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
              "digit counts: saturating press is pending");
      REQUIRE(advance_to(instance, field_tick(UINT64_C(40)), &seen) &&
                  advance_to(instance, field_tick(UINT64_C(41)), &seen),
              "digit counts: saturating hit");
      REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(9999)) &&
                  read_word(instance, GAME_STREAK_ADDR, UINT32_C(99)),
              "digit counts: the maxima are saturated");
      REQUIRE(field_is(&seen.score[40][0][0], GAME_SCORE_COLUMNS,
                       GAME_SCORE_COLUMNS, UINT32_C(9999)) &&
                  field_is(&seen.streak[40][0][0], GAME_STREAK_COLUMNS,
                           GAME_STREAK_COLUMNS, UINT32_C(99)),
              "digit counts: the maxima still render exactly");
    }
    machine_destroy(instance);
  }
  (void)free(image);
}

static void test_determinism(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *whole;
  machine *split;
  static const uint64_t checkpoints[] = {
      UINT64_C(39),  UINT64_C(40),  UINT64_C(41),  UINT64_C(42),
      UINT64_C(53),  UINT64_C(83),  UINT64_C(113), UINT64_C(124),
      UINT64_C(125), UINT64_C(154), UINT64_C(155), UINT64_C(156)};
  static const uint32_t word_addresses[] = {
      GAME_STATE_ADDR, GAME_SCORE_ADDR, GAME_STREAK_ADDR, GAME_PREV_ADDR,
      GAME_RESTART_ADDR};
  size_t index;
  if (image == NULL) {
    REQUIRE(0, "determinism fixture allocation");
    return;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  whole = new_game_machine(image);
  split = new_game_machine(image);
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
    if (checkpoints[index] == UINT64_C(39) ||
        checkpoints[index] == UINT64_C(124)) {
      REQUIRE(machine_set_logical_a(whole, 1) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 1) == MACHINE_STATUS_OK,
              "determinism: press is pending on both machines");
    }
    if (checkpoints[index] == UINT64_C(41) ||
        checkpoints[index] == UINT64_C(155)) {
      REQUIRE(machine_set_logical_a(whole, 0) == MACHINE_STATUS_OK &&
                  machine_set_logical_a(split, 0) == MACHINE_STATUS_OK,
              "determinism: release is pending on both machines");
    }
  }
  REQUIRE(same_observations(&seen, &split_seen),
          "determinism: whole and split frames and PCM match exactly");
  REQUIRE(read_value(whole, GAME_RESTART_ADDR) == UINT32_C(1) &&
              read_value(whole, GAME_SCORE_ADDR) == UINT32_C(0),
          "determinism: the fixed sequence ends in a completed restart");
  machine_destroy(whole);
  machine_destroy(split);
  (void)free(image);
}

static void test_mutations(void) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  machine *instance;
  if (image == NULL) {
    REQUIRE(0, "mutation fixture allocation");
    return;
  }

  /* 1. No window check: a no-press run stays amber past frame 61. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_WINDOW_CHECK_OFFSET, GAME_MUT_WINDOW_CHECK_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(61)), &seen),
            "no window check: run to frame 61");
    REQUIRE(seen.marker[60] == PROMPT_AMBER &&
                read_word(instance, GAME_STATE_ADDR, STATE_PROMPT),
            "no window check: the prompt stays amber past frame 61");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no window check machine admission");
  }

  /* 2. No edge check: a held A re-misses after the result instead of idling. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_EDGE_CHECK_OFFSET, GAME_MUT_EDGE_CHECK_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen) &&
                machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
                advance_to(instance, field_tick(UINT64_C(40)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(41)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(53)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(60)), &seen),
            "no edge check: hold A through the result");
    REQUIRE(seen.marker[59] == MISS_RED &&
                read_word(instance, GAME_STATE_ADDR, STATE_MISS),
            "no edge check: a held A re-misses instead of staying idle");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no edge check machine admission");
  }

  /* 3. No rearm: the packet never updates, so a held A still sees prompts. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_REARM_OFFSET, GAME_MUT_REARM_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
            "no rearm: the first prompt opens");
    REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
            "no rearm: hold A after the first prompt");
    REQUIRE(advance_to(instance, field_tick(UINT64_C(73)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(103)), &seen),
            "no rearm: advance to the next prompt");
    REQUIRE(seen.marker[102] == PROMPT_AMBER &&
                read_word(instance, GAME_STATE_ADDR, STATE_PROMPT),
            "no rearm: a held A still sees the prompt");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no rearm machine admission");
  }

  /* 4. No restart threshold: the score is not reset and the counter stays 0. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_RESTART_OFFSET, GAME_MUT_RESTART_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(39)), &seen) &&
                machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
                advance_to(instance, field_tick(UINT64_C(40)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(41)), &seen) &&
                machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK &&
                advance_to(instance, field_tick(UINT64_C(42)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(53)), &seen) &&
                machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
                advance_to(instance, field_tick(UINT64_C(60)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(89)), &seen),
            "no restart: hold through 30 latches");
    REQUIRE(read_word(instance, GAME_RESTART_ADDR, UINT32_C(0)) &&
                read_word(instance, GAME_SCORE_ADDR, UINT32_C(1)),
            "no restart: the score is not reset and the counter stays 0");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no restart machine admission");
  }

  /* 5. No miss cue: PCM is silent on a miss. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_MISS_CUE_OFFSET, GAME_MUT_MISS_CUE_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen) &&
                advance_to(instance, field_tick(UINT64_C(61)), &seen),
            "no miss cue: run to the no-press miss");
    REQUIRE(seen.marker[60] == MISS_RED,
            "no miss cue: the miss state is still shown");
    REQUIRE(silent_after(&seen, field_tick(UINT64_C(60))),
            "no miss cue: PCM is silent on the miss");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no miss cue machine admission");
  }

  /* 6. No marker colour word: the marker stays blue at the prompt. */
  game_image_build(image, GAME_IMAGE_SIZE);
  put_word(image, GAME_MUT_MARKER_COLOUR_OFFSET,
            GAME_MUT_MARKER_COLOUR_VALUE);
  instance = new_game_machine(image);
  if (instance != NULL) {
    (void)memset(&seen, 0, sizeof(seen));
    REQUIRE(advance_to(instance, field_tick(UINT64_C(31)), &seen),
            "no marker colour: advance to the prompt");
    REQUIRE(read_word(instance, GAME_STATE_ADDR, STATE_PROMPT) &&
                seen.marker[30] == IDLE_BLUE,
            "no marker colour: the marker stays blue at the prompt");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "no marker colour machine admission");
  }

  (void)free(image);
}

static int write_fixture(const char *path) {
  uint8_t *image = (uint8_t *)malloc(GAME_IMAGE_SIZE);
  FILE *file;
  size_t written;
  int close_status;
  if (image == NULL) {
    return 0;
  }
  game_image_build(image, GAME_IMAGE_SIZE);
  file = fopen(path, "wb");
  if (file == NULL) {
    (void)free(image);
    return 0;
  }
  written = fwrite(image, (size_t)1, GAME_IMAGE_SIZE, file);
  close_status = fclose(file);
  (void)free(image);
  return written == GAME_IMAGE_SIZE && close_status == 0;
}

static void run_quick(void) {
  test_first_frame();
  test_prompt();
  test_in_window_hit();
  test_out_of_window();
  test_no_press();
  test_held();
  test_window_boundary();
  test_restart();
  test_restart_boundary();
  test_restart_requires_prior_result();
  test_restart_in_result();
  test_determinism();
  test_mutations();
}

static void run_full(void) {
  run_quick();
  test_digit_glyph_3();
  test_digit_counts();
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 2 && strcmp(argv[1], "--quick") == 0) {
    run_quick();
    if (failures != 0U) {
      (void)fprintf(stderr, "game witness: %u assertion(s) failed\n",
                    failures);
      return EXIT_FAILURE;
    }
    (void)puts("game witness: pass");
    return EXIT_SUCCESS;
  }
  if (argc != 1) {
    (void)fprintf(stderr, "usage: game_witness [--quick|--write-fixture PATH]\n");
    return EXIT_FAILURE;
  }
  run_full();
  if (failures != 0U) {
    (void)fprintf(stderr, "game witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("game witness: pass");
  return EXIT_SUCCESS;
}
