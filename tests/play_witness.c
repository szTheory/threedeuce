#include "../fixtures/play_image.h"
#include "../fixtures/stock_image.h"
#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLAY_PACKET_ADDR UINT32_C(0x00001000)
#define PLAY_CANARY_ADDR UINT32_C(0x00001004)
#define PLAY_MARKER_ADDR UINT32_C(0x00001100)
#define PLAY_FIRST_FIELD UINT64_C(208542)
#define PLAY_SECOND_FIELD UINT64_C(417084)
#define PLAY_THIRD_FIELD UINT64_C(625625)
#define PLAY_CUE_FIRST_TICK UINT64_C(417234)
#define PLAY_CUE_FIRST_FLIP_TICK UINT64_C(417518)
#define PLAY_CUE_NEXT_POLARITY_TICK UINT64_C(426588)
#define PLAY_CUE_FOLLOWING_POLARITY_TICK UINT64_C(435658)
#define PLAY_CUE_NEXT_SAME_POLARITY_TICK UINT64_C(444728)
#define PLAY_CUE_LAST_TICK UINT64_C(1145976)
#define PLAY_CUE_SAMPLE_COUNT ((size_t)2572)
#define PLAY_MAX_FRAMES ((size_t)8)
#define PLAY_MAX_SAMPLES ((size_t)8192)

typedef struct play_observations {
  size_t frames;
  uint64_t frame_ticks[PLAY_MAX_FRAMES];
  uint32_t pixels[PLAY_MAX_FRAMES][5];
  size_t samples;
  uint64_t sample_ticks[PLAY_MAX_SAMPLES];
  int16_t left[PLAY_MAX_SAMPLES];
  int16_t right[PLAY_MAX_SAMPLES];
  uint32_t sample_rate;
  int overflow;
} play_observations;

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
  play_observations *observations = (play_observations *)context;
  size_t frame_index = observations->frames;
  if (width != MACHINE_FRAME_WIDTH || height != MACHINE_FRAME_HEIGHT ||
      stride_pixels != (size_t)320 || pixels == NULL ||
      frame_index >= PLAY_MAX_FRAMES) {
    observations->overflow = 1;
    return;
  }
  observations->frame_ticks[frame_index] = tick;
  observations->pixels[frame_index][0] = pixels[0];
  observations->pixels[frame_index][1] = pixels[15];
  observations->pixels[frame_index][2] = pixels[31];
  observations->pixels[frame_index][3] = pixels[32];
  observations->pixels[frame_index][4] = pixels[320];
  observations->frames += (size_t)1;
}

static void observe_pcm(void *context, uint64_t tick, int16_t left,
                        int16_t right, uint32_t sample_rate) {
  play_observations *observations = (play_observations *)context;
  size_t sample_index = observations->samples;
  if (sample_index >= PLAY_MAX_SAMPLES) {
    observations->overflow = 1;
    return;
  }
  observations->sample_ticks[sample_index] = tick;
  observations->left[sample_index] = left;
  observations->right[sample_index] = right;
  observations->sample_rate = sample_rate;
  observations->samples += (size_t)1;
}

