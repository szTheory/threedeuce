#include "../fixtures/sector_image.h"
#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR_DEST UINT32_C(0x00002000)
#define SECTOR_MARKER UINT32_C(0x00001800)
#define SECTOR_GUARD_BEFORE UINT32_C(0x00001ffc)
#define SECTOR_GUARD_AFTER UINT32_C(0x00002800)
#define SECTOR_TOTAL_BYTES UINT64_C(6144)
#define SECTOR_EXPECTED_TICKS UINT64_C(17)

static const uint8_t expected_sector_seed[16] = {
    UINT8_C(0x12), UINT8_C(0xa7), UINT8_C(0x3c), UINT8_C(0xe1),
    UINT8_C(0x55), UINT8_C(0x09), UINT8_C(0xc2), UINT8_C(0x6d),
    UINT8_C(0x80), UINT8_C(0x4b), UINT8_C(0xf6), UINT8_C(0x2a),
    UINT8_C(0x91), UINT8_C(0x37), UINT8_C(0xd8), UINT8_C(0x5e)};

typedef enum provider_mode {
  PROVIDER_SUCCESS = 0,
  PROVIDER_FAIL_PARTIAL,
  PROVIDER_SHORT
} provider_mode;

typedef struct provider_state {
  size_t calls;
  uint32_t last_lba;
  size_t last_capacity;
  provider_mode mode;
} provider_state;

typedef struct command_trace {
  uint8_t bytes[7];
  size_t command_count;
  uint64_t last_command_tick;
  uint64_t dma_length_tick;
  uint32_t dma_length;
  int dma_length_seen;
} command_trace;

static unsigned failures;

#define REQUIRE(condition, label)                                             \
  do {                                                                         \
    if (!(condition)) {                                                        \
      (void)fprintf(stderr, "FAIL: %s\n", (label));                           \
      failures += 1U;                                                          \
    }                                                                          \
  } while (0)

static uint8_t provider_sector_byte(uint32_t lba, size_t index) {
  if (lba == UINT32_C(0)) {
    return (uint8_t)(UINT8_C(0x20) + (uint8_t)index);
  }
  if (lba == UINT32_C(1)) {
    return expected_sector_seed[index % sizeof(expected_sector_seed)];
  }
  return (uint8_t)(UINT8_C(0xe0) - (uint8_t)index);
}

static uint8_t independent_expected_byte(size_t index) {
  static const uint8_t literal_pattern[16] = {
      UINT8_C(0x12), UINT8_C(0xa7), UINT8_C(0x3c), UINT8_C(0xe1),
      UINT8_C(0x55), UINT8_C(0x09), UINT8_C(0xc2), UINT8_C(0x6d),
      UINT8_C(0x80), UINT8_C(0x4b), UINT8_C(0xf6), UINT8_C(0x2a),
      UINT8_C(0x91), UINT8_C(0x37), UINT8_C(0xd8), UINT8_C(0x5e)};
  return literal_pattern[index % sizeof(literal_pattern)];
}

static int provide_sector(void *context, uint32_t lba, uint8_t *scratch,
                          size_t capacity, size_t *out_actual) {
  provider_state *state = (provider_state *)context;
  size_t index;
  if (state == NULL || scratch == NULL || out_actual == NULL) {
    return 0;
  }
  state->calls += (size_t)1;
  state->last_lba = lba;
  state->last_capacity = capacity;
  if (capacity != MACHINE_SECTOR_SIZE || lba >= UINT32_C(3)) {
    *out_actual = (size_t)0;
    return 0;
  }
  if (state->mode == PROVIDER_FAIL_PARTIAL) {
    for (index = 0U; index < (size_t)31; index += (size_t)1) {
      scratch[index] = UINT8_C(0x6d);
    }
    *out_actual = (size_t)31;
    return 0;
  }
  for (index = 0U; index < capacity; index += (size_t)1) {
    scratch[index] = provider_sector_byte(lba, index);
  }
  if (state->mode == PROVIDER_SHORT) {
    *out_actual = capacity - (size_t)1;
    return 1;
  }
  *out_actual = capacity;
  return 1;
}

