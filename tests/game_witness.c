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

static int advance_to(machine *instance, uint64_t target,
                      game_observations *observations) {
  machine_stop stop;
  uint64_t current = machine_ticks(instance);
  machine_sinks sinks = make_sinks(observations);
  if (target < current) {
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
  REQUIRE(seen.marker[0] == UINT32_C(0xff4080ff),
          "first frame marker is idle blue");
  REQUIRE(seen.background[0] == UINT32_C(0xff000000),
          "first frame background is black");
  REQUIRE(seen.outside[0] == UINT32_C(0xff000000),
          "first frame outside the marker is black");
  REQUIRE(seen.score[0][4][12] == UINT32_C(0xffffffff) &&
              seen.score[0][4][13] == UINT32_C(0xffffffff) &&
              seen.score[0][4][14] == UINT32_C(0xffffffff),
          "score 0 bottom row is white at x=28..30");
  REQUIRE(seen.streak[0][4][4] == UINT32_C(0xffffffff) &&
              seen.streak[0][4][5] == UINT32_C(0xffffffff) &&
              seen.streak[0][4][6] == UINT32_C(0xffffffff),
          "streak 0 bottom row is white at x=300..302");
  for (column = (size_t)0; column < GAME_SCORE_COLUMNS; column += (size_t)1) {
    if (column != (size_t)12 && column != (size_t)13 &&
        column != (size_t)14) {
      REQUIRE(seen.score[0][4][column] == UINT32_C(0xff000000),
              "score 0 field has no stray lit bottom-row pixel");
    }
  }
  for (column = (size_t)0; column < GAME_STREAK_COLUMNS; column += (size_t)1) {
    if (column != (size_t)4 && column != (size_t)5 && column != (size_t)6) {
      REQUIRE(seen.streak[0][4][column] == UINT32_C(0xff000000),
              "streak 0 field has no stray lit bottom-row pixel");
    }
  }
  REQUIRE(read_word(instance, GAME_STATE_ADDR, UINT32_C(0x00000000)),
          "first frame state is IDLE");
  REQUIRE(read_word(instance, GAME_SCORE_ADDR, UINT32_C(0x00000000)),
          "first frame score is zero");
  REQUIRE(read_word(instance, GAME_STREAK_ADDR, UINT32_C(0x00000000)),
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

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc != 1) {
    (void)fprintf(stderr, "usage: game_witness [--write-fixture PATH]\n");
    return EXIT_FAILURE;
  }
  test_first_frame();
  if (failures != 0U) {
    (void)fprintf(stderr, "game witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("game witness: pass");
  return EXIT_SUCCESS;
}