static machine_sinks make_sinks(play_observations *observations) {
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

static void put_word(uint8_t *image, size_t offset, uint32_t value) {
  image[offset] = (uint8_t)(value >> 24U);
  image[offset + (size_t)1] = (uint8_t)(value >> 16U);
  image[offset + (size_t)2] = (uint8_t)(value >> 8U);
  image[offset + (size_t)3] = (uint8_t)value;
}

static int advance_to(machine *instance, uint64_t target,
                      play_observations *observations) {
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

static machine *new_play_machine(const uint8_t *image) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_load_firmware(instance, image, PLAY_IMAGE_SIZE) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

static int has_pair(const play_observations *observations, int16_t left,
                    int16_t right) {
  size_t index;
  for (index = 0U; index < observations->samples; index += (size_t)1) {
    if (observations->left[index] == left &&
        observations->right[index] == right) {
      return 1;
    }
  }
  return 0;
}

static int has_pair_at(const play_observations *observations, uint64_t tick,
                       int16_t left, int16_t right) {
  size_t index;
  for (index = 0U; index < observations->samples; index += (size_t)1) {
    if (observations->sample_ticks[index] == tick &&
        observations->left[index] == left &&
        observations->right[index] == right) {
      return 1;
    }
  }
  return 0;
}

static size_t nonzero_samples(const play_observations *observations,
                              uint64_t after_tick, uint64_t through_tick) {
  size_t count = (size_t)0;
  size_t index;
  for (index = 0U; index < observations->samples; index += (size_t)1) {
    if (observations->sample_ticks[index] > after_tick &&
        observations->sample_ticks[index] <= through_tick &&
        (observations->left[index] != 0 || observations->right[index] != 0)) {
      count += (size_t)1;
    }
  }
  return count;
}

static int same_observations(const play_observations *left,
                             const play_observations *right) {
  size_t index;
  if (left->frames != right->frames || left->samples != right->samples ||
      left->sample_rate != right->sample_rate ||
      left->overflow != right->overflow) {
    return 0;
  }
  for (index = 0U; index < left->frames; index += (size_t)1) {
    size_t pixel;
    if (left->frame_ticks[index] != right->frame_ticks[index]) {
      return 0;
    }
    for (pixel = 0U; pixel < (size_t)5; pixel += (size_t)1) {
      if (left->pixels[index][pixel] != right->pixels[index][pixel]) {
        return 0;
      }
    }
  }
  for (index = 0U; index < left->samples; index += (size_t)1) {
    if (left->sample_ticks[index] != right->sample_ticks[index] ||
        left->left[index] != right->left[index] ||
        left->right[index] != right->right[index]) {
      return 0;
    }
  }
  return 1;
}

static int advance_split_to(machine *instance, uint64_t target,
                            play_observations *observations) {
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

static void test_timed_interaction(void) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  machine *instance;
  play_observations observations;
  size_t sample_index;
  uint64_t first_cue_tick = UINT64_C(0);
  uint64_t last_cue_tick = UINT64_C(0);
  size_t cue_sample_count = (size_t)0;
  int found_first = 0;
  if (image == NULL) {
    REQUIRE(0, "play fixture allocation");
    return;
  }
  play_image_build(image, PLAY_IMAGE_SIZE);
  instance = new_play_machine(image);
  if (instance == NULL) {
    REQUIRE(0, "play machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&observations, 0, sizeof(observations));
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "play reset begins on low ROM");
  REQUIRE(advance_to(instance, PLAY_FIRST_FIELD, &observations),
          "first field reaches exact guest work boundary");
  REQUIRE(observations.frames == (size_t)1 &&
              observations.frame_ticks[0] == PLAY_FIRST_FIELD,
          "first valid VDL callback lands on the first field boundary");
  REQUIRE(observations.pixels[0][0] == UINT32_C(0xff0000ff) &&
              observations.pixels[0][1] == UINT32_C(0xff0000ff) &&
              observations.pixels[0][2] == UINT32_C(0xff0000ff) &&
              observations.pixels[0][3] == UINT32_C(0xff000000) &&
              observations.pixels[0][4] == UINT32_C(0xff000000),
          "startup RGB555 rectangle and neighboring black pixel");
  REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x80000000)),
          "first Player Bus field latches literal idle packet");
  REQUIRE(read_word(instance, PLAY_CANARY_ADDR, UINT32_C(0x0000005a)),
          "four-byte Player Bus transfer preserves adjacent canary");
  REQUIRE(advance_to(instance, UINT64_C(300000), &observations),
          "idle guest continues after the first field");
  REQUIRE(read_word(instance, PLAY_MARKER_ADDR, UINT32_C(0x80000000)),
          "guest consumes and records idle packet");
  REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK,
          "pending logical A accepted");
  REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x80000000)),
          "host input setter does not change the latched packet");
  REQUIRE(advance_to(instance, PLAY_SECOND_FIELD, &observations),
          "second field reaches exact guest work boundary");
  REQUIRE(observations.frames == (size_t)2 &&
              observations.frame_ticks[1] == PLAY_SECOND_FIELD &&
              observations.pixels[1][0] == UINT32_C(0xff0000ff),
          "second scanout precedes guest reaction to the new packet");
  REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x81000000)),
          "field latch writes A packet as 81 00 00 00");
  REQUIRE(read_word(instance, PLAY_CANARY_ADDR, UINT32_C(0x0000005a)),
          "A packet transfer still preserves adjacent canary");
  REQUIRE(advance_to(instance, PLAY_SECOND_FIELD + UINT64_C(5000),
                     &observations),
          "guest reads the latched A packet after the field boundary");
  REQUIRE(read_word(instance, PLAY_MARKER_ADDR, UINT32_C(0x81000000)),
          "guest marker changes only after its packet read");
  REQUIRE(machine_dsp_status(instance) == MACHINE_DSP_OUTPUT,
          "guest DSP MOVE program is decoded and drives DAC values");
  REQUIRE(advance_to(instance, PLAY_THIRD_FIELD, &observations),
          "third field reaches exact guest work boundary");
  REQUIRE(observations.frames == (size_t)3 &&
              observations.frame_ticks[2] == PLAY_THIRD_FIELD,
          "third valid VDL field is observed");
  REQUIRE(observations.pixels[2][0] == UINT32_C(0xffff0000) &&
              observations.pixels[2][1] == UINT32_C(0xffff0000) &&
              observations.pixels[2][2] == UINT32_C(0xffff0000) &&
              observations.pixels[2][3] == UINT32_C(0xff000000) &&
              observations.pixels[2][4] == UINT32_C(0xff000000),
          "A packet changes the guest-written marker to red");
  REQUIRE(observations.sample_rate == UINT32_C(44100),
          "PCM observation declares 44.1 kHz sample rate");
  REQUIRE(observations.samples > (size_t)2000 && !observations.overflow,
          "bounded scheduler emits one scalar stereo pair per sample");
  for (sample_index = 0U; sample_index < observations.samples;
       sample_index += (size_t)1) {
    if (observations.sample_ticks[sample_index] > PLAY_SECOND_FIELD &&
        (observations.left[sample_index] != 0 ||
         observations.right[sample_index] != 0)) {
      if (found_first == 0) {
        first_cue_tick = observations.sample_ticks[sample_index];
        found_first = 1;
      }
    }
    if (observations.sample_ticks[sample_index] <= PLAY_SECOND_FIELD) {
      REQUIRE(observations.left[sample_index] == 0 &&
                  observations.right[sample_index] == 0,
              "idle replay and pre-latch input produce silence");
    }
  }
  REQUIRE(found_first != 0, "held A produces a finite PCM cue");
  REQUIRE(first_cue_tick == PLAY_CUE_FIRST_TICK,
          "first guest-driven DAC sample lands on literal cue boundary");
  REQUIRE(has_pair(&observations, INT16_C(4096), INT16_C(-2048)) &&
              has_pair(&observations, INT16_C(-4096), INT16_C(2048)),
          "decoded EI operands create alternating opposite-polarity stereo");
  REQUIRE(has_pair_at(&observations, PLAY_CUE_FIRST_TICK,
                      INT16_C(4096), INT16_C(-2048)) &&
              has_pair_at(&observations, PLAY_CUE_FIRST_FLIP_TICK,
                          INT16_C(-4096), INT16_C(2048)) &&
              has_pair_at(&observations, PLAY_CUE_NEXT_POLARITY_TICK,
                          INT16_C(4096), INT16_C(-2048)) &&
              has_pair_at(&observations, PLAY_CUE_FOLLOWING_POLARITY_TICK,
                          INT16_C(-4096), INT16_C(2048)) &&
              has_pair_at(&observations, PLAY_CUE_NEXT_SAME_POLARITY_TICK,
                          INT16_C(4096), INT16_C(-2048)),
          "literal boundaries verify alternating 32-sample stereo polarities");
  REQUIRE(advance_to(instance, PLAY_CUE_LAST_TICK + UINT64_C(10000),
                     &observations),
          "held-input replay advances beyond the finite cue");
  for (sample_index = 0U; sample_index < observations.samples;
       sample_index += (size_t)1) {
    if (observations.sample_ticks[sample_index] > PLAY_SECOND_FIELD &&
        (observations.left[sample_index] != 0 ||
         observations.right[sample_index] != 0)) {
      last_cue_tick = observations.sample_ticks[sample_index];
      cue_sample_count += (size_t)1;
    }
  }
  REQUIRE(cue_sample_count == PLAY_CUE_SAMPLE_COUNT &&
              last_cue_tick == PLAY_CUE_LAST_TICK,
          "guest cue has literal 2572-pair duration through tick 1145976");
  REQUIRE(nonzero_samples(&observations, PLAY_CUE_LAST_TICK,
                          UINT64_MAX) == (size_t)0,
          "sample immediately after the fixed cue window is silent while A remains held");
  REQUIRE(machine_dsp_status(instance) == MACHINE_DSP_SILENT,
          "guest clears DSP coefficients after bounded cue");
  machine_destroy(instance);
  (void)free(image);
}