static void observe_machine(void *context, const machine_event *event) {
  command_trace *trace = (command_trace *)context;
  if (event->kind != MACHINE_EVENT_WRITE) {
    return;
  }
  if (event->address >= UINT32_C(0x03400580) &&
      event->address <= UINT32_C(0x03400586)) {
    size_t index = (size_t)(event->address - UINT32_C(0x03400580));
    if (index < sizeof(trace->bytes)) {
      if (trace->command_count < sizeof(trace->bytes)) {
        trace->bytes[index] = (uint8_t)event->value;
      }
      trace->command_count += (size_t)1;
      trace->last_command_tick = event->tick;
    }
  }
  if (event->address == UINT32_C(0x03300544)) {
    trace->dma_length_tick = event->tick;
    trace->dma_length = event->value;
    trace->dma_length_seen = 1;
  }
}

static void put_word(uint8_t *image, size_t offset, uint32_t value) {
  image[offset] = (uint8_t)(value >> 24U);
  image[offset + (size_t)1] = (uint8_t)(value >> 16U);
  image[offset + (size_t)2] = (uint8_t)(value >> 8U);
  image[offset + (size_t)3] = (uint8_t)value;
}

static uint32_t expected_word(size_t sector_byte_offset) {
  return ((uint32_t)independent_expected_byte(sector_byte_offset) << 24U) |
         ((uint32_t)independent_expected_byte(sector_byte_offset + (size_t)1)
          << 16U) |
         ((uint32_t)independent_expected_byte(sector_byte_offset + (size_t)2)
          << 8U) |
         (uint32_t)independent_expected_byte(sector_byte_offset + (size_t)3);
}

static int read_is(machine *instance, uint32_t address, uint32_t expected) {
  uint32_t actual = UINT32_C(0);
  return machine_inspect_word(instance, address, &actual) == MACHINE_STATUS_OK &&
         actual == expected;
}

static machine *new_sector_machine(const uint8_t *image,
                                   provider_state *provider) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_attach_media(instance, SECTOR_TOTAL_BYTES, provide_sector,
                           provider) != MACHINE_STATUS_OK ||
      machine_load_firmware(instance, image, SECTOR_IMAGE_SIZE) !=
          MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

static int execute_one(machine *instance, command_trace *trace) {
  machine_stop stop;
  return machine_advance_observed(instance, UINT64_C(1), observe_machine, trace,
                                  NULL, &stop) == MACHINE_STATUS_BUDGET &&
         stop.tick == machine_ticks(instance);
}

static int run_to_dma_program(machine *instance, command_trace *trace,
                              uint64_t max_instructions) {
  uint64_t index;
  for (index = 0U; index < max_instructions; index += UINT64_C(1)) {
    if (trace->dma_length_seen != 0) {
      return 1;
    }
    if (!execute_one(instance, trace)) {
      return 0;
    }
  }
  return trace->dma_length_seen != 0;
}

static void assert_command(const command_trace *trace) {
  static const uint8_t expected_command[7] = {
      UINT8_C(0x10), UINT8_C(0), UINT8_C(0), UINT8_C(1),
      UINT8_C(1), UINT8_C(0), UINT8_C(1)};
  size_t index;
  REQUIRE(trace->command_count == sizeof(expected_command),
          "guest writes exactly seven command bytes");
  for (index = 0U; index < sizeof(expected_command); index += (size_t)1) {
    REQUIRE(trace->bytes[index] == expected_command[index],
            "guest XBus READ byte matches independent command literal");
  }
}

static void assert_sector_bytes(machine *instance) {
  size_t index;
  for (index = 0U; index < MACHINE_SECTOR_SIZE / (size_t)4;
       index += (size_t)1) {
    REQUIRE(read_is(instance, SECTOR_DEST + (uint32_t)(index * (size_t)4),
                    expected_word(index * (size_t)4)),
            "every guest DMA word matches independent LBA 1 vector");
  }
}

static void test_poll_access_width(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  provider_state provider = {0};
  machine *instance;
  machine_stop stop;
  uint32_t actual;
  REQUIRE(image != NULL, "poll-width fixture allocation");
  if (image == NULL) {
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  /* Immediately after arming DMA, compare the full status word with its
     low and high byte lanes. After completion, compare the word and low
     byte again. This leaves the supported ROM fixture unchanged. */
  put_word(image, (size_t)0x09c, UINT32_C(0xe59f8050)); /* ldr r8,[pc,#80] */
  put_word(image, (size_t)0x0a0, UINT32_C(0xe598a000)); /* ldr r10,[r8] */
  put_word(image, (size_t)0x0a4, UINT32_C(0xe5d8b003)); /* ldrb r11,[r8,#3] */
  put_word(image, (size_t)0x0a8, UINT32_C(0xe5d8c000)); /* ldrb r12,[r8] */
  put_word(image, (size_t)0x0ac, UINT32_C(0xe5980000)); /* ldr r0,[r8] */
  put_word(image, (size_t)0x0b0, UINT32_C(0xe3500004)); /* cmp r0,#4 */
  put_word(image, (size_t)0x0b4, UINT32_C(0x1afffffc)); /* bne 0xac */
  put_word(image, (size_t)0x0b8, UINT32_C(0xe5d81003)); /* ldrb r1,[r8,#3] */
  put_word(image, (size_t)0x0bc, UINT32_C(0xeafffffe)); /* branch to itself */
  put_word(image, (size_t)0x0f4, UINT32_C(0x03400540));
  instance = new_sector_machine(image, &provider);
  free(image);
  REQUIRE(instance != NULL, "poll-width machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(120), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && provider.calls == (size_t)1,
          "poll-width replay reaches a single completed transfer");
  REQUIRE(machine_read_register(instance, 10U, &actual) == MACHINE_STATUS_OK &&
              actual == UINT32_C(3),
          "in-flight word uses the modeled busy value");
  REQUIRE(machine_read_register(instance, 11U, &actual) == MACHINE_STATUS_OK &&
              actual == UINT32_C(3),
          "in-flight low byte agrees with the status word");
  REQUIRE(machine_read_register(instance, 12U, &actual) == MACHINE_STATUS_OK &&
              actual == UINT32_C(0),
          "big-endian high byte is zero");
  REQUIRE(machine_read_register(instance, 1U, &actual) == MACHINE_STATUS_OK &&
              actual == UINT32_C(4),
          "completed low byte agrees with the completion word");
  machine_destroy(instance);
}

static int finish_to_deadline(machine *instance, provider_state *provider,
                              command_trace *trace) {
  uint64_t after_setup = machine_ticks(instance);
  size_t calls_before = provider->calls;
  machine_stop stop;
  if (trace->dma_length_seen == 0 || trace->dma_length != UINT32_C(2048) ||
      after_setup != trace->dma_length_tick + UINT64_C(1)) {
    return 0;
  }
  if (machine_sector_status(instance) != MACHINE_SECTOR_IN_FLIGHT ||
      machine_inspect_word(instance, UINT32_C(0x03400040), &trace->dma_length) !=
          MACHINE_STATUS_OK ||
      trace->dma_length != UINT32_C(0) || provider->calls != calls_before) {
    return 0;
  }
  if (machine_advance_observed(instance, SECTOR_EXPECTED_TICKS - UINT64_C(2),
                               observe_machine, trace, NULL, &stop) !=
          MACHINE_STATUS_BUDGET ||
      stop.tick != trace->dma_length_tick + SECTOR_EXPECTED_TICKS - UINT64_C(1) ||
      provider->calls != calls_before ||
      !read_is(instance, UINT32_C(0x03400040), UINT32_C(0)) ||
      !read_is(instance, SECTOR_MARKER, UINT32_C(0))) {
    return 0;
  }
  if (machine_advance_observed(instance, UINT64_C(1), observe_machine, trace,
                               NULL, &stop) != MACHINE_STATUS_BUDGET ||
      stop.tick != trace->dma_length_tick + SECTOR_EXPECTED_TICKS) {
    return 0;
  }
  return 1;
}

static void test_positive_and_failed_rearm(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  provider_state provider;
  machine *instance;
  command_trace trace;
  machine_stop stop;
  machine_status attach_status;
  uint64_t before_invalid_attach;
  size_t previous_calls;
  if (image == NULL) {
    REQUIRE(0, "sector fixture allocation");
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  (void)memset(&provider, 0, sizeof(provider));
  provider.mode = PROVIDER_SUCCESS;
  instance = new_sector_machine(image, &provider);
  if (instance == NULL) {
    REQUIRE(0, "sector guest and media admission");
    (void)free(image);
    return;
  }
  (void)memset(&trace, 0, sizeof(trace));
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe_machine,
                                   &trace, NULL, &stop) == MACHINE_STATUS_BUDGET,
          "guest begins from modeled reset");
  before_invalid_attach = machine_ticks(instance);
  attach_status = machine_attach_media(instance, UINT64_C(6145), NULL, NULL);
  REQUIRE(attach_status == MACHINE_STATUS_INVALID &&
              machine_ticks(instance) == before_invalid_attach,
          "invalid geometry is refused without changing active guest state");
  REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)),
          "command-first guest reaches final DMA programming");
  assert_command(&trace);
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT,
          "accepted command is in flight while completion is withheld");
  REQUIRE(provider.calls == (size_t)0 &&
              read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
          "pre-deadline poll has no completion bit and no provider call");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
          "no pending bit is raised before the transfer deadline");
  REQUIRE(finish_to_deadline(instance, &provider, &trace),
          "single transfer completes at the exact modeled delay");
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE,
          "full provider output publishes complete result");
  REQUIRE(provider.calls == (size_t)1 && provider.last_lba == UINT32_C(1) &&
              provider.last_capacity == MACHINE_SECTOR_SIZE,
          "provider is called once for LBA 1 with exactly 2048-byte capacity");
  REQUIRE(read_is(instance, UINT32_C(0x03400040), UINT32_C(0x20000000)),
          "CLIO XBus completion bit publishes only after full copy");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x20000000),
          "a completed read is latched as raised");
  REQUIRE(read_is(instance, SECTOR_GUARD_BEFORE, UINT32_C(0xdeadbeef)) &&
              read_is(instance, SECTOR_GUARD_AFTER, UINT32_C(0xdeadbeef)),
          "leading and trailing guest guard words stay intact");
  assert_sector_bytes(instance);
  REQUIRE(machine_advance_observed(instance, UINT64_C(40), observe_machine,
                                   &trace, NULL, &stop) == MACHINE_STATUS_BUDGET,
          "guest observes, records and acknowledges transfer");
  REQUIRE(read_is(instance, SECTOR_MARKER, UINT32_C(0)) &&
              read_is(instance, SECTOR_MARKER + UINT32_C(4),
                      expected_word((size_t)0)),
          "guest stores the pre-poll and successful DMA words");
  REQUIRE(read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
          "guest acknowledgement clears the CLIO pending bit");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x20000000),
          "the latch keeps a raised bit after the guest acknowledges it");

  /* A cold reset clears transient command, deadline and IRQ state, while the
     same valid provider remains attached for the next guest session. */
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK,
          "reset prepares an independent failed-provider replay");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
          "reset clears the raised-interrupt latch");
  provider.mode = PROVIDER_FAIL_PARTIAL;
  previous_calls = provider.calls;
  (void)memset(&trace, 0, sizeof(trace));
  REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)),
          "reset guest re-arms a new command and destination");
  REQUIRE(finish_to_deadline(instance, &provider, &trace),
          "failed provider is reached at the same bounded deadline");
  REQUIRE(provider.calls == previous_calls + (size_t)1 &&
              machine_sector_status(instance) ==
                  MACHINE_SECTOR_PROVIDER_FAILED,
          "partial provider failure has its own terminal result");
  REQUIRE(read_is(instance, SECTOR_DEST, UINT32_C(0x0000005a)) &&
              read_is(instance, SECTOR_GUARD_BEFORE, UINT32_C(0xdeadbeef)) &&
              read_is(instance, SECTOR_GUARD_AFTER, UINT32_C(0xdeadbeef)),
          "poisoned scratch is never copied into destination or guards");
  REQUIRE(read_is(instance, UINT32_C(0x03400040), UINT32_C(0)) &&
              read_is(instance, SECTOR_MARKER + UINT32_C(4), UINT32_C(0)),
          "failed transfer cannot publish stale IRQ or guest success marker");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
          "a failed provider transfer raises no pending bit");
  REQUIRE(machine_raised_interrupts(NULL) == UINT32_C(0),
          "a null instance has no raised bits");
  machine_destroy(instance);
  (void)free(image);
}