static void test_idle_split_and_reset_replay(void) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  machine *whole;
  machine *split;
  play_observations whole_observations;
  play_observations split_observations;
  uint64_t target = PLAY_THIRD_FIELD + UINT64_C(50000);
  if (image == NULL) {
    REQUIRE(0, "idle replay fixture allocation");
    return;
  }
  play_image_build(image, PLAY_IMAGE_SIZE);
  whole = new_play_machine(image);
  split = new_play_machine(image);
  if (whole == NULL || split == NULL) {
    REQUIRE(0, "whole and split idle replay admission");
    machine_destroy(whole);
    machine_destroy(split);
    (void)free(image);
    return;
  }
  (void)memset(&whole_observations, 0, sizeof(whole_observations));
  (void)memset(&split_observations, 0, sizeof(split_observations));
  REQUIRE(advance_to(whole, target, &whole_observations),
          "idle replay reaches three fields in one budget");
  REQUIRE(advance_split_to(split, target, &split_observations),
          "same idle guest reaches three fields across split budgets");
  REQUIRE(whole_observations.frames == (size_t)3 &&
              whole_observations.frame_ticks[0] == PLAY_FIRST_FIELD &&
              whole_observations.frame_ticks[1] == PLAY_SECOND_FIELD &&
              whole_observations.frame_ticks[2] == PLAY_THIRD_FIELD &&
              same_observations(&whole_observations, &split_observations),
          "whole and split frame/PCM callback sequences match exactly");
  REQUIRE(whole_observations.pixels[0][0] == UINT32_C(0xff0000ff) &&
              whole_observations.pixels[1][0] == UINT32_C(0xff0000ff) &&
              whole_observations.pixels[2][0] == UINT32_C(0xff0000ff) &&
              whole_observations.pixels[2][3] == UINT32_C(0xff000000) &&
              nonzero_samples(&whole_observations, UINT64_C(0), UINT64_MAX) ==
                  (size_t)0 &&
              read_word(whole, PLAY_PACKET_ADDR, UINT32_C(0x80000000)),
          "idle positive control retains blue scene, idle packet and silence");
  REQUIRE(machine_reset(split) == MACHINE_STATUS_OK,
          "cold reset clears guest A and device deadlines");
  (void)memset(&split_observations, 0, sizeof(split_observations));
  REQUIRE(advance_to(split, target, &split_observations) &&
              same_observations(&whole_observations, &split_observations) &&
              read_word(split, PLAY_PACKET_ADDR, UINT32_C(0x80000000)),
          "reset replay reproduces the same idle timing and callbacks");
  machine_destroy(whole);
  machine_destroy(split);
  (void)free(image);
}