static void test_reselect_cannot_reuse_previous_dma(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  provider_state provider;
  machine *instance;
  command_trace trace;
  machine_stop stop;
  if (image == NULL) {
    REQUIRE(0, "reselect fixture allocation");
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  /* The normal image ends after its first ack. Redirect that one branch into
     an authored command-only path which reselects and sends the same READ. */
  put_word(image, (size_t)0x0c4, UINT32_C(0xea00004d));
  (void)memset(&provider, 0, sizeof(provider));
  provider.mode = PROVIDER_SUCCESS;
  instance = new_sector_machine(image, &provider);
  if (instance == NULL) {
    REQUIRE(0, "reselect machine admission");
    (void)free(image);
    return;
  }
  (void)memset(&trace, 0, sizeof(trace));
  REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)),
          "first command reaches DMA setup before the reselect control");
  REQUIRE(finish_to_deadline(instance, &provider, &trace),
          "first command completes through the normal provider path");
  REQUIRE(provider.calls == (size_t)1 &&
              machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE,
          "first transfer is a successful prior DMA session");
  REQUIRE(machine_advance_observed(instance, UINT64_C(80), observe_machine,
                                   &trace, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "guest acknowledges then issues a second bounded command");
  REQUIRE(trace.command_count >= (size_t)14 &&
              machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT,
          "reselected command is accepted without a new DMA setup");
  REQUIRE(provider.calls == (size_t)1 &&
              read_is(instance, UINT32_C(0x03400040), UINT32_C(0)) &&
              read_is(instance, SECTOR_DEST,
                      expected_word((size_t)0)),
          "reselect clears stale IRQ and cannot invoke provider or reuse destination");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x20000000),
          "a re-select keeps the latch of the earlier completed read");
  machine_destroy(instance);
  (void)free(image);
}