static void test_two_instance_input_isolation(void) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  machine *pressed;
  machine *idle;
  play_observations pressed_observations;
  play_observations idle_observations;
  if (image == NULL) {
    REQUIRE(0, "instance isolation fixture allocation");
    return;
  }
  play_image_build(image, PLAY_IMAGE_SIZE);
  pressed = new_play_machine(image);
  idle = new_play_machine(image);
  if (pressed == NULL || idle == NULL) {
    REQUIRE(0, "independent instance admission");
    machine_destroy(pressed);
    machine_destroy(idle);
    (void)free(image);
    return;
  }
  (void)memset(&pressed_observations, 0, sizeof(pressed_observations));
  (void)memset(&idle_observations, 0, sizeof(idle_observations));
  REQUIRE(advance_to(pressed, PLAY_FIRST_FIELD, &pressed_observations) &&
              advance_to(idle, PLAY_FIRST_FIELD, &idle_observations),
          "two instances independently reach the first latch");
  REQUIRE(machine_set_logical_a(pressed, 1) == MACHINE_STATUS_OK,
          "input change is applied to the selected instance");
  REQUIRE(advance_to(pressed, UINT64_C(300000), &pressed_observations) &&
              advance_to(idle, UINT64_C(300000), &idle_observations),
          "both instances advance to the same pre-latch tick");
  REQUIRE(advance_to(pressed, PLAY_SECOND_FIELD, &pressed_observations) &&
              advance_to(idle, PLAY_SECOND_FIELD, &idle_observations),
          "both instances independently latch at the same field boundary");
  REQUIRE(read_word(pressed, PLAY_PACKET_ADDR, UINT32_C(0x81000000)) &&
              read_word(idle, PLAY_PACKET_ADDR, UINT32_C(0x80000000)),
          "A packet in one instance leaves the other instance idle");
  REQUIRE(advance_to(pressed, PLAY_SECOND_FIELD + UINT64_C(5000),
                     &pressed_observations) &&
              advance_to(idle, PLAY_SECOND_FIELD + UINT64_C(5000),
                         &idle_observations) &&
              advance_to(pressed, PLAY_THIRD_FIELD, &pressed_observations) &&
              advance_to(idle, PLAY_THIRD_FIELD, &idle_observations),
          "both guests independently render and sample after input");
  REQUIRE(pressed_observations.pixels[2][0] == UINT32_C(0xffff0000) &&
              idle_observations.pixels[2][0] == UINT32_C(0xff0000ff),
          "guest-derived display state is isolated per machine");
  REQUIRE(nonzero_samples(&pressed_observations, PLAY_SECOND_FIELD,
                          PLAY_THIRD_FIELD) > (size_t)0 &&
              nonzero_samples(&idle_observations, UINT64_C(0), UINT64_MAX) ==
                  (size_t)0,
          "guest DSP output is isolated per machine");
  machine_destroy(pressed);
  machine_destroy(idle);
  (void)free(image);
}