static void run_rejected_variant(uint8_t *image, size_t offset,
                                 uint32_t replacement,
                                 machine_sector_result expected_result,
                                 int wait_for_dma) {
  provider_state provider;
  machine *instance;
  command_trace trace;
  machine_stop stop;
  (void)memset(&provider, 0, sizeof(provider));
  provider.mode = PROVIDER_SUCCESS;
  put_word(image, offset, replacement);
  instance = new_sector_machine(image, &provider);
  if (instance == NULL) {
    REQUIRE(0, "negative sector guest admission");
    return;
  }
  (void)memset(&trace, 0, sizeof(trace));
  if (wait_for_dma != 0) {
    REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)),
            "negative command reaches DMA setup");
  } else {
    uint64_t index;
    for (index = 0U; index < UINT64_C(200); index += UINT64_C(1)) {
      if (!execute_one(instance, &trace)) {
        break;
      }
    }
  }
  if (expected_result == MACHINE_SECTOR_MEDIA_REFUSED) {
    if (trace.dma_length_seen != 0) {
      REQUIRE(finish_to_deadline(instance, &provider, &trace),
              "out-of-track command reaches refusal deadline");
    }
  } else if (trace.dma_length_seen != 0) {
    REQUIRE(machine_advance_observed(instance, UINT64_C(40), observe_machine,
                                     &trace, NULL, &stop) ==
                MACHINE_STATUS_BUDGET,
            "rejected transfer remains bounded");
  }
  REQUIRE(machine_sector_status(instance) == expected_result,
          "malformed command or DMA setup has distinct status");
  REQUIRE(provider.calls == (size_t)0,
          "rejected or refused command never invokes sector provider");
  REQUIRE(read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
          "rejected or refused command leaves completion bit clear");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
          "rejected or refused command raises no pending bit");
  machine_destroy(instance);
}

static void test_command_and_dma_rejections(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  uint32_t word;
  if (image == NULL) {
    REQUIRE(0, "negative sector fixture allocation");
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  /* LBA 3 lies just outside the admitted three-sector geometry. */
  run_rejected_variant(image, (size_t)0x06c, UINT32_C(0xe3a00003),
                       MACHINE_SECTOR_MEDIA_REFUSED, 1);
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  run_rejected_variant(image, (size_t)0x074, UINT32_C(0xe3a00003),
                       MACHINE_SECTOR_REJECTED, 1);
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  run_rejected_variant(image, (size_t)0x084, UINT32_C(0xe3a00002),
                       MACHINE_SECTOR_REJECTED, 1);

  /* A command with its final byte withheld remains incomplete and cannot use
     a destination/length left by a previous setup. */
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  put_word(image, (size_t)0x088, UINT32_C(0xeafffffe));
  {
    provider_state provider;
    machine *instance;
    command_trace trace;
    machine_stop stop;
    (void)memset(&provider, 0, sizeof(provider));
    provider.mode = PROVIDER_SUCCESS;
    instance = new_sector_machine(image, &provider);
    if (instance != NULL) {
      (void)memset(&trace, 0, sizeof(trace));
      REQUIRE(machine_advance_observed(instance, UINT64_C(100), observe_machine,
                                       &trace, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET,
              "incomplete FIFO command spends bounded guest work");
      REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_INCOMPLETE &&
                  provider.calls == (size_t)0 &&
                  read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
              "incomplete command has no scheduled success or provider call");
      REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
              "an incomplete command raises no pending bit");
      machine_destroy(instance);
    } else {
      REQUIRE(0, "incomplete command machine admission");
    }
  }

  sector_image_build(image, SECTOR_IMAGE_SIZE);
  run_rejected_variant(image, (size_t)0x094, UINT32_C(0xe3a00b01),
                       MACHINE_SECTOR_DMA_REJECTED, 1);

  /* Point DMA to an aligned span whose final eight bytes exceed 2 MiB DRAM. */
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  put_word(image, (size_t)0x08c, UINT32_C(0xe59f006c));
  put_word(image, (size_t)0x100, UINT32_C(0x001ff808));
  run_rejected_variant(image, (size_t)0x100, UINT32_C(0x001ff808),
                       MACHINE_SECTOR_DMA_REJECTED, 1);
  (void)word;
  (void)free(image);
}

static void test_missing_fresh_dma_and_provider_short(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  provider_state provider;
  machine *instance;
  command_trace trace;
  machine_stop stop;
  if (image == NULL) {
    REQUIRE(0, "sector control fixture allocation");
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  /* Accepted command without fresh address and/or length stays pending. CMP
     replaces each individual setup store so the core still runs a supported
     opcode and each missing write is isolated. */
  {
    const size_t missing_store_offsets[3] = {
        (size_t)0x090, (size_t)0x098, (size_t)0x090};
    const int remove_length_too[3] = {0, 0, 1};
    size_t case_index;
    for (case_index = 0U; case_index < (size_t)3; case_index += (size_t)1) {
      sector_image_build(image, SECTOR_IMAGE_SIZE);
      put_word(image, missing_store_offsets[case_index], UINT32_C(0xe3500000));
      if (remove_length_too[case_index] != 0) {
        put_word(image, (size_t)0x098, UINT32_C(0xe3500000));
      }
      (void)memset(&provider, 0, sizeof(provider));
      provider.mode = PROVIDER_SUCCESS;
      instance = new_sector_machine(image, &provider);
      if (instance != NULL) {
        (void)memset(&trace, 0, sizeof(trace));
        REQUIRE(machine_advance_observed(instance, UINT64_C(200),
                                         observe_machine, &trace, NULL,
                                         &stop) == MACHINE_STATUS_BUDGET,
                "command without fresh DMA setup continues to poll safely");
        REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT &&
                    provider.calls == (size_t)0 &&
                    read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
                "both DMA address and length must be freshly programmed");
        machine_destroy(instance);
      } else {
        REQUIRE(0, "missing-DMA machine admission");
      }
    }
  }

  sector_image_build(image, SECTOR_IMAGE_SIZE);
  (void)memset(&provider, 0, sizeof(provider));
  provider.mode = PROVIDER_SHORT;
  instance = new_sector_machine(image, &provider);
  if (instance != NULL) {
    (void)memset(&trace, 0, sizeof(trace));
    REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)),
            "short-provider fixture reaches DMA programming");
    REQUIRE(finish_to_deadline(instance, &provider, &trace),
            "short provider is called at the bounded deadline");
    REQUIRE(machine_sector_status(instance) ==
                MACHINE_SECTOR_PROVIDER_FAILED &&
                read_is(instance, SECTOR_DEST, UINT32_C(0x0000005a)) &&
                read_is(instance, UINT32_C(0x03400040), UINT32_C(0)),
            "short provider output leaves destination and completion untouched");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "short-provider machine admission");
  }
  (void)free(image);
}