static void test_pulse_and_negative_controls(void) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  machine *instance;
  play_observations observations;
  machine_stop stop;
  machine_sinks sinks;
  uint64_t current;
  uint32_t mutation;
  if (image == NULL) {
    REQUIRE(0, "play negative fixture allocation");
    return;
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    REQUIRE(machine_set_logical_a(instance, 1) == MACHINE_STATUS_OK &&
                machine_advance_observed(instance, UINT64_C(1000), NULL, NULL,
                                         NULL, &stop) == MACHINE_STATUS_BUDGET,
            "short A pulse begins before the first latch");
    REQUIRE(machine_set_logical_a(instance, 0) == MACHINE_STATUS_OK,
            "short pre-latch A pulse is released");
    REQUIRE(advance_to(instance, PLAY_SECOND_FIELD, &observations),
            "released pre-latch pulse replays through second field");
    REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x80000000)) &&
                observations.pixels[1][0] == UINT32_C(0xff0000ff),
            "pre-latch pulse is absent from packet and displayed scene");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "pulse machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  /* The guest stores length 8 rather than the supported aligned four bytes. */
  mutation = UINT32_C(0xe3a01008);
  image[0x0b0] = (uint8_t)(mutation >> 24U);
  image[0x0b1] = (uint8_t)(mutation >> 16U);
  image[0x0b2] = (uint8_t)(mutation >> 8U);
  image[0x0b3] = (uint8_t)mutation;
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_THIRD_FIELD, NULL, NULL,
                                     &sinks, &stop) == MACHINE_STATUS_BUDGET,
            "invalid Player Bus length stays bounded");
    REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x00000000)) &&
                observations.pixels[2][0] == UINT32_C(0xff0000ff) &&
                nonzero_samples(&observations, PLAY_FIRST_FIELD,
                                PLAY_THIRD_FIELD) == (size_t)0,
            "withheld DMA cannot satisfy the positive interactive oracle");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "bad DMA machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  put_word(image, (size_t)0x0ac, UINT32_C(0xe3500000));
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_THIRD_FIELD, NULL, NULL,
                                     &sinks, &stop) == MACHINE_STATUS_BUDGET,
            "missing destination programming remains bounded");
    REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x00000000)) &&
                observations.frames == (size_t)3 &&
                observations.pixels[2][0] == UINT32_C(0xff0000ff) &&
                nonzero_samples(&observations, UINT64_C(0), UINT64_MAX) ==
                    (size_t)0,
            "length without an explicit destination cannot latch input");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "missing destination machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  put_word(image, (size_t)0x0a8, UINT32_C(0xe59f1104));
  put_word(image, (size_t)0x1b4, UINT32_C(0x00200000));
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_THIRD_FIELD, NULL, NULL,
                                     &sinks, &stop) == MACHINE_STATUS_BUDGET,
            "out-of-range Player Bus destination stays bounded");
    REQUIRE(read_word(instance, PLAY_PACKET_ADDR, UINT32_C(0x00000000)) &&
                observations.frames == (size_t)3 &&
                observations.pixels[2][0] == UINT32_C(0xff0000ff) &&
                nonzero_samples(&observations, UINT64_C(0), UINT64_MAX) ==
                    (size_t)0,
            "out-of-range full packet extent is rejected before latch");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "out-of-range Player Bus machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  mutation = UINT32_C(0xe3a01102); /* display word with top bits 10 */
  put_word(image, (size_t)0x050, mutation);
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    current = PLAY_THIRD_FIELD;
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, current, NULL, NULL, &sinks,
                                     &stop) == MACHINE_STATUS_BUDGET,
            "corrupt VDL remains bounded");
    REQUIRE(observations.frames == (size_t)0,
            "corrupt display-control payload suppresses frame callback");
    REQUIRE(machine_video_status(instance) == MACHINE_VIDEO_CONTROL_CODE,
            "corrupt display word names its refusal");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "bad VDL machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  mutation = UINT32_C(0x000182f0); /* DMA-enable clear: a bounded self-link */
  put_word(image, (size_t)0x194, mutation);
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_THIRD_FIELD, NULL, NULL,
                                     &sinks, &stop) == MACHINE_STATUS_BUDGET &&
                observations.frames == (size_t)0,
            "VDL without DMA-enable is not published as a frame");
    REQUIRE(machine_video_status(instance) == MACHINE_VIDEO_ENTRY_LIMIT,
            "self-linked list without DMA hits the entry limit");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "disabled-VDL machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  mutation = UINT32_C(0x002f0000); /* full 320x240 RGB555 span crosses VRAM end */
  put_word(image, (size_t)0x180, mutation);
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_THIRD_FIELD, NULL, NULL,
                                     &sinks, &stop) == MACHINE_STATUS_BUDGET &&
                observations.frames == (size_t)0,
            "out-of-range full bitmap span is rejected before scanout");
    REQUIRE(machine_video_status(instance) == MACHINE_VIDEO_BITMAP_RANGE,
            "bitmap past VRAM names its refusal");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "out-of-range VDL machine admission");
  }

  play_image_build(image, PLAY_IMAGE_SIZE);
  mutation = UINT32_C(0x9bfc8022);
  put_word(image, (size_t)0x19c, mutation);
  instance = new_play_machine(image);
  if (instance != NULL) {
    (void)memset(&observations, 0, sizeof(observations));
    sinks = make_sinks(&observations);
    REQUIRE(machine_advance_observed(instance, PLAY_FIRST_FIELD + UINT64_C(4096),
                                     NULL, NULL, &sinks, &stop) ==
                MACHINE_STATUS_BUDGET,
            "invalid DSP opcode mutation remains bounded");
    REQUIRE(machine_dsp_status(instance) == MACHINE_DSP_INVALID &&
                nonzero_samples(&observations, UINT64_C(0), UINT64_MAX) ==
                    (size_t)0,
            "unsupported DSP target yields deterministic silence and local result");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "bad DSP machine admission");
  }
  (void)free(image);
}