static void test_explicit_zero_dma_address(void) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  provider_state provider;
  machine *instance;
  command_trace trace;
  if (image == NULL) {
    REQUIRE(0, "zero-destination fixture allocation");
    return;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  put_word(image, (size_t)0x08c, UINT32_C(0xe3a00000));
  (void)memset(&provider, 0, sizeof(provider));
  provider.mode = PROVIDER_SUCCESS;
  instance = new_sector_machine(image, &provider);
  if (instance != NULL) {
    (void)memset(&trace, 0, sizeof(trace));
    REQUIRE(run_to_dma_program(instance, &trace, UINT64_C(200)) &&
                finish_to_deadline(instance, &provider, &trace),
            "explicit address zero is distinguishable from absent setup");
    REQUIRE(provider.calls == (size_t)1 &&
                machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE &&
                read_is(instance, UINT32_C(0), expected_word((size_t)0)),
            "explicit zero destination is admitted as aligned DRAM");
    machine_destroy(instance);
  } else {
    REQUIRE(0, "zero-destination machine admission");
  }
  (void)free(image);
}

static void test_admission_edges(void) {
  machine *instance = NULL;
  provider_state provider;
  (void)memset(&provider, 0, sizeof(provider));
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK && instance != NULL,
          "media admission machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_attach_media(instance, UINT64_C(0), provide_sector,
                               &provider) == MACHINE_STATUS_INVALID,
          "zero-sector geometry is refused");
  REQUIRE(machine_attach_media(instance, UINT64_C(6145), provide_sector,
                               &provider) == MACHINE_STATUS_INVALID,
          "non-sector-aligned geometry is refused");
  REQUIRE(machine_attach_media(instance, UINT64_C(2048), NULL, &provider) ==
              MACHINE_STATUS_INVALID,
          "missing provider is refused");
  REQUIRE(machine_attach_media(instance, UINT64_C(2048), provide_sector,
                               &provider) == MACHINE_STATUS_OK,
          "one cooked sector with a provider is admitted");
  machine_destroy(instance);
}

static int write_fixture(const char *path) {
  uint8_t *image = (uint8_t *)malloc(SECTOR_IMAGE_SIZE);
  FILE *file;
  size_t written;
  int close_status;
  if (image == NULL) {
    return 0;
  }
  sector_image_build(image, SECTOR_IMAGE_SIZE);
  file = fopen(path, "wb");
  if (file == NULL) {
    (void)free(image);
    return 0;
  }
  written = fwrite(image, (size_t)1, SECTOR_IMAGE_SIZE, file);
  close_status = fclose(file);
  (void)free(image);
  return written == SECTOR_IMAGE_SIZE && close_status == 0;
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc != 1) {
    (void)fprintf(stderr,
                  "usage: sector_witness [--write-fixture PATH]\n");
    return EXIT_FAILURE;
  }
  test_admission_edges();
  test_poll_access_width();
  test_positive_and_failed_rearm();
  test_reselect_cannot_reuse_previous_dma();
  test_command_and_dma_rejections();
  test_missing_fresh_dma_and_provider_short();
  test_explicit_zero_dma_address();
  if (failures != 0U) {
    (void)fprintf(stderr, "sector witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("sector witness: pass");
  return EXIT_SUCCESS;
}