typedef struct frame_census {
  size_t frames;
  size_t lit;
  size_t lit_outside_marker;
} frame_census;

static void count_lit(void *context, uint64_t tick, const uint32_t *pixels,
                      uint32_t width, uint32_t height, size_t stride_pixels) {
  frame_census *census = (frame_census *)context;
  size_t x;
  size_t y;
  (void)tick;
  census->frames += (size_t)1;
  for (y = (size_t)0; y < (size_t)height; y += (size_t)1) {
    for (x = (size_t)0; x < (size_t)width; x += (size_t)1) {
      if (pixels[y * stride_pixels + x] != UINT32_C(0xff000000)) {
        census->lit += (size_t)1;
        if (y != (size_t)0 || x >= (size_t)32) {
          census->lit_outside_marker += (size_t)1;
        }
      }
    }
  }
}

static void test_diagnostic_extent(void) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  machine *instance = NULL;
  frame_census census = {(size_t)0, (size_t)0, (size_t)0};
  machine_sinks sinks = {count_lit, NULL, NULL};
  machine_stop stop;
  sinks.context = &census;
  if (image != NULL) {
    play_image_build(image, PLAY_IMAGE_SIZE);
    instance = new_play_machine(image);
  }
  if (instance == NULL) {
    REQUIRE(0, "diagnostic extent admission");
    (void)free(image);
    return;
  }
  REQUIRE(machine_advance_observed(instance, PLAY_FIRST_FIELD, NULL, NULL,
                                   &sinks, &stop) == MACHINE_STATUS_BUDGET &&
              census.frames == (size_t)1 && census.lit == (size_t)32 &&
              census.lit_outside_marker == (size_t)0,
          "diagnostic lights exactly the 32 line-0 marker pixels");
  machine_destroy(instance);
  (void)free(image);
}

/* Runs the authored stock-form guest and returns NULL if it cannot load. */
static machine *new_stock_machine(uint8_t *image,
                                  const stock_image_options *options) {
  machine *instance = NULL;
  stock_image_build(image, STOCK_IMAGE_SIZE, options);
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_load_firmware(instance, image, STOCK_IMAGE_SIZE) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

/* One field of the stock-form guest with these overrides: the walker's result,
   and a frame exactly when it drew. */
static void stock_case(uint8_t *image, const char *label, uint32_t list_start,
                       const stock_image_word *overrides, size_t count,
                       machine_video_result expected) {
  stock_image_options options = stock_image_default_options();
  machine *instance;
  play_observations observations;
  size_t frames = expected == MACHINE_VIDEO_DRAWN ? (size_t)1 : (size_t)0;
  options.list_start = list_start;
  options.overrides = overrides;
  options.override_count = count;
  instance = new_stock_machine(image, &options);
  if (instance == NULL) {
    REQUIRE(0, label);
    return;
  }
  (void)memset(&observations, 0, sizeof(observations));
  REQUIRE(machine_video_status(instance) == MACHINE_VIDEO_NONE, label);
  REQUIRE(advance_to(instance, PLAY_FIRST_FIELD, &observations) &&
              machine_video_status(instance) == expected &&
              observations.frames == frames,
          label);
  if (frames != (size_t)0) {
    REQUIRE(observations.pixels[0][0] == UINT32_C(0xff17f524) &&
                observations.pixels[0][1] == UINT32_C(0xff10ff03) &&
                observations.pixels[0][4] == UINT32_C(0xff41d766),
            label);
  }
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              machine_video_status(instance) == MACHINE_VIDEO_NONE,
          label);
  machine_destroy(instance);
}

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define STOCK_CASE(label, result, ...)                                         \
  do {                                                                         \
    const stock_image_word words[] = {__VA_ARGS__};                            \
    stock_case(image, (label), STOCK_ENTRY_FIRST, words, COUNT(words),         \
               (result));                                                      \
  } while (0)

/* Authored entries without video DMA, words or lines. */
#define SPARE_A UINT32_C(0x00250300)
#define SPARE_B UINT32_C(0x00250340)
#define SPARE_C UINT32_C(0x00250380)
#define SPARE(entry, next)                                                     \
  {(entry), STOCK_LOADS}, {(entry) + UINT32_C(12), (next)}

static void test_stock_list_rules(void) {
  const uint32_t first_control = STOCK_ENTRY_FIRST;
  const uint32_t first_next = STOCK_ENTRY_FIRST + UINT32_C(12);
  const uint32_t first_word = STOCK_ENTRY_FIRST + UINT32_C(16);
  const uint32_t picture = STOCK_ENTRY_PICTURE;
  const uint32_t current = STOCK_ENTRY_PICTURE + UINT32_C(4);
  const uint32_t previous = STOCK_ENTRY_PICTURE + UINT32_C(8);
  const uint32_t plain = STOCK_LOADS | STOCK_WORDS(1) | UINT32_C(8);
  const uint32_t at_end = UINT32_C(0x002ffff0); /* The last 16 VRAM bytes. */
  uint8_t *image = (uint8_t *)malloc(STOCK_IMAGE_SIZE);
  if (image == NULL) {
    REQUIRE(0, "stock-form fixture allocation");
    return;
  }
  stock_case(image, "authored list draws", STOCK_ENTRY_FIRST, NULL, (size_t)0,
             MACHINE_VIDEO_DRAWN);

  {
    /* The guest's pointer store becomes a no-op; a written zero still refuses. */
    stock_image_options options = stock_image_default_options();
    play_observations observations;
    machine *instance = NULL;
    size_t stores = (size_t)0;
    size_t at;
    stock_image_build(image, STOCK_IMAGE_SIZE, &options);
    for (at = (size_t)0x10; at < STOCK_CODE_LITERALS; at += (size_t)4) {
      if (image[at] == 0xe5U && image[at + 1] == 0x83U &&
          image[at + 2] == 0x40U && image[at + 3] == 0x00U) {
        stores += (size_t)1;
        if (stores == (size_t)2) { /* The first one is in the copy loop. */
          put_word(image, at, UINT32_C(0xe1a00000));
        }
      }
    }
    (void)memset(&observations, 0, sizeof(observations));
    REQUIRE(stores == (size_t)2 &&
                machine_create(&instance) == MACHINE_STATUS_OK &&
                machine_load_firmware(instance, image, STOCK_IMAGE_SIZE) ==
                    MACHINE_STATUS_OK &&
                advance_to(instance, PLAY_FIRST_FIELD, &observations) &&
                machine_video_status(instance) == MACHINE_VIDEO_NONE &&
                observations.frames == (size_t)0,
            "no list pointer yet is not a refusal");
    machine_destroy(instance);
    stock_case(image, "written zero list pointer", UINT32_C(0), NULL, (size_t)0,
               MACHINE_VIDEO_LIST_RANGE);
  }

  {
    /* A refused header must not be read: the offset it would fall back to
       holds a control word that refuses for another reason. */
    const stock_image_word words[] = {
        {MACHINE_VRAM_BASE, UINT32_C(0x00800000)}};
    stock_case(image, "list pointer in DRAM", UINT32_C(0x00100000), words,
               COUNT(words), MACHINE_VIDEO_LIST_RANGE);
  }
  stock_case(image, "list pointer not word aligned",
             STOCK_ENTRY_FIRST + UINT32_C(2), NULL, (size_t)0,
             MACHINE_VIDEO_LIST_RANGE);
  STOCK_CASE("link into DRAM", MACHINE_VIDEO_LIST_RANGE,
             {first_next, UINT32_C(0x00100000)});
  {
    const stock_image_word words[] = {{at_end, plain},
                                      {at_end + UINT32_C(12), at_end}};
    stock_case(image, "words past the end of VRAM", at_end, words,
               COUNT(words), MACHINE_VIDEO_LIST_RANGE);
  }

  STOCK_CASE("35 following words", MACHINE_VIDEO_WORD_COUNT,
             {first_control, STOCK_LOADS | STOCK_WORDS(35) | UINT32_C(8)});
  STOCK_CASE("relative link bit", MACHINE_VIDEO_CONTROL_BITS,
             {first_control, plain | UINT32_C(0x00040000)});
  STOCK_CASE("mode bit", MACHINE_VIDEO_CONTROL_BITS,
             {first_control, plain | UINT32_C(0x00800000)});
  STOCK_CASE("colour channel selector", MACHINE_VIDEO_COLOUR_SELECTOR,
             {picture + UINT32_C(16), UINT32_C(0x20000000)});
  STOCK_CASE("unknown control code", MACHINE_VIDEO_CONTROL_CODE,
             {first_word, UINT32_C(0x80000000)});

  STOCK_CASE("self-linked entry without DMA", MACHINE_VIDEO_ENTRY_LIMIT,
             {first_next, STOCK_ENTRY_FIRST});
  STOCK_CASE("three entries before the picture", MACHINE_VIDEO_DRAWN,
             {first_next, SPARE_A}, SPARE(SPARE_A, SPARE_B),
             SPARE(SPARE_B, STOCK_ENTRY_PICTURE));
  STOCK_CASE("four entries before the picture", MACHINE_VIDEO_ENTRY_LIMIT,
             {first_next, SPARE_A}, SPARE(SPARE_A, SPARE_B),
             SPARE(SPARE_B, SPARE_C), SPARE(SPARE_C, STOCK_ENTRY_PICTURE));

  STOCK_CASE("current address not loaded", MACHINE_VIDEO_CURRENT_LOAD,
             {picture, STOCK_PICTURE_CONTROL & ~STOCK_LOAD_CURRENT});
  STOCK_CASE("239 lines", MACHINE_VIDEO_LINE_COUNT,
             {picture, STOCK_PICTURE_CONTROL - UINT32_C(1)});
  STOCK_CASE("0 lines", MACHINE_VIDEO_LINE_COUNT,
             {picture, STOCK_PICTURE_CONTROL - UINT32_C(240)});
  STOCK_CASE("previous word not loaded", MACHINE_VIDEO_DRAWN,
             {picture, STOCK_PICTURE_CONTROL & ~STOCK_LOAD_PREVIOUS},
             {previous, STOCK_BITMAP + UINT32_C(0x1000)});
  STOCK_CASE("previous buffer differs", MACHINE_VIDEO_PREVIOUS_BUFFER,
             {previous, STOCK_BITMAP + UINT32_C(0x1000)});
  STOCK_CASE("bitmap not word aligned", MACHINE_VIDEO_BITMAP_ALIGNMENT,
             {current, STOCK_BITMAP + UINT32_C(2)},
             {previous, STOCK_BITMAP + UINT32_C(2)});
  STOCK_CASE("bitmap past the end of VRAM", MACHINE_VIDEO_BITMAP_RANGE,
             {current, UINT32_C(0x002f0000)},
             {previous, UINT32_C(0x002f0000)});
  (void)free(image);
}

/* The colour table starts over every field. */
static void test_stock_colour_reset(void) {
  uint8_t *image = (uint8_t *)malloc(STOCK_IMAGE_SIZE);
  stock_image_options options = stock_image_default_options();
  machine *instance = NULL;
  play_observations observations;
  options.first_delay = UINT32_C(150000); /* Ends between fields 1 and 2. */
  options.late_address = STOCK_ENTRY_PICTURE;
  options.late_value = STOCK_PICTURE_CONTROL - STOCK_WORDS(33);
  options.end_in_stop = 0;
  if (image != NULL) {
    instance = new_stock_machine(image, &options);
  }
  if (instance == NULL) {
    REQUIRE(0, "colour reset admission");
    (void)free(image);
    return;
  }
  (void)memset(&observations, 0, sizeof(observations));
  REQUIRE(advance_to(instance, PLAY_SECOND_FIELD, &observations) &&
              observations.frames == (size_t)2 &&
              observations.pixels[0][0] == UINT32_C(0xff17f524) &&
              observations.pixels[1][0] == UINT32_C(0xff081018) &&
              observations.pixels[1][3] == UINT32_C(0xff000000),
          "a list without colour words draws with bit repetition");
  machine_destroy(instance);
  (void)free(image);
}

static int write_fixture(const char *path) {
  uint8_t *image = (uint8_t *)malloc(PLAY_IMAGE_SIZE);
  FILE *file;
  size_t written;
  int close_status;
  if (image == NULL) {
    return 0;
  }
  play_image_build(image, PLAY_IMAGE_SIZE);
  file = fopen(path, "wb");
  if (file == NULL) {
    (void)free(image);
    return 0;
  }
  written = fwrite(image, (size_t)1, PLAY_IMAGE_SIZE, file);
  close_status = fclose(file);
  (void)free(image);
  return written == PLAY_IMAGE_SIZE && close_status == 0;
}

static int write_stock_fixture(const char *path) {
  stock_image_options options = stock_image_default_options();
  uint8_t *image = (uint8_t *)malloc(STOCK_IMAGE_SIZE);
  FILE *file;
  size_t written;
  int close_status;
  if (image == NULL) {
    return 0;
  }
  stock_image_build(image, STOCK_IMAGE_SIZE, &options);
  file = fopen(path, "wb");
  if (file == NULL) {
    (void)free(image);
    return 0;
  }
  written = fwrite(image, (size_t)1, STOCK_IMAGE_SIZE, file);
  close_status = fclose(file);
  (void)free(image);
  return written == STOCK_IMAGE_SIZE && close_status == 0;
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-stock-fixture") == 0) {
    return write_stock_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc != 1) {
    (void)fprintf(stderr, "usage: play_witness [--write-fixture PATH|"
                  "--write-stock-fixture PATH]\n");
    return EXIT_FAILURE;
  }
  test_timed_interaction();
  test_idle_split_and_reset_replay();
  test_two_instance_input_isolation();
  test_pulse_and_negative_controls();
  test_diagnostic_extent();
  test_stock_list_rules();
  test_stock_colour_reset();
  if (failures != 0U) {
    (void)fprintf(stderr, "play witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("play witness: pass");
  return EXIT_SUCCESS;
}
