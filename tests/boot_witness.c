#include "../fixtures/boot_image.h"
#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG_CAPACITY 128U

typedef struct event_log {
  machine_event events[LOG_CAPACITY];
  size_t count;
  int overflow;
} event_log;

static unsigned failures;

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

#define REQUIRE(condition, label)                                             \
  do {                                                                         \
    if (!(condition)) {                                                        \
      (void)fprintf(stderr, "FAIL: %s\n", (label));                            \
      failures += 1U;                                                          \
    }                                                                          \
  } while (0)

static void observe(void *context, const machine_event *event) {
  event_log *log = (event_log *)context;
  if (log->count < LOG_CAPACITY) {
    log->events[log->count] = *event;
    log->count += 1U;
  } else {
    log->overflow = 1;
  }
}

static void put_be32(uint8_t *bytes, size_t offset, uint32_t value) {
  bytes[offset] = (uint8_t)(value >> 24U);
  bytes[offset + 1U] = (uint8_t)(value >> 16U);
  bytes[offset + 2U] = (uint8_t)(value >> 8U);
  bytes[offset + 3U] = (uint8_t)value;
}

static int write_bytes(const char *path, const uint8_t *bytes, size_t length) {
  FILE *file;
  size_t written;
  if (path == NULL || bytes == NULL) {
    return 0;
  }
  file = fopen(path, "wb");
  if (file == NULL) {
    return 0;
  }
  written = fwrite(bytes, 1U, length, file);
  if (fclose(file) != 0 || written != length) {
    return 0;
  }
  return 1;
}

static size_t count_kind(const event_log *log, machine_event_kind kind) {
  size_t count = 0U;
  size_t index;
  for (index = 0U; index < log->count; index += 1U) {
    if (log->events[index].kind == kind) {
      count += 1U;
    }
  }
  return count;
}

static const machine_event *find_event(const event_log *log,
                                       machine_event_kind kind,
                                       size_t ordinal) {
  size_t index;
  size_t found = 0U;
  for (index = 0U; index < log->count; index += 1U) {
    if (log->events[index].kind == kind) {
      if (found == ordinal) {
        return &log->events[index];
      }
      found += 1U;
    }
  }
  return NULL;
}

static int stops_equal(const machine_stop *left, const machine_stop *right) {
  return left->reason == right->reason && left->stage == right->stage &&
         left->tick == right->tick && left->cpu_address == right->cpu_address;
}

static int trace_equal(const event_log *left, const event_log *right) {
  size_t index;
  if (left->count != right->count || left->overflow != right->overflow) {
    return 0;
  }
  for (index = 0U; index < left->count; index += 1U) {
    const machine_event *a = &left->events[index];
    const machine_event *b = &right->events[index];
    if (a->kind != b->kind || a->tick != b->tick ||
        a->instruction_address != b->instruction_address ||
        a->address != b->address || a->value != b->value ||
        a->bus_status != b->bus_status ||
        a->mapping_before != b->mapping_before ||
        a->mapping_after != b->mapping_after ||
        a->fetch_from_dram != b->fetch_from_dram ||
        a->access != b->access || a->mode != b->mode ||
        a->exception != b->exception || a->from_mode != b->from_mode ||
        a->to_mode != b->to_mode || a->vector != b->vector ||
        a->saved_address != b->saved_address) {
      return 0;
    }
  }
  return 1;
}

static int positive_predicate(machine *instance, event_log *log) {
  static const uint32_t expected_fetches[8] = {
      UINT32_C(0x00000000), UINT32_C(0x03000010), UINT32_C(0x03000014),
      UINT32_C(0x03000018), UINT32_C(0x0300001c), UINT32_C(0x03000020),
      UINT32_C(0x03000024), UINT32_C(0x00000100)};
  machine_stop stop;
  uint32_t value;
  size_t fetch_index = 0U;
  size_t index;
  int okay = 1;
  machine_status status;

  (void)memset(log, 0, sizeof(*log));
  status = machine_advance(instance, UINT64_C(8), observe, log, &stop);
  okay &= status == MACHINE_STATUS_BUDGET;
  okay &= stop.reason == MACHINE_STATUS_BUDGET;
  okay &= stop.stage == MACHINE_STAGE_BUDGET;
  okay &= stop.tick == UINT64_C(8);
  okay &= stop.cpu_address == UINT32_C(0x00000104);
  okay &= !log->overflow;

  for (index = 0U; index < log->count; index += 1U) {
    if (log->events[index].kind == MACHINE_EVENT_FETCH) {
      okay &= fetch_index < 8U;
      if (fetch_index < 8U) {
        okay &= log->events[index].address == expected_fetches[fetch_index];
        okay &= log->events[index].bus_status == MACHINE_BUS_OK;
        okay &= log->events[index].tick == (uint64_t)fetch_index;
      }
      fetch_index += 1U;
    }
  }
  okay &= fetch_index == 8U;
  okay &= count_kind(log, MACHINE_EVENT_MAPPING) == 1U;
  okay &= count_kind(log, MACHINE_EVENT_WRITE) == 2U;
  okay &= count_kind(log, MACHINE_EVENT_READ) == 3U;

  {
    const machine_event *mapping = find_event(log, MACHINE_EVENT_MAPPING, 0U);
    const machine_event *write = find_event(log, MACHINE_EVENT_WRITE, 1U);
    const machine_event *read = find_event(log, MACHINE_EVENT_READ, 2U);
    const machine_event *last_fetch = find_event(log, MACHINE_EVENT_FETCH, 7U);
    okay &= mapping != NULL && mapping->tick == UINT64_C(2) &&
            mapping->mapping_before == MACHINE_MAPPING_LOW_ROM &&
            mapping->mapping_after == MACHINE_MAPPING_LOW_DRAM;
    okay &= write != NULL && write->tick == UINT64_C(4) &&
            write->instruction_address == UINT32_C(0x0300001c) &&
            write->address == UINT32_C(0x00000100) &&
            write->value == UINT32_C(0xe3a0205a);
    okay &= read != NULL && read->tick == UINT64_C(5) &&
            read->instruction_address == UINT32_C(0x03000020) &&
            read->address == UINT32_C(0x00000100) &&
            read->value == UINT32_C(0xe3a0205a);
    okay &= last_fetch != NULL && last_fetch->value == UINT32_C(0xe3a0205a);
  }

  okay &= machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK;
  okay &= value == UINT32_C(0x5a);
  okay &= machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK;
  okay &= value == UINT32_C(0xe3a0205a);
  okay &= machine_inspect_word(instance, UINT32_C(0x00000100), &value) ==
          MACHINE_STATUS_OK;
  okay &= value == UINT32_C(0xe3a0205a);
  okay &= machine_inspect_word(instance, MACHINE_ROM_BASE + UINT32_C(0x100),
                               &value) == MACHINE_STATUS_OK;
  okay &= value == UINT32_C(0);
  okay &= machine_ticks(instance) == UINT64_C(8);
  return okay;
}

static void test_positive_and_reset(void) {
  machine *instance = NULL;
  event_log first;
  event_log second;
  event_log split;
  machine_stop stop;
  uint32_t value = UINT32_C(99);

  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_load_firmware(instance, boot_image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "authored image admission");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "cold reset low ROM map");
  REQUIRE(machine_advance(instance, UINT64_C(0), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET &&
              stop.tick == UINT64_C(0) &&
              stop.cpu_address == UINT32_C(0),
          "zero budget at reset runs no guest instructions");
  REQUIRE(positive_predicate(instance, &first), "independent positive oracle");

  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK, "explicit cold reset");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "reset restores low ROM map");
  REQUIRE(machine_advance(instance, UINT64_C(3), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET &&
              machine_current_mapping(instance) == MACHINE_MAPPING_LOW_DRAM,
          "reset replay reaches guest DRAM selection");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x100), &value) ==
              MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "reset creates zeroed DRAM");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK,
          "reset again before exact replay");
  REQUIRE(positive_predicate(instance, &second), "positive replay after reset");
  REQUIRE(trace_equal(&first, &second), "reset replay trace equality");

  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK,
          "split replay starts from reset");
  (void)memset(&split, 0, sizeof(split));
  REQUIRE(machine_advance(instance, UINT64_C(3), observe, &split, &stop) ==
              MACHINE_STATUS_BUDGET &&
              stop.tick == UINT64_C(3) &&
              stop.cpu_address == UINT32_C(0x03000018),
          "first split advance returns its boundary");
  REQUIRE(machine_advance(instance, UINT64_C(5), observe, &split, &stop) ==
              MACHINE_STATUS_BUDGET &&
              stop.tick == UINT64_C(8) &&
              stop.cpu_address == UINT32_C(0x00000104),
          "second split advance returns final boundary");
  REQUIRE(trace_equal(&first, &split),
          "split execution reproduces full transcript");
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "split execution reproduces final register state");

  REQUIRE(machine_advance(instance, UINT64_C(0), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "zero budget is bounded");
  REQUIRE(stop.stage == MACHINE_STAGE_BUDGET && stop.tick == UINT64_C(8) &&
              stop.cpu_address == UINT32_C(0x00000104),
          "zero budget preserves next fetch after replay");
  REQUIRE(machine_read_register(instance, 16U, &value) ==
              MACHINE_STATUS_INVALID,
          "register inspection bounds");
  REQUIRE(machine_read_register(instance, 0U, NULL) == MACHINE_STATUS_INVALID,
          "register inspection output validation");
  machine_destroy(instance);
}

static void test_admission_and_owned_firmware(void) {
  static const size_t lengths[] = {
      (size_t)0, (size_t)1, BOOT_IMAGE_SIZE - (size_t)1, BOOT_IMAGE_SIZE,
      BOOT_IMAGE_SIZE + (size_t)1, SIZE_MAX};
  machine *instance = NULL;
  uint8_t *generated;
  event_log log;
  machine_stop stop;
  size_t index;
  uint32_t value;

  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "admission machine");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(1), NULL, NULL, &stop) ==
              MACHINE_STATUS_UNLOADED,
          "unloaded machine has typed outcome");
  REQUIRE(machine_load_firmware(instance, NULL, (size_t)0) ==
              MACHINE_STATUS_ABSENT,
          "absent firmware shape");

  generated = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  REQUIRE(generated != NULL, "fixed-size generated input allocation");
  if (generated == NULL) {
    machine_destroy(instance);
    return;
  }
  (void)memcpy(generated, boot_image, BOOT_IMAGE_SIZE);
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "generated exact-size input admitted");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(2), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "start active session before refused replacement");
  REQUIRE(machine_load_firmware(instance, NULL, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_INVALID,
          "null with nonzero length rejected");
  REQUIRE(machine_load_firmware(instance, NULL, (size_t)0) ==
              MACHINE_STATUS_ABSENT,
          "absent replacement is reported without destroying session");
  REQUIRE(machine_load_firmware(instance, generated, (size_t)0) ==
              MACHINE_STATUS_INVALID,
          "nonnull with zero length rejected");
  for (index = 0U; index < sizeof(lengths) / sizeof(lengths[0]); index += 1U) {
    if (lengths[index] != BOOT_IMAGE_SIZE && lengths[index] != (size_t)0) {
      REQUIRE(machine_load_firmware(instance, generated, lengths[index]) ==
                  MACHINE_STATUS_INVALID,
              "noncanonical length rejected before span access");
    }
  }
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(6), observe, &log, &stop) ==
              MACHINE_STATUS_BUDGET,
          "rejected replacement preserves active session");
  REQUIRE(stop.tick == UINT64_C(8) && stop.cpu_address == UINT32_C(0x104),
          "preserved session reaches original budget boundary");
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "preserved session produces original result");

  (void)memset(generated, 0, BOOT_IMAGE_SIZE);
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK,
          "reset uses owned firmware after caller overwrite");
  REQUIRE(positive_predicate(instance, &log),
          "owned firmware survives caller source overwrite");
  (void)free(generated);
  machine_destroy(instance);
}

static void test_register_mov(void) {
  static const struct {
    uint32_t word;
    uint32_t value;
    uint32_t next;
  } forms[] = {
      {0xe1a03080U, 0xb4U, 0x14U}, /* MOV with LSL #1. */
      {0xe1b03000U, 0x5aU, 0x10U}, /* MOVS clears Z, so BEQ falls through. */
      {0xe1a0300fU, 0x10U, 0x14U}, /* PC as source. */
  };
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  uint32_t value;
  size_t i;

  REQUIRE(image != NULL, "register MOV fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK,
          "register MOV machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe3a0005a)); /* MOV r0, #0x5a. */
  put_be32(image, 4U, UINT32_C(0xe350005a)); /* CMP r0, #0x5a sets Z. */
  put_be32(image, 8U, UINT32_C(0xe1a03000)); /* MOV r3, r0. */
  put_be32(image, 12U, UINT32_C(0x0a000000)); /* BEQ to 0x14. */
  put_be32(image, 16U, UINT32_C(0xee000000)); /* Failure stop. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "register MOV fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x14),
          "register MOV advances and preserves flags for the following branch");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "register MOV copies a nonzero value");
  for (i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
    put_be32(image, 8U, forms[i].word);
    REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
                MACHINE_STATUS_OK,
            "MOV form fixture admission");
    REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
                MACHINE_STATUS_BUDGET && stop.cpu_address == forms[i].next,
            "MOV form executes with its flag effect");
    REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
                value == forms[i].value,
            "MOV form writes its operand");
  }
  put_be32(image, 8U, UINT32_C(0xe1a0f000)); /* PC as destination. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "MOV to PC fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 0x5cU,
          "MOV to PC drops the low bits of its target");
  free(image);
  machine_destroy(instance);
}

static void test_cpsr_write_preserves_reset_control(void) {
  static const uint32_t refused[] = {
      UINT32_C(0x400001d3), /* A reserved bit is set. */
      UINT32_C(0x400000c0), /* Unmodelled modes. */
      UINT32_C(0x400000d4),
      UINT32_C(0x400000df),
      UINT32_C(0x400000f3), /* Bit 5 is reserved. */
  };
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  size_t i;

  REQUIRE(image != NULL, "CPSR fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "CPSR machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f4008)); /* LDR r4, [pc, #8]. */
  put_be32(image, 4U, UINT32_C(0xe129f004)); /* MSR CPSR, r4. */
  put_be32(image, 8U, UINT32_C(0x0a000001)); /* BEQ to 0x14. */
  put_be32(image, 12U, UINT32_C(0xee000000)); /* Failure stop. */
  put_be32(image, 16U, UINT32_C(0x400000d3)); /* Z and reset control. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "CPSR fixture admission");
  REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x14),
          "CPSR write updates flags without changing reset control");
  for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
    put_be32(image, 16U, refused[i]);
    REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
                MACHINE_STATUS_OK,
            "unsupported CPSR fixture admission");
    REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                MACHINE_STATUS_UNSUPPORTED &&
                stop.stage == MACHINE_STAGE_DECODE && stop.tick == 1U &&
                stop.cpu_address == 4U,
            "unsupported CPSR change stops before continuing execution");
  }
  free(image);
  machine_destroy(instance);
}

static void test_supervisor_saved_status(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  uint32_t value;

  REQUIRE(image != NULL, "SPSR fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "SPSR machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f4008)); /* LDR r4, [pc, #8]. */
  put_be32(image, 4U, UINT32_C(0xe169f004)); /* MSR SPSR, r4. */
  put_be32(image, 8U, UINT32_C(0x1a000001)); /* BNE to 0x14. */
  put_be32(image, 12U, UINT32_C(0xee000000)); /* Failure stop. */
  put_be32(image, 16U, UINT32_C(0x400000d3)); /* Z set in the saved value. */
  put_be32(image, 20U, UINT32_C(0xe14f5000)); /* MRS r5, SPSR. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "SPSR fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x18),
          "SPSR write leaves the live Z flag clear");
  REQUIRE(machine_read_register(instance, 5U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x400000d3),
          "SPSR read returns the saved flags and control bits");

  put_be32(image, 16U, UINT32_C(0x400001d3)); /* Reserved bit set. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "reserved-bit SPSR fixture admission");
  REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == 4U,
          "SPSR rejects a write with reserved bits set");

  put_be32(image, 0U, UINT32_C(0xe14f5000)); /* Read before guest write. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "cold SPSR fixture admission");
  REQUIRE(machine_advance(instance, 1U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == 0U,
          "cold reset does not expose an unspecified saved status value");
  free(image);
  machine_destroy(instance);
}

static void test_clio_config_word(uint32_t address, uint32_t config,
                                  uint32_t readback, uint32_t refused) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  uint32_t value;
  machine_stop stop;

  REQUIRE(image != NULL, "CLIO configuration fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "CLIO configuration machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f1014));  /* LDR r1, [pc, #20]. */
  put_be32(image, 4U, UINT32_C(0xe59f2014));  /* LDR r2, [pc, #20]. */
  put_be32(image, 8U, UINT32_C(0xe5812000));  /* STR r2, [r1]. */
  put_be32(image, 12U, UINT32_C(0xe5913000)); /* LDR r3, [r1]. */
  put_be32(image, 16U, UINT32_C(0xe59f2010)); /* LDR r2, [pc, #16]. */
  put_be32(image, 20U, UINT32_C(0xe5812000)); /* STR r2, [r1]. */
  put_be32(image, 28U, address);
  put_be32(image, 32U, config);
  put_be32(image, 40U, refused);

  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "CLIO configuration fixture admission");
  REQUIRE(machine_inspect_word(instance, address, &value) == MACHINE_STATUS_OK &&
              value == 0U,
          "CLIO configuration word starts at its reset value");
  REQUIRE(machine_advance(instance, 6U, NULL, NULL, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.cpu_address == 20U,
          "reserved CLIO configuration bits cause a data-write stop");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == readback,
          "guest reads back the CLIO configuration fields");
  REQUIRE(machine_inspect_word(instance, address, &value) == MACHINE_STATUS_OK &&
              value == readback,
          "refused CLIO writes preserve all accepted fields");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              machine_inspect_word(instance, address, &value) == MACHINE_STATUS_OK &&
              value == 0U,
          "a cold reset clears the CLIO configuration word");
  free(image);
  machine_destroy(instance);
}

static void test_clio_power_on_latch(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  uint32_t value;

  REQUIRE(image != NULL, "CLIO cold-reset fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK,
          "CLIO cold-reset machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f101c));  /* LDR r1, [pc, #28]. */
  put_be32(image, 4U, UINT32_C(0xe5912000));  /* LDR r2, [r1]. */
  put_be32(image, 8U, UINT32_C(0xe3a03001));  /* MOV r3, #1. */
  put_be32(image, 12U, UINT32_C(0xe5813000)); /* STR r3, [r1]. */
  put_be32(image, 16U, UINT32_C(0xe5914000)); /* LDR r4, [r1]. */
  put_be32(image, 20U, UINT32_C(0xe3a03000)); /* MOV r3, #0. */
  put_be32(image, 24U, UINT32_C(0xe5813000)); /* STR r3, [r1]. */
  put_be32(image, 28U, UINT32_C(0xe5814000)); /* STR r4, [r1]. */
  put_be32(image, 32U, UINT32_C(0xe5915000)); /* LDR r5, [r1]. */
  put_be32(image, 36U, UINT32_C(0x03400028));
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "CLIO cold-reset fixture admission");
  REQUIRE(machine_advance(instance, 9U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 36U,
          "guest can read and acknowledge the CLIO power-on latch");
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == 1U,
          "cold reset sets only the CLIO power-on latch");
  REQUIRE(machine_read_register(instance, 4U, &value) == MACHINE_STATUS_OK &&
              value == 1U,
          "writing one preserves a set latch");
  REQUIRE(machine_read_register(instance, 5U, &value) == MACHINE_STATUS_OK &&
              value == 0U,
          "writing zero clears the latch and writing one cannot reassert it");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              machine_inspect_word(instance, UINT32_C(0x03400028), &value) ==
                  MACHINE_STATUS_OK && value == 1U,
          "a new cold reset reasserts the latch");

  put_be32(image, 8U, UINT32_C(0xe3a03010)); /* Request CLIO soft reset. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unsupported CLIO reset fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.cpu_address == 12U,
          "unmodeled CLIO reset commands are refused");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x03400028), &value) ==
              MACHINE_STATUS_OK && value == 1U,
          "a refused CLIO command leaves the latch intact");
  free(image);
  machine_destroy(instance);
}

static void test_madam_revision_diagnostic_write(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  event_log log = {0};
  const machine_event *write;

  REQUIRE(image != NULL, "MADAM diagnostic fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "MADAM machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f1008));  /* LDR r1, [pc, #8]. */
  put_be32(image, 4U, UINT32_C(0xe3a020a5));  /* MOV r2, #0xa5. */
  put_be32(image, 8U, UINT32_C(0xe5812000));  /* STR r2, [r1]. */
  put_be32(image, 12U, UINT32_C(0xe5812008)); /* STR r2, [r1, #8]. */
  put_be32(image, 16U, UINT32_C(0x03300000));
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "MADAM diagnostic fixture admission");
  REQUIRE(machine_advance(instance, 4U, observe, &log, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.cpu_address == 12U,
          "only the revision diagnostic write succeeds");
  write = find_event(&log, MACHINE_EVENT_WRITE, 0U);
  REQUIRE(write != NULL && write->address == UINT32_C(0x03300000) &&
              write->value == UINT32_C(0xa5) && write->bus_status == MACHINE_BUS_OK,
          "the diagnostic write is observable as a successful bus transfer");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "MADAM diagnostic write does not change the low mapping");
  free(image);
  machine_destroy(instance);
}

static void test_brooktree_register_writes(void) {
  static const uint32_t offsets[] = {0x00U, 0x04U, 0x08U, 0x18U};
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  event_log log = {0};
  size_t index;

  REQUIRE(image != NULL, "Brooktree write fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "Brooktree machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f1018));  /* LDR r1, [pc, #24]. */
  put_be32(image, 4U, UINT32_C(0xe3a020a5));  /* MOV r2, #0xa5. */
  put_be32(image, 8U, UINT32_C(0xe5812000));  /* STR r2, [r1]. */
  put_be32(image, 12U, UINT32_C(0xe5812004)); /* STR r2, [r1, #4]. */
  put_be32(image, 16U, UINT32_C(0xe5812008)); /* STR r2, [r1, #8]. */
  put_be32(image, 20U, UINT32_C(0xe5812018)); /* STR r2, [r1, #24]. */
  put_be32(image, 24U, UINT32_C(0xe581200c)); /* STR r2, [r1, #12]. */
  put_be32(image, 32U, UINT32_C(0x03100000));
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "Brooktree write fixture admission");
  REQUIRE(machine_advance(instance, 7U, observe, &log, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.cpu_address == 24U,
          "the four observed encoder offsets succeed and offset 12 stops");
  for (index = 0U; index < sizeof(offsets) / sizeof(offsets[0]); index++) {
    const machine_event *write = find_event(&log, MACHINE_EVENT_WRITE, index);
    uint32_t value = 0U;
    REQUIRE(write != NULL &&
                write->address == UINT32_C(0x03100000) + offsets[index] &&
                write->value == UINT32_C(0xa5) &&
                write->bus_status == MACHINE_BUS_OK,
            "each encoder write is observable as a successful bus transfer");
    REQUIRE(machine_inspect_word(instance,
                                 UINT32_C(0x03100000) + offsets[index],
                                 &value) == MACHINE_STATUS_DATA_UNMAPPED,
            "the encoder registers stay unreadable");
  }
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "encoder writes do not change the low mapping");
  REQUIRE(machine_inert_accesses(instance) == UINT64_C(4),
          "the four accepted encoder stores are counted and the refused one is not");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              machine_inert_accesses(instance) == UINT64_C(0),
          "reset clears the inert count");
  REQUIRE(machine_inert_accesses(NULL) == UINT64_C(0),
          "a null instance has no inert accesses");
  free(image);
  machine_destroy(instance);
}

static void test_immediate_and(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  uint32_t value;

  REQUIRE(image != NULL, "immediate AND fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "immediate AND machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe3a004ff)); /* MOV r0, #0xff000000. */
  put_be32(image, 4U, UINT32_C(0xe35004ff)); /* CMP sets Z. */
  put_be32(image, 8U, UINT32_C(0xe2003102)); /* AND r3, r0, #0x80000000. */
  put_be32(image, 12U, UINT32_C(0x0a000000)); /* BEQ to 0x14. */
  put_be32(image, 16U, UINT32_C(0xee000000)); /* Failure stop. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "immediate AND fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x14),
          "immediate AND preserves the flags used by the branch");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x80000000),
          "immediate AND applies the rotated mask");
  put_be32(image, 8U, UINT32_C(0xe2103102)); /* ANDS r3, r0, #0x80000000. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "ANDS fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x10),
          "ANDS clears Z, so the branch falls through");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x80000000),
          "ANDS writes its result");
  free(image);
  machine_destroy(instance);
}

static void test_branch_with_link(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;
  uint32_t value;

  REQUIRE(image != NULL, "branch-link fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "branch-link machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0x0b000002));  /* BLEQ to 0x10 skips on reset. */
  put_be32(image, 4U, UINT32_C(0xeb000001));  /* BL forward to 0x10. */
  put_be32(image, 16U, UINT32_C(0xebfffffb)); /* BL backward to 0x04. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "branch-link fixture admission");
  REQUIRE(machine_advance(instance, 1U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 4U &&
              machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == 0U,
          "a skipped BL advances without writing LR");
  REQUIRE(machine_advance(instance, 1U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 16U &&
              machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == 8U,
          "forward BL writes the return address and branches");
  REQUIRE(machine_advance(instance, 1U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 4U &&
              machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == 20U,
          "backward BL sign-extends its displacement and replaces LR");
  free(image);
  machine_destroy(instance);
}

static void test_supervisor_return(void) {
  machine *instance = NULL;
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, 1U);
  machine_stop stop;

  REQUIRE(image != NULL, "supervisor return fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "supervisor return machine");
  if (image == NULL || instance == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f4014));  /* LDR r4, [pc, #20]. */
  put_be32(image, 4U, UINT32_C(0xe169f004));  /* MSR SPSR, r4. */
  put_be32(image, 8U, UINT32_C(0xeb000002));  /* BL to 0x18. */
  put_be32(image, 12U, UINT32_C(0x0a000003)); /* BEQ to 0x20. */
  put_be32(image, 16U, UINT32_C(0xee000000)); /* Failure stop. */
  put_be32(image, 24U, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  put_be32(image, 28U, UINT32_C(0x400000d3)); /* Saved Z and reset control. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "supervisor return fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 32U,
          "supervisor return restores flags and resumes at the link address");

  put_be32(image, 28U, UINT32_C(0x400000d2)); /* Saved IRQ mode. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "return to IRQ fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == 32U,
          "supervisor return into another mode resumes at the link address");

  put_be32(image, 28U, UINT32_C(0x400000df)); /* Unmodelled saved mode. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unmodelled saved mode fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED && stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == 4U,
          "an unmodelled processor mode is refused when it is saved");

  put_be32(image, 28U, UINT32_C(0x400000d3));
  put_be32(image, 4U, UINT32_C(0xe1a00000)); /* No saved status. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unwritten return fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED && stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == 24U,
          "return without a saved status stops at decode");

  put_be32(image, 4U, UINT32_C(0xe169f004));  /* MSR SPSR, r4. */
  put_be32(image, 8U, UINT32_C(0xe321f0d0));  /* MSR CPSR_c, user. */
  put_be32(image, 12U, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "user return fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED && stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == 12U,
          "return from user mode stops at decode");
  free(image);
  machine_destroy(instance);
}

static void test_first_stops_and_budgets(void) {
  machine *instance = NULL;
  uint8_t *generated;
  machine_stop first;
  machine_stop repeated;
  event_log log;

  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "stop machine");
  if (instance == NULL) {
    return;
  }
  generated = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  REQUIRE(generated != NULL, "stop fixture allocation");
  if (generated == NULL) {
    machine_destroy(instance);
    return;
  }

  (void)memset(generated, 0, BOOT_IMAGE_SIZE);
  put_be32(generated, (size_t)0, UINT32_C(0xee000000));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unsupported fixture admission");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(8), observe, &log, &first) ==
              MACHINE_STATUS_UNSUPPORTED,
          "unsupported instruction stops");
  REQUIRE(first.stage == MACHINE_STAGE_DECODE && first.tick == UINT64_C(0) &&
              first.cpu_address == UINT32_C(0),
          "unsupported instruction first-stop details");
  REQUIRE(machine_advance(instance, UINT64_C(8), observe, &log, &repeated) ==
              MACHINE_STATUS_UNSUPPORTED &&
              stops_equal(&first, &repeated) && machine_ticks(instance) == 1U,
          "terminal fault remains sticky");

  (void)memset(generated, 0, BOOT_IMAGE_SIZE);
  put_be32(generated, (size_t)0, UINT32_C(0xeafffffe));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "branch fixture admission");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(16), observe, &log, &first) ==
              MACHINE_STATUS_BUDGET,
          "loop stops at exact work budget");
  REQUIRE(first.tick == UINT64_C(16) && first.cpu_address == UINT32_C(0) &&
              machine_ticks(instance) == UINT64_C(16),
          "branch-to-self consumes sixteen attempts");
  REQUIRE(machine_advance(instance, UINT64_C(0), NULL, NULL, &repeated) ==
              MACHINE_STATUS_BUDGET &&
              repeated.tick == UINT64_C(16) &&
              repeated.cpu_address == UINT32_C(0),
          "zero budget on a loop does no guest work");

  (void)memset(generated, 0, BOOT_IMAGE_SIZE);
  put_be32(generated, (size_t)0, UINT32_C(0xe59ff000));
  put_be32(generated, (size_t)8, UINT32_C(0x00000041));
  put_be32(generated, (size_t)0x40U, UINT32_C(0xe3a0205a)); /* MOV r2, #0x5a. */
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unaligned target fixture admission");
  {
    uint32_t marker = 0U;
    REQUIRE(machine_advance(instance, UINT64_C(2), NULL, NULL, &first) ==
                    MACHINE_STATUS_BUDGET &&
                first.cpu_address == UINT32_C(0x44) &&
                machine_read_register(instance, 2U, &marker) ==
                    MACHINE_STATUS_OK &&
                marker == UINT32_C(0x5a),
            "LDR to PC drops the low bits of its target");
  }

  (void)memset(generated, 0, BOOT_IMAGE_SIZE);
  put_be32(generated, (size_t)0, UINT32_C(0xe59ff000));
  put_be32(generated, (size_t)8, UINT32_C(0x0007f000));
  put_be32(generated, (size_t)0x7f000U, UINT32_C(0xe59f1ffc));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "out-of-map data fixture admission");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(4), observe, &log, &first) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "aligned out-of-map LDR is typed");
  REQUIRE(first.stage == MACHINE_STAGE_DATA_READ && first.tick == UINT64_C(1) &&
              first.cpu_address == UINT32_C(0x0007f000),
          "data fault first-stop details");
  REQUIRE(count_kind(&log, MACHINE_EVENT_READ) == 2U &&
              find_event(&log, MACHINE_EVENT_READ, 1U)->address ==
                  UINT32_C(0x00080004) &&
              find_event(&log, MACHINE_EVENT_READ, 1U)->bus_status ==
                  MACHINE_BUS_UNMAPPED,
          "data fault records literal bus address");

  (void)free(generated);
  machine_destroy(instance);
}

static void test_mapping_sensitive_negative(void) {
  machine *instance = NULL;
  uint8_t *generated;
  event_log log;
  machine_stop stop;
  const machine_event *mapping;
  uint32_t value;
  int positive;

  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "negative machine");
  if (instance == NULL) {
    return;
  }
  generated = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  REQUIRE(generated != NULL, "negative fixture allocation");
  if (generated == NULL) {
    machine_destroy(instance);
    return;
  }
  (void)memcpy(generated, boot_image, BOOT_IMAGE_SIZE);
  put_be32(generated, (size_t)0x14U, UINT32_C(0xe3a00000));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "mapping-sensitive fixture admission");
  positive = positive_predicate(instance, &log);
  REQUIRE(!positive,
          "same fixed positive predicate rejects changed mapping");
  REQUIRE(machine_advance(instance, UINT64_C(8), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "changed replay runs on through zeroed DRAM");
  REQUIRE(stop.tick == UINT64_C(16) && stop.cpu_address == UINT32_C(0x124),
          "changed replay loses RAM instruction");
  mapping = find_event(&log, MACHINE_EVENT_MAPPING, 0U);
  REQUIRE(mapping != NULL && mapping->tick == UINT64_C(4),
          "later store causes delayed mapping");
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "changed replay does not produce positive result");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x100), &value) ==
              MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "triggering low store payload is discarded");
  (void)free(generated);
  machine_destroy(instance);
}

static void test_upper_low_window_write(void) {
  machine *instance = NULL;
  uint8_t *generated;
  event_log log;
  machine_stop stop;
  const machine_event *mapping;
  uint32_t value;

  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK,
          "upper-window machine create");
  if (instance == NULL) {
    return;
  }
  generated = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  REQUIRE(generated != NULL, "upper-window fixture allocation");
  if (generated == NULL) {
    machine_destroy(instance);
    return;
  }
  put_be32(generated, (size_t)0, UINT32_C(0xe59f0000));
  put_be32(generated, (size_t)4, UINT32_C(0xe5801000));
  put_be32(generated, (size_t)8, UINT32_C(0x00080000));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "upper-window fixture admission");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x00080000), &value) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "upper low-window bytes are not backed ROM");
  REQUIRE(machine_inspect_word(instance,
                               MACHINE_ROM_BASE + UINT32_C(0x00080000),
                               &value) == MACHINE_STATUS_DATA_UNMAPPED,
          "upper permanent-ROM bytes are not backed ROM");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(2), observe, &log, &stop) ==
              MACHINE_STATUS_BUDGET,
          "upper-window guest store is executed");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_DRAM,
          "write in full low decode window selects DRAM");
  mapping = find_event(&log, MACHINE_EVENT_MAPPING, 0U);
  REQUIRE(mapping != NULL && mapping->tick == UINT64_C(1) &&
              mapping->instruction_address == UINT32_C(0x00000004) &&
              mapping->address == UINT32_C(0x00080000),
          "upper-window remap event is explicit");
  put_be32(generated, (size_t)4, UINT32_C(0xe5c01000));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "byte-triggered upper-window fixture admission");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(2), observe, &log, &stop) ==
              MACHINE_STATUS_BUDGET,
          "upper-window guest byte store is executed");
  mapping = find_event(&log, MACHINE_EVENT_MAPPING, 0U);
  REQUIRE(mapping != NULL && mapping->tick == UINT64_C(1) &&
              mapping->address == UINT32_C(0x00080000) &&
              mapping->mapping_before == MACHINE_MAPPING_LOW_ROM &&
              mapping->mapping_after == MACHINE_MAPPING_LOW_DRAM,
          "byte-triggered remap is observed with the same mapping transition");
  (void)free(generated);
  machine_destroy(instance);
}

static void test_instances_and_edges(void) {
  static const uint32_t edge_words[] = {
      UINT32_C(0xe1a00000), UINT32_C(0xe3b00000), UINT32_C(0xe5901001),
      UINT32_C(0xe5b01000), UINT32_C(0xe5911000), UINT32_C(0xea000000),
      UINT32_C(0xeb000000), UINT32_C(0xe590f000), UINT32_C(0xf3a00000),
      UINT32_C(0xe5101000), UINT32_C(0xe5d0f000)};
  static const machine_status edge_statuses[] = {
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_BUDGET,
      MACHINE_STATUS_DATA_UNALIGNED, MACHINE_STATUS_BUDGET,
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_BUDGET, MACHINE_STATUS_BUDGET,
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_UNSUPPORTED,
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_UNSUPPORTED};
  machine *left = NULL;
  machine *right = NULL;
  uint8_t *generated;
  machine_stop stop;
  event_log left_log;
  event_log right_log;
  uint32_t value;
  size_t index;

  REQUIRE(machine_create(&left) == MACHINE_STATUS_OK, "left instance create");
  REQUIRE(machine_create(&right) == MACHINE_STATUS_OK, "right instance create");
  if (left == NULL || right == NULL) {
    machine_destroy(left);
    machine_destroy(right);
    return;
  }
  REQUIRE(machine_load_firmware(left, boot_image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "left firmware load");
  REQUIRE(machine_load_firmware(right, boot_image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "right firmware load");
  (void)memset(&right_log, 0, sizeof(right_log));
  (void)memset(&left_log, 0, sizeof(left_log));
  REQUIRE(machine_advance(left, UINT64_C(3), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "left partial timeline");
  REQUIRE(machine_advance(right, UINT64_C(8), observe, &right_log, &stop) ==
              MACHINE_STATUS_BUDGET,
          "right complete timeline");
  REQUIRE(machine_read_register(left, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "left instance is independent");
  REQUIRE(machine_advance(left, UINT64_C(5), observe, &left_log, &stop) ==
              MACHINE_STATUS_BUDGET,
          "left resumed timeline");
  REQUIRE(machine_read_register(left, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "left resumes independently");
  REQUIRE(machine_read_register(right, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "right result survives interleaving");
  machine_destroy(left);
  machine_destroy(right);

  generated = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  REQUIRE(generated != NULL, "edge vector allocation");
  if (generated == NULL) {
    return;
  }
  REQUIRE(machine_create(&left) == MACHINE_STATUS_OK, "edge machine create");
  if (left == NULL) {
    (void)free(generated);
    return;
  }
  for (index = 0U; index < sizeof(edge_words) / sizeof(edge_words[0]);
       index += 1U) {
    (void)memset(generated, 0, BOOT_IMAGE_SIZE);
    put_be32(generated, (size_t)0, edge_words[index]);
    REQUIRE(machine_load_firmware(left, generated, BOOT_IMAGE_SIZE) ==
                MACHINE_STATUS_OK,
            "bounded opcode vector admission");
    REQUIRE(machine_advance(left, UINT64_C(1), NULL, NULL, &stop) ==
                edge_statuses[index],
            "opcode and address edge has fixed outcome");
    REQUIRE(stop.tick <= UINT64_C(1), "opcode edge is bounded");
  }
  (void)free(generated);
  machine_destroy(left);
}

static int export_fixture(const char *path, size_t length) {
  uint8_t *short_image;
  int okay;
  if (length == BOOT_IMAGE_SIZE) {
    return write_bytes(path, boot_image, BOOT_IMAGE_SIZE);
  }
  short_image = (uint8_t *)calloc(length == 0U ? 1U : length, 1U);
  if (short_image == NULL) {
    return 0;
  }
  okay = write_bytes(path, short_image, length);
  (void)free(short_image);
  return okay;
}

static uint8_t *create_full_rom_fixture(void) {
  uint8_t *image = (uint8_t *)calloc((size_t)MACHINE_FZ1_ROM_SIZE, (size_t)1);
  if (image == NULL) {
    return NULL;
  }
  /* Enter the upper reset alias, then execute the last three ROM words. */
  put_be32(image, (size_t)0, UINT32_C(0xe59ff000));
  put_be32(image, (size_t)8, UINT32_C(0x00080000));
  put_be32(image, (size_t)0x80000, UINT32_C(0xe5df2008));
  put_be32(image, (size_t)0x80004, UINT32_C(0xe59ff000));
  put_be32(image, (size_t)0x8000c, UINT32_C(0x030ffff4));
  put_be32(image, (size_t)0x80010, UINT32_C(0x5a000000));
  put_be32(image, (size_t)0xffff4, UINT32_C(0xe3a00000));
  put_be32(image, (size_t)0xffff8, UINT32_C(0xe5800000));
  put_be32(image, (size_t)0xffffc, UINT32_C(0xe3a0105a));
  return image;
}

static void test_full_rom_mapping(void) {
  machine *instance = NULL;
  uint8_t *image = create_full_rom_fixture();
  uint32_t value;
  machine_stop stop;
  size_t extent = (size_t)MACHINE_FZ1_ROM_SIZE;

  REQUIRE(image != NULL, "full ROM fixture allocation");
  REQUIRE(machine_create(&instance) == MACHINE_STATUS_OK, "full ROM machine");
  if (instance == NULL || image == NULL) {
    free(image);
    machine_destroy(instance);
    return;
  }
  REQUIRE(machine_load_firmware(instance, image, extent) == MACHINE_STATUS_OK,
          "full ROM is admitted");
  REQUIRE(machine_load_firmware(instance, image, extent - 1U) ==
              MACHINE_STATUS_INVALID &&
              machine_load_firmware(instance, image, extent + 1U) ==
                  MACHINE_STATUS_INVALID,
          "short and oversized full ROMs are refused before span access");
  (void)memset(image, 0, extent);
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x000ffffc), &value) ==
              MACHINE_STATUS_OK && value == UINT32_C(0xe3a0105a),
          "upper reset alias reads owned bytes through its final word");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x00100000), &value) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "the reset alias ends at one MiB");
  REQUIRE(machine_advance(instance, UINT64_C(7), NULL, NULL, &stop) ==
              MACHINE_STATUS_FETCH_UNMAPPED &&
              stop.cpu_address == UINT32_C(0x03100000) && stop.tick == 6U,
          "execution stops immediately outside the permanent ROM window");
  REQUIRE(machine_read_register(instance, 1U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "last permanent ROM word executes after remap");
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "upper reset alias supports byte reads");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x000ffffc), &value) ==
              MACHINE_STATUS_OK && value == 0U,
          "the upper low-ROM alias switches to DRAM");
  REQUIRE(machine_load_firmware(instance, boot_image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK &&
              machine_inspect_word(instance, UINT32_C(0x03080000), &value) ==
                  MACHINE_STATUS_DATA_UNMAPPED,
          "reloading the authored image restores the shorter backing");
  free(image);
  machine_destroy(instance);
}

static int export_remap_fault(const char *path) {
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  int okay;
  if (image == NULL) {
    return 0;
  }
  put_be32(image, (size_t)0, UINT32_C(0xe59ff000));
  put_be32(image, (size_t)8, UINT32_C(0x0307fff8));
  put_be32(image, (size_t)0x7fff8, UINT32_C(0xe3a00000));
  put_be32(image, (size_t)0x7fffc, UINT32_C(0xe5800000));
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  (void)free(image);
  return okay;
}

static int export_loop_fixture(const char *path) {
  uint8_t *image = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  int okay;
  if (image == NULL) {
    return 0;
  }
  (void)memcpy(image, boot_image, BOOT_IMAGE_SIZE);
  put_be32(image, (size_t)0x18, UINT32_C(0xeafffffe));
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  (void)free(image);
  return okay;
}

/* Authored configuration path: read the MADAM revision, choose a
   configuration offset with a register compare and conditional moves, write
   both configuration words, then store to address zero. */
static void build_config_image(uint8_t *image, uint32_t compared) {
  static const uint32_t program[] = {
      UINT32_C(0xe59f1048), /* 0x10 LDR r1, =MADAM base. */
      UINT32_C(0xe5912000), /* 0x14 LDR r2, [r1]. */
      UINT32_C(0xe3c22001), /* 0x18 BIC r2, r2, #1. */
      UINT32_C(0xe59f3040), /* 0x1c LDR r3, =compared value. */
      UINT32_C(0xe1520003), /* 0x20 CMP r2, r3. */
      UINT32_C(0x03a04008), /* 0x24 MOVEQ r4, #8. */
      UINT32_C(0x13a04004), /* 0x28 MOVNE r4, #4. */
      UINT32_C(0xe3a05052), /* 0x2c MOV r5, #0x52. */
      UINT32_C(0xe7815004), /* 0x30 STR r5, [r1, r4]. */
      UINT32_C(0xe59f602c), /* 0x34 LDR r6, =SLTime value. */
      UINT32_C(0xe581600c), /* 0x38 STR r6, [r1, #12]. */
      UINT32_C(0xe3a00000), /* 0x3c MOV r0, #0. */
      UINT32_C(0xe5800000), /* 0x40 STR r0, [r0]. */
      UINT32_C(0xe5917004), /* 0x44 LDR r7, [r1, #4]. */
      UINT32_C(0xee000000), /* 0x48 Stop. */
  };
  size_t index;
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000010));
  for (index = 0U; index < sizeof(program) / sizeof(program[0]); index += 1U) {
    put_be32(image, 0x10U + index * 4U, program[index]);
  }
  put_be32(image, 0x60U, UINT32_C(0x03300000));
  put_be32(image, 0x64U, compared);
  put_be32(image, 0x68U, UINT32_C(0x00178906));
}

static int export_config_fixture(const char *path, uint32_t compared) {
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_config_image(image, compared);
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

static uint32_t reg(const machine *instance, unsigned index) {
  uint32_t value = UINT32_C(0xdeadbeef);
  REQUIRE(machine_read_register(instance, index, &value) == MACHINE_STATUS_OK,
          "register read");
  return value;
}

static uint32_t word_at(const machine *instance, uint32_t address) {
  uint32_t value = UINT32_C(0xdeadbeef);
  REQUIRE(machine_inspect_word(instance, address, &value) == MACHINE_STATUS_OK,
          "word inspection");
  return value;
}

/* Allocates a zeroed authored ROM and a machine for one test function. */
static int open_fixture(machine **instance, uint8_t **image) {
  *instance = NULL;
  *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  REQUIRE(*image != NULL, "fixture allocation");
  REQUIRE(machine_create(instance) == MACHINE_STATUS_OK, "fixture machine");
  if (*image == NULL || *instance == NULL) {
    free(*image);
    machine_destroy(*instance);
    return 0;
  }
  return 1;
}

static void load_fixture(machine *instance, const uint8_t *image) {
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "fixture admission");
}

static void test_config_to_remap(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_config_image(image, UINT32_C(0x01010000));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 32U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 15U &&
              stop.cpu_address == UINT32_C(0x03000048),
          "the configuration path reaches its final stop after the remap");
  REQUIRE(reg(instance, 2U) == UINT32_C(0x01020000),
          "the compared register holds the revision");
  REQUIRE(reg(instance, 4U) == 4U, "conditional moves select offset 4");
  REQUIRE(reg(instance, 7U) == UINT32_C(0x52), "MSYSBits reads back");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_DRAM &&
              word_at(instance, UINT32_C(0x03300004)) == UINT32_C(0x52) &&
              word_at(instance, UINT32_C(0x0330000c)) == UINT32_C(0x00178906),
          "both configuration words are stored before the remap");

  build_config_image(image, UINT32_C(0x01020000));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 32U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.tick == 9U &&
              stop.cpu_address == UINT32_C(0x03000030),
          "the offset 8 control stops at the store");
  REQUIRE(reg(instance, 4U) == 8U &&
              machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM &&
              word_at(instance, UINT32_C(0x03300004)) == UINT32_C(0x29),
          "the offset 8 control changes neither mapping nor MSYSBits");
  free(image);
  machine_destroy(instance);
}

static void build_store_pair(uint8_t *image, uint32_t address, uint32_t first,
                             uint32_t second) {
  put_be32(image, 0U, UINT32_C(0xe59f1018));  /* LDR r1, =address. */
  put_be32(image, 4U, UINT32_C(0xe59f2018));  /* LDR r2, =first. */
  put_be32(image, 8U, UINT32_C(0xe5812000));  /* STR r2, [r1]. */
  put_be32(image, 12U, UINT32_C(0xe59f2014)); /* LDR r2, =second. */
  put_be32(image, 16U, UINT32_C(0xe5812000)); /* STR r2, [r1]. */
  put_be32(image, 32U, address);
  put_be32(image, 36U, first);
  put_be32(image, 40U, second);
}

static void test_madam_configuration(void) {
  static const struct {
    uint32_t address;
    uint32_t accepted;
    uint32_t refused;
  } pairs[] = {
      {0x03300004U, 0x00000052U, 0x00000028U}, /* VRAM field 0. */
      {0x03300004U, 0x00000009U, 0x0000002bU}, /* VRAM field 3. */
      {0x03300004U, 0x00000001U, 0x0000002cU}, /* VRAM field 4. */
      {0x03300004U, 0x0000004aU, 0x00000069U}, /* First set field 3. */
      {0x03300004U, 0x00000039U, 0x00000079U}, /* First set 3, second 3. */
      {0x03300004U, 0x00000052U, 0x000000a9U}, /* Bit 7. */
      {0x03300004U, 0x00000052U, 0x00000229U}, /* Bit 9. */
      {0x03300004U, 0x00000052U, 0x00010029U}, /* Bit 16. */
      {0x03300004U, 0x00000052U, 0x80000029U}, /* Bit 31. */
      {0x0330000cU, 0x00178906U, 0x00800000U},
      {0x0330000cU, 0x007fffffU, 0x01000000U},
      {0x0330000cU, 0x00000000U, 0xffffffffU},
      {0x03300008U, 0x00000000U, 0x00008000U}, /* MCTL above bit 14. */
      {0x03300008U, 0x00002000U, 0x00008000U},
      {0x03300008U, 0x00004000U, 0x0000005aU},
      {0x03300008U, 0x00006000U, 0x00000001U}, /* MCTL below bit 13. */
      {0x03300008U, 0x00002000U, 0x00001000U}, /* MCTL bit 12. */
      {0x03300008U, 0x00004000U, 0x00020000U}, /* MCTL bit 17. */
      {0x03300008U, 0x00010000U, 0x00020000U}, /* MCTL fence enable alone. */
      {0x03300008U, 0x00016000U, 0x00008000U}, /* All three MCTL bits. */
      {0x03300008U, 0x00006000U, 0x80006000U}, /* MCTL bit 31. */
  };
  static const uint32_t refused_accesses[][2] = {
      {0x03300008U, 0xe5d12000U}, /* LDRB at MCTL. */
      {0x03300008U, 0xe5c12000U}, /* STRB at MCTL. */
      {0x03300004U, 0xe5d12000U}, /* LDRB. */
      {0x03300004U, 0xe5c12000U}, /* STRB. */
      {0x0330000cU, 0xe5d12000U},
      {0x0330000cU, 0xe5c12000U},
  };
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  load_fixture(instance, image);
  REQUIRE(word_at(instance, UINT32_C(0x03300000)) == UINT32_C(0x01020000),
          "the revision word identifies the modeled MADAM");
  for (index = 0U; index < sizeof(pairs) / sizeof(pairs[0]); index += 1U) {
    build_store_pair(image, pairs[index].address, pairs[index].accepted,
                     pairs[index].refused);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 8U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_DATA_UNMAPPED &&
                stop.stage == MACHINE_STAGE_DATA_WRITE &&
                stop.cpu_address == 16U,
            "a refused configuration value stops at data-write");
    REQUIRE(word_at(instance, pairs[index].address) == pairs[index].accepted,
            "a refused configuration value preserves the previous word");
    REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
                word_at(instance, UINT32_C(0x03300008)) == UINT32_C(0) &&
                word_at(instance, UINT32_C(0x03300004)) == UINT32_C(0x29) &&
                word_at(instance, UINT32_C(0x0330000c)) ==
                    UINT32_C(0x007fffff),
            "a cold reset restores both configuration words");
  }
  for (index = 0U;
       index < sizeof(refused_accesses) / sizeof(refused_accesses[0]);
       index += 1U) {
    (void)memset(image, 0, BOOT_IMAGE_SIZE);
    put_be32(image, 0U, UINT32_C(0xe59f1018)); /* LDR r1, =address. */
    put_be32(image, 4U, refused_accesses[index][1]);
    put_be32(image, 32U, refused_accesses[index][0]);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_DATA_UNMAPPED &&
                stop.cpu_address == 4U && reg(instance, 2U) == 0U,
            "byte access to the configuration words stops");
  }
  free(image);
  machine_destroy(instance);
}

static void test_byte_store_to_rom_is_read_only(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe3a01403)); /* MOV r1, #0x03000000. */
  put_be32(image, 4U, UINT32_C(0xe5c11000)); /* STRB r1, [r1]. */
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_READ_ONLY &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.cpu_address == 4U,
          "a byte store to ROM stops as read-only");
  free(image);
  machine_destroy(instance);
}

/* Video line counter. A spinning guest lets inspection read it at chosen
   attempted-work counts. Every expected value is derived by hand from
   12,512,500,000 / 60,000 attempted instructions per field and 263 lines. */
#define VCNT_ADDRESS UINT32_C(0x03400034)

static void test_line_counter(void) {
  static const struct {
    uint64_t work;
    uint32_t value;
  } points[] = {
      {0U, 0U},         {7929U, 9U},       {7930U, 10U},
      {11101U, 13U},    {11102U, 14U},     {208541U, 262U},
      {208542U, 0x800U}, {417083U, 0x906U}, {417084U, 0U},
  };
  static const uint32_t refused[][2] = {
      {0xe5812000U, MACHINE_STAGE_DATA_WRITE}, /* STR r2, [r1]. */
      {0xe5d12000U, MACHINE_STAGE_DATA_READ},  /* LDRB r2, [r1]. */
      {0xe5c12000U, MACHINE_STAGE_DATA_WRITE}, /* STRB r2, [r1]. */
      {0xe8810004U, MACHINE_STAGE_DATA_WRITE}, /* STMIA r1, {r2}. */
  };
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  uint64_t done = 0U;
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  put_be32(image, 0U, UINT32_C(0xeafffffe)); /* B . */
  load_fixture(instance, image);
  for (index = 0U; index < COUNT_OF(points); index += 1U) {
    REQUIRE(machine_advance(instance, points[index].work - done, NULL, NULL,
                            &stop) == MACHINE_STATUS_BUDGET,
            "the line counter guest spins");
    done = points[index].work;
    if (word_at(instance, VCNT_ADDRESS) != points[index].value) {
      (void)fprintf(stderr, "line counter at %u\n",
                    (unsigned)points[index].work);
      REQUIRE(0, "the line counter follows attempted guest work");
    }
  }

  /* The load executes as tick 7929; one tick later would give line 10. */
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0x00U, UINT32_C(0xe59f1018)); /* LDR r1, =VCNT. */
  put_be32(image, 0x04U, UINT32_C(0xe59f0018)); /* LDR r0, =3963. */
  put_be32(image, 0x08U, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
  put_be32(image, 0x0cU, UINT32_C(0xe2500001)); /* SUBS r0, r0, #1. */
  put_be32(image, 0x10U, UINT32_C(0x1afffffd)); /* BNE 0x0c. */
  put_be32(image, 0x14U, UINT32_C(0xe5912000)); /* LDR r2, [r1]. */
  put_be32(image, 0x20U, VCNT_ADDRESS);
  put_be32(image, 0x24U, UINT32_C(3963));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 7930U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x18) && reg(instance, 2U) == 9U,
          "a guest load sees the line of its own tick");

  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    (void)memset(image, 0, BOOT_IMAGE_SIZE);
    put_be32(image, 0U, UINT32_C(0xe59f1018)); /* LDR r1, =VCNT. */
    put_be32(image, 4U, refused[index][0]);
    put_be32(image, 32U, VCNT_ADDRESS);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_DATA_UNMAPPED &&
                (uint32_t)stop.stage == refused[index][1] &&
                stop.cpu_address == 4U && reg(instance, 2U) == 0U &&
                word_at(instance, VCNT_ADDRESS) == 0U,
            "the line counter refuses stores and byte access");
  }
  free(image);
  machine_destroy(instance);
}

/* MADAM control is per instance. */
static void test_madam_control(void) {
  machine *instance;
  machine *other = NULL;
  uint8_t *image;
  machine_stop stop;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK, "second MCTL machine");
  build_store_pair(image, UINT32_C(0x03300008), UINT32_C(0x6000),
                   UINT32_C(0x2000));
  load_fixture(instance, image);
  if (other != NULL) {
    load_fixture(other, image);
    REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                word_at(instance, UINT32_C(0x03300008)) == UINT32_C(0x6000),
            "MCTL stores a word for readback");
    REQUIRE(word_at(other, UINT32_C(0x03300008)) == 0U,
            "MCTL is not shared between instances");
    REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
                word_at(instance, UINT32_C(0x03300008)) == 0U,
            "a reset clears MCTL");
  }
  machine_destroy(other);
  free(image);
  machine_destroy(instance);
}

/* Authored hand-off guest. It runs from the permanent ROM window, so a remap
   does not move it: remap, write a header at 0x00010000, wait for line 10,
   set MCTL bits 13 and 14, drive ADBIO pins 0 and 1 and enter the header. */
typedef enum kernel_variant {
  KERNEL_ENTRY = 0,
  KERNEL_OTHER,
  KERNEL_BYPASS,
  KERNEL_VRAM,
  KERNEL_ROM,
  KERNEL_TWICE,
  KERNEL_CALLS,
  KERNEL_SKIP,
  KERNEL_SKIP_FIRST,
  KERNEL_SKIP_SECOND,
  KERNEL_STALE,
  KERNEL_RETURN,
  KERNEL_MODES,
  KERNEL_C_SKIP,
  KERNEL_C_LOOP,
  KERNEL_CREATE,
  KERNEL_CREATE_SKIP,
  KERNEL_CREATE_LOOP,
  KERNEL_C_AWAY,
  KERNEL_C_BOUNDS,
  KERNEL_OPERATOR,
  KERNEL_OPERATOR_SVC,
  KERNEL_OPERATOR_SKIP,
  KERNEL_OPERATOR_EARLY,
  KERNEL_OPERATOR_TWICE,
  KERNEL_SWI,
  KERNEL_RAM_DEVICE,
  KERNEL_RAM_DEVICE_NONE,
  KERNEL_RAM_DEVICE_MSR,
  KERNEL_RAM_DEVICE_SWI
} kernel_variant;

typedef struct kernel_patch {
  uint32_t address;
  uint32_t word;
} kernel_patch;

/* Replace the final jump with a ROM routine at offset 0x200 that stores each
   word and then enters the header. It adds one tick and three per word. The
   literal pool follows the routine at PATCH_POOL. */
#define PATCH_CODE 0x200U
#define PATCH_POOL 0x600U

static void patch_kernel(uint8_t *image, const kernel_patch *patches,
                         size_t count) {
  uint32_t offset = PATCH_CODE;
  size_t index;
  /* Twelve bytes per word and the final jump must end below the pool. */
  int fits = count <= (PATCH_POOL - PATCH_CODE - 4U) / 12U;
  REQUIRE(fits, "the patch routine ends below its literal pool");
  if (!fits) {
    return;
  }
  put_be32(image, 0x90U, UINT32_C(0xea00005a)); /* B 0x03000200. */
  for (index = 0U; index < count; index += 1U) {
    uint32_t pool = PATCH_POOL + (uint32_t)index * 8U;
    put_be32(image, pool, patches[index].word);
    put_be32(image, pool + 4U, patches[index].address);
    /* LDR r1, =word; LDR r11, =address; STR r1, [r11]. */
    put_be32(image, offset, UINT32_C(0xe59f1000) | (pool - offset - 8U));
    put_be32(image, offset + 4U,
             UINT32_C(0xe59fb000) | (pool + 4U - offset - 12U));
    put_be32(image, offset + 8U, UINT32_C(0xe58b1000));
    offset += 12U;
  }
  put_be32(image, offset, UINT32_C(0xe3a0f801)); /* MOV pc, #0x00010000. */
}

static void build_kernel_image(uint8_t *image, kernel_variant variant) {
  static const uint32_t program[] = {
      0xe3a00000U, /* 0x10 MOV r0, #0. */
      0xe5800000U, /* 0x14 STR r0, [r0]: remap. */
      0xe3a0a801U, /* 0x18 MOV r10, #0x00010000. */
      0xe59f109cU, /* 0x1c LDR r1, =no-effect word. */
      0xe58a1000U, /* 0x20 STR r1, [r10]. */
      0xe58a1004U, /* 0x24 STR r1, [r10, #4]. */
      0xe58a1008U, /* 0x28 STR r1, [r10, #8]. */
      0xe59f1090U, /* 0x2c LDR r1, =header exit. */
      0xe58a100cU, /* 0x30 STR r1, [r10, #12]. */
      0xe3a024eeU, /* 0x34 MOV r2, #0xee000000. */
      0xe58a2100U, /* 0x38 STR r2, [r10, #0x100]. */
      0xe58a2120U, /* 0x3c STR r2, [r10, #0x120]. */
      0xe3a08634U, /* 0x40 MOV r8, #0x03400000. */
      0xe5983034U, /* 0x44 poll: LDR r3, [r8, #0x34]. */
      0xe1a04a83U, /* 0x48 MOV r4, r3, LSL #21. */
      0xe1a04aa4U, /* 0x4c MOV r4, r4, LSR #21. */
      0xe354000aU, /* 0x50 CMP r4, #10. */
      0x3afffffaU, /* 0x54 BCC poll. */
      0xe3a09633U, /* 0x58 MOV r9, #0x03300000. */
      0xe5995008U, /* 0x5c LDR r5, [r9, #8]. */
      0xe3855a02U, /* 0x60 ORR r5, r5, #0x2000. */
      0xe5895008U, /* 0x64 STR r5, [r9, #8]. */
      0xe5995008U, /* 0x68 LDR r5, [r9, #8]. */
      0xe3855901U, /* 0x6c ORR r5, r5, #0x4000. */
      0xe5895008U, /* 0x70 STR r5, [r9, #8]. */
      0xe3a06010U, /* 0x74 MOV r6, #0x10. */
      0xe5886084U, /* 0x78 STR r6, [r8, #0x84]. */
      0xe3a06011U, /* 0x7c MOV r6, #0x11. */
      0xe5886084U, /* 0x80 STR r6, [r8, #0x84]. */
      0xe5987084U, /* 0x84 LDR r7, [r8, #0x84]. */
      0xe3877022U, /* 0x88 ORR r7, r7, #0x22. */
      0xe5887084U, /* 0x8c STR r7, [r8, #0x84]. */
      0xe3a0f801U, /* 0x90 MOV pc, #0x00010000. */
  };
  uint32_t header_exit = UINT32_C(0xea00003b); /* B 0x00010100. */
  size_t index;
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000010));
  for (index = 0U; index < COUNT_OF(program); index += 1U) {
    put_be32(image, 0x10U + index * 4U, program[index]);
  }
  if (variant == KERNEL_OTHER) {
    header_exit = UINT32_C(0xea000043); /* B 0x00010120. */
  }
  if (variant == KERNEL_BYPASS) {
    put_be32(image, 0x90U, UINT32_C(0xe59ff030)); /* LDR pc, =0x0001000c. */
  }
  if (variant == KERNEL_VRAM) {
    header_exit = UINT32_C(0xe3a0f602); /* MOV pc, #0x00200000. */
    /* STR r2, [r0, r10, LSL #5]: the stop word goes to 0x00200000. */
    put_be32(image, 0x3cU, UINT32_C(0xe780228a));
  }
  if (variant == KERNEL_ROM) {
    /* No remap and no stores: the same header shape sits in ROM. */
    for (index = 0x14U; index <= 0x3cU; index += 4U) {
      put_be32(image, index, UINT32_C(0xe1a00000));
    }
    for (index = 0U; index < 3U; index += 1U) {
      put_be32(image, 0x10000U + index * 4U, UINT32_C(0xe1a00000));
    }
    put_be32(image, 0x1000cU, header_exit);
    put_be32(image, 0x10100U, UINT32_C(0xee000000));
  }
  if (variant == KERNEL_TWICE) {
    /* The target branches back to the header for ever. */
    put_be32(image, 0x34U, UINT32_C(0xe59f2090)); /* LDR r2, =B header. */
  }
  if (variant == KERNEL_CALLS) {
    /* Each of the first three header words calls a routine that returns. */
    static const kernel_patch patches[] = {
        {0x00010000U, 0xeb00007eU}, /* BL 0x00010200. */
        {0x00010004U, 0xeb00007dU}, /* BL 0x00010200. */
        {0x00010008U, 0xeb00007cU}, /* BL 0x00010200. */
        {0x00010200U, 0xe1a0f00eU}, /* MOV pc, lr. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_SKIP) {
    /* The image start leaves the header and returns to its last word. */
    static const kernel_patch patches[] = {
        {0x00010000U, 0xea000046U}, /* B 0x00010120. */
        {0x00010120U, 0xeaffffb9U}, /* B 0x0001000c. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_SKIP_FIRST) {
    static const kernel_patch patches[] = {
        {0x00010000U, 0xea000000U}, /* B 0x00010008. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_SKIP_SECOND) {
    static const kernel_patch patches[] = {
        {0x00010004U, 0xea000000U}, /* B 0x0001000c. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_STALE) {
    /* A first pass reaches 0x00010008; the second goes straight from the
       image start to the last header word. */
    static const kernel_patch patches[] = {
        {0x00010008U, 0xea00007cU}, /* B 0x00010200. */
        {0x00010200U, 0xe59f1004U}, /* LDR r1, [pc, #4]. */
        {0x00010204U, 0xe58a1000U}, /* STR r1, [r10]. */
        {0x00010208U, 0xe1a0f00aU}, /* MOV pc, r10. */
        {0x0001020cU, 0xea000001U}, /* B 0x0001000c, as stored at 0x10000. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_RETURN) {
    /* The last header word leaves DRAM, and VRAM jumps back into it. */
    static const kernel_patch patches[] = {
        {0x0001000cU, 0xe3a0f602U}, /* MOV pc, #0x00200000. */
        {0x00200000U, 0xe28afc01U}, /* ADD pc, r10, #0x100. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_MODES) {
    /* The kernel entry switches mode and back, then writes an unaligned PC. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe10f0000U}, /* MRS r0, CPSR. */
        {0x00010104U, 0xe3a0d001U}, /* MOV sp, #1. */
        {0x00010108U, 0xe321f0d2U}, /* MSR CPSR_c, #0xd2. */
        {0x0001010cU, 0xe3a0d002U}, /* MOV sp, #2. */
        {0x00010110U, 0xe10f1000U}, /* MRS r1, CPSR. */
        {0x00010114U, 0xe1a0200dU}, /* MOV r2, sp. */
        {0x00010118U, 0xe321f0d3U}, /* MSR CPSR_c, #0xd3. */
        {0x0001011cU, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010124U, 0x00011929U},
        {0x00011928U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_C_SKIP) {
    /* The C entry address is reached, but no kernel entry comes first. */
    static const kernel_patch patches[] = {
        {0x00010004U, 0xea000000U}, /* B 0x0001000c. */
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_C_LOOP) {
    /* After a kernel entry the C entry address is fetched for ever. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xeafffffeU}, /* B . */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_CREATE) {
    /* From the C entry: multiply, store to MADAM, then reach the address of
       operator task creation. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xe3a00003U}, /* MOV r0, #3. */
        {0x0001192cU, 0xe3a01007U}, /* MOV r1, #7. */
        {0x00011930U, 0xe0030190U}, /* MUL r3, r0, r1. */
        {0x00011934U, 0xe0243190U}, /* MLA r4, r0, r1, r3. */
        {0x00011938U, 0xe3a02633U}, /* MOV r2, #0x03300000. */
        {0x0001193cU, 0xe3a05000U}, /* MOV r5, #0. */
        {0x00011940U, 0xe5825020U}, /* STR r5, [r2, #0x20]. */
        {0x00011944U, 0xe5926020U}, /* LDR r6, [r2, #0x20]. */
        {0x00011948U, 0xeaffffc2U}, /* B 0x00011858. */
        {0x00011858U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_CREATE_SKIP) {
    /* The creation address is reached, but no C entry comes first. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011858U},
        {0x00011858U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_CREATE_LOOP) {
    /* After the C entry the creation address is fetched for ever. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xeaffffcaU}, /* B 0x00011858. */
        {0x00011858U, 0xeafffffeU}, /* B . */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_C_AWAY) {
    /* After the C entry one instruction leaves DRAM, VRAM returns somewhere
       else, and the same instruction later branches within DRAM. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xe3a00602U}, /* MOV r0, #0x00200000. */
        {0x0001192cU, 0xe1a0f000U}, /* MOV pc, r0. */
        {0x00200000U, 0xe28afc19U}, /* ADD pc, r10, #0x1900. */
        {0x00011900U, 0xe28a0c18U}, /* ADD r0, r10, #0x1800. */
        {0x00011904U, 0xea000008U}, /* B 0x0001192c. */
        {0x00011800U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_C_BOUNDS) {
    /* After the C entry, jumps just below and just past the branch range and
       back, then to the last word of the range and on. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xeafff9b3U}, /* B 0x0000fffc. */
        {0x0000fffcU, 0xea00063fU}, /* B 0x00011900. */
        {0x00011900U, 0xea0039beU}, /* B 0x00020000. */
        {0x00020000U, 0xeaffc5feU}, /* B 0x00011800. */
        {0x00011800U, 0xea0039fdU}, /* B 0x0001fffc. */
        {0x0001fffcU, 0xeaffc07fU}, /* B 0x00010200. */
        {0x00010200U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_OPERATOR) {
    /* From the C entry, a pass through the creation address, a supervisor
       visit of the operator entry, then a fence write, the user bank load and
       the return into user mode. Only the loaded user r14 leads from the
       second visit to the operator code. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xeaffffcaU}, /* B 0x00011858. */
        {0x00011858U, 0xe3a02633U}, /* MOV r2, #0x03300000. */
        {0x0001185cU, 0xea000032U}, /* B 0x0001192c. */
        {0x0001192cU, 0xe5822218U}, /* STR r2, [r2, #0x218]. */
        {0x00011930U, 0xeb0039b2U}, /* BL 0x00020000. */
        {0x00011934U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x00011938U, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x0001193cU, 0xe3a02a12U}, /* MOV r2, #0x12000. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe8d27fffU}, /* LDMIA r2, {r0-r14}^. */
        {0x00011948U, 0xe1a00000U}, /* MOV r0, r0. */
        {0x0001194cU, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00012038U, 0x00020100U}, /* The user r14 slot. */
        {0x00020000U, 0xe1a0f00eU}, /* MOV pc, lr. */
        {0x00020100U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_OPERATOR_SVC) {
    /* Both operator addresses are reached without leaving supervisor mode. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xea0039b4U}, /* B 0x00020000. */
        {0x00020000U, 0xea00003eU}, /* B 0x00020100. */
        {0x00020100U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_OPERATOR_SKIP) {
    /* User mode is entered at the operator code, past the operator entry. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001192cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011930U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011934U, 0xe28eec01U}, /* ADD lr, lr, #0x100. */
        {0x00011938U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020100U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_OPERATOR_EARLY) {
    /* User mode is entered at the operator entry, but no C entry comes first. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x00010104U, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00010108U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x0001010cU, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_OPERATOR_TWICE) {
    /* Both operator addresses are fetched twice in user mode. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00011928U, 0xe3a00000U}, /* MOV r0, #0. */
        {0x0001192cU, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x00011930U, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011934U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011938U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xea00003eU}, /* B 0x00020100. */
        {0x00020100U, 0xe2800001U}, /* ADD r0, r0, #1. */
        {0x00020104U, 0xe3500002U}, /* CMP r0, #2. */
        {0x00020108U, 0x3affffbcU}, /* BCC 0x00020000. */
        {0x0002010cU, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_SWI) {
    /* The whole chain, with a visit that each tracer condition must ignore.
       The vector word jumps to r7, which user and supervisor mode share, as
       they do r5, the continuation of the visits to 0x00020100 and
       0x00020a30. In order:
       1. supervisor visit of 0x08 from kernel code;
       2. user mode at the operator entry;
       3. SWI before the operator code; its handler visits 0x00020100;
       4. user fetch of the operator code, then user visit of 0x08;
       5. user fetch of 0x00020a30 before the next SWI;
       6. SWI at 0x00020a2c; its handler visits 0x00020a30, then returns there
          with a block load;
       7. steps 6 and the return once more, so both traced fetches recur;
       8. the stop word, in user mode. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00000008U, 0xe1a0f007U}, /* MOV pc, r7. */
        {0x00000100U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x108. */
        {0x00000104U, 0xea007ffdU}, /* B 0x00020100. */
        {0x00000108U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00000200U, 0xe92d4f00U}, /* STMDB sp!, {r8-fp, lr}. */
        {0x00000204U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20c. */
        {0x00000208U, 0xea008208U}, /* B 0x00020a30. */
        {0x0000020cU, 0xe28e5010U}, /* ADD r5, lr, #0x10: the stop. */
        {0x00000210U, 0xe8fd8f00U}, /* LDMIA sp!, {r8-fp, pc}^. */
        {0x00011928U, 0xe3a0da13U}, /* MOV sp, #0x13000. */
        {0x0001192cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x11934. */
        {0x00011930U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00011934U, 0xe3a07c01U}, /* MOV r7, #0x100. */
        {0x00011938U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001193cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xef000000U}, /* SWI, handled at 0x100. */
        {0x00020004U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2000c. */
        {0x00020008U, 0xea00003cU}, /* B 0x00020100. */
        {0x0002000cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x20014. */
        {0x00020010U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00020014U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2001c. */
        {0x00020018U, 0xea000284U}, /* B 0x00020a30. */
        {0x0002001cU, 0xe3a07c02U}, /* MOV r7, #0x200. */
        {0x00020020U, 0xea000280U}, /* B 0x00020a28. */
        {0x00020100U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a28U, 0xe3a06000U}, /* MOV r6, #0. */
        {0x00020a2cU, 0xef000000U}, /* SWI, handled at 0x200. */
        {0x00020a30U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a40U, 0xe2866001U}, /* ADD r6, r6, #1. */
        {0x00020a44U, 0xe3560002U}, /* CMP r6, #2. */
        {0x00020a48U, 0x3afffff7U}, /* BCC 0x00020a2c. */
        {0x00020a4cU, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_RAM_DEVICE) {
    /* The KERNEL_SWI chain up to the user fetch of 0x00020a30 that prints
       swi-return. Then, in user mode: put a nonzero value in r3, load the word
       at 0x0340c000 into it and stop early unless it is zero. Then two software
       interrupts from 0x000210ec, handled by a bare return, so that each one
       returns to 0x000210f0. r6 counts the returns. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00000008U, 0xe1a0f007U}, /* MOV pc, r7. */
        {0x00000100U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x108. */
        {0x00000104U, 0xea007ffdU}, /* B 0x00020100. */
        {0x00000108U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00000200U, 0xe92d4f00U}, /* STMDB sp!, {r8-fp, lr}. */
        {0x00000204U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20c. */
        {0x00000208U, 0xea008208U}, /* B 0x00020a30. */
        {0x0000020cU, 0xe28e5010U}, /* ADD r5, lr, #0x10: the stop. */
        {0x00000210U, 0xe8fd8f00U}, /* LDMIA sp!, {r8-fp, pc}^. */
        {0x00011928U, 0xe3a0da13U}, /* MOV sp, #0x13000. */
        {0x0001192cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x11934. */
        {0x00011930U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00011934U, 0xe3a07c01U}, /* MOV r7, #0x100. */
        {0x00011938U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001193cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xef000000U}, /* SWI, handled at 0x100. */
        {0x00020004U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2000c. */
        {0x00020008U, 0xea00003cU}, /* B 0x00020100. */
        {0x0002000cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x20014. */
        {0x00020010U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00020014U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2001c. */
        {0x00020018U, 0xea000284U}, /* B 0x00020a30. */
        {0x0002001cU, 0xe3a07c02U}, /* MOV r7, #0x200. */
        {0x00020020U, 0xea000280U}, /* B 0x00020a28. */
        {0x00020100U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a28U, 0xe3a06000U}, /* MOV r6, #0. */
        {0x00020a2cU, 0xef000000U}, /* SWI, handled at 0x200. */
        {0x00020a30U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a40U, 0xe2882a0cU}, /* ADD r2, r8, #0xc000. */
        {0x00020a44U, 0xe3a03055U}, /* MOV r3, #0x55. */
        {0x00020a48U, 0xe5923000U}, /* LDR r3, [r2]: 0x0340c000. */
        {0x00020a4cU, 0xe3530000U}, /* CMP r3, #0. */
        {0x00020a50U, 0x1a0001a9U}, /* BNE 0x000210fc. */
        {0x00020a54U, 0xe3a07c03U}, /* MOV r7, #0x300. */
        {0x00020a58U, 0xea0001a3U}, /* B 0x000210ec. */
        {0x00000300U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x000210ecU, 0xef000000U}, /* SWI, handled at 0x300. */
        {0x000210f0U, 0xe2866001U}, /* ADD r6, r6, #1. */
        {0x000210f4U, 0xe3560002U}, /* CMP r6, #2. */
        {0x000210f8U, 0x3afffffbU}, /* BCC 0x000210ec. */
        {0x000210fcU, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_RAM_DEVICE_NONE) {
    /* Three visits of 0x000210f0 that each miss one condition of the return
       line. The word there jumps to r5.
       a. before swi-return: user mode returns to it from a software interrupt;
       b. after swi-return: the handler at 0x400 branches to it in supervisor
          mode, then returns elsewhere;
       c. after swi-return: a user-mode branch. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00000008U, 0xe1a0f007U}, /* MOV pc, r7. */
        {0x00000100U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x108. */
        {0x00000104U, 0xea007ffdU}, /* B 0x00020100. */
        {0x00000108U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00000200U, 0xe92d4f00U}, /* STMDB sp!, {r8-fp, lr}. */
        {0x00000204U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20c. */
        {0x00000208U, 0xea008208U}, /* B 0x00020a30. */
        {0x0000020cU, 0xe28e5010U}, /* ADD r5, lr, #0x10: the stop. */
        {0x00000210U, 0xe8fd8f00U}, /* LDMIA sp!, {r8-fp, pc}^. */
        {0x00011928U, 0xe3a0da13U}, /* MOV sp, #0x13000. */
        {0x0001192cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x11934. */
        {0x00011930U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00011934U, 0xe3a07c01U}, /* MOV r7, #0x100. */
        {0x00011938U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001193cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xef000000U}, /* SWI, handled at 0x100. */
        {0x00020004U, 0xea0001fdU}, /* B 0x00020800. */
        {0x00020800U, 0xe3a07c03U}, /* MOV r7, #0x300. */
        {0x00020804U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2080c. */
        {0x00020808U, 0xea000237U}, /* B 0x000210ec: visit a. */
        {0x0002080cU, 0xe3a05802U}, /* MOV r5, #0x20000. */
        {0x00020810U, 0xe285500cU}, /* ADD r5, r5, #0xc. */
        {0x00020814U, 0xeafffe39U}, /* B 0x00020100. */
        {0x0002000cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x20014. */
        {0x00020010U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00020014U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2001c. */
        {0x00020018U, 0xea000284U}, /* B 0x00020a30. */
        {0x0002001cU, 0xe3a07c02U}, /* MOV r7, #0x200. */
        {0x00020020U, 0xea000280U}, /* B 0x00020a28. */
        {0x00020100U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a28U, 0xe3a06000U}, /* MOV r6, #0. */
        {0x00020a2cU, 0xef000000U}, /* SWI, handled at 0x200. */
        {0x00020a30U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00000300U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x000210ecU, 0xef000000U}, /* SWI, handled at 0x300. */
        {0x000210f0U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a40U, 0xe3a07b01U}, /* MOV r7, #0x400. */
        {0x00020a44U, 0xef000000U}, /* SWI, handled at 0x400. */
        {0x00020a48U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20a50. */
        {0x00020a4cU, 0xea0001a7U}, /* B 0x000210f0: visit c. */
        {0x00020a50U, 0xee000000U}, /* Stop. */
        {0x00000400U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x408. */
        {0x00000404U, 0xea008339U}, /* B 0x000210f0: visit b. */
        {0x00000408U, 0xe1b0f00eU}, /* MOVS pc, lr. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_RAM_DEVICE_MSR) {
    /* The KERNEL_RAM_DEVICE chain up to swi-return. Then, in user mode, a
       software interrupt at 0x00020a44 whose handler at 0x500 branches to
       0x000210ec in supervisor mode. That word is an MSR to user mode and
       falls through to 0x000210f0, so the checkpoint is fetched in user mode
       straight after supervisor mode, but the last user fetch was a software
       interrupt somewhere else. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00000008U, 0xe1a0f007U}, /* MOV pc, r7. */
        {0x00000100U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x108. */
        {0x00000104U, 0xea007ffdU}, /* B 0x00020100. */
        {0x00000108U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00000200U, 0xe92d4f00U}, /* STMDB sp!, {r8-fp, lr}. */
        {0x00000204U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20c. */
        {0x00000208U, 0xea008208U}, /* B 0x00020a30. */
        {0x0000020cU, 0xe28e5010U}, /* ADD r5, lr, #0x10: the stop. */
        {0x00000210U, 0xe8fd8f00U}, /* LDMIA sp!, {r8-fp, pc}^. */
        {0x00011928U, 0xe3a0da13U}, /* MOV sp, #0x13000. */
        {0x0001192cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x11934. */
        {0x00011930U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00011934U, 0xe3a07c01U}, /* MOV r7, #0x100. */
        {0x00011938U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001193cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xef000000U}, /* SWI, handled at 0x100. */
        {0x00020004U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2000c. */
        {0x00020008U, 0xea00003cU}, /* B 0x00020100. */
        {0x0002000cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x20014. */
        {0x00020010U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00020014U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2001c. */
        {0x00020018U, 0xea000284U}, /* B 0x00020a30. */
        {0x0002001cU, 0xe3a07c02U}, /* MOV r7, #0x200. */
        {0x00020020U, 0xea000280U}, /* B 0x00020a28. */
        {0x00020100U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a28U, 0xe3a06000U}, /* MOV r6, #0. */
        {0x00020a2cU, 0xef000000U}, /* SWI, handled at 0x200. */
        {0x00020a30U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a40U, 0xe3a07c05U}, /* MOV r7, #0x500. */
        {0x00020a44U, 0xef000000U}, /* SWI, handled at 0x500. */
        {0x00000500U, 0xea0082f9U}, /* B 0x000210ec. */
        {0x000210ecU, 0xe321f010U}, /* MSR CPSR_c, #0x10: user mode. */
        {0x000210f0U, 0xe2866001U}, /* ADD r6, r6, #1. */
        {0x000210f4U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  if (variant == KERNEL_RAM_DEVICE_SWI) {
    /* The same chain, but the handler at 0x500 sets the link register to the
       checkpoint and returns there with a status-restoring move, so the
       software interrupt before it is at 0x00020a44, not the word before the
       checkpoint. */
    static const kernel_patch patches[] = {
        {0x00010100U, 0xe59ff000U}, /* LDR pc, [pc]. */
        {0x00010108U, 0x00011928U},
        {0x00000008U, 0xe1a0f007U}, /* MOV pc, r7. */
        {0x00000100U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x108. */
        {0x00000104U, 0xea007ffdU}, /* B 0x00020100. */
        {0x00000108U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00000200U, 0xe92d4f00U}, /* STMDB sp!, {r8-fp, lr}. */
        {0x00000204U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x20c. */
        {0x00000208U, 0xea008208U}, /* B 0x00020a30. */
        {0x0000020cU, 0xe28e5010U}, /* ADD r5, lr, #0x10: the stop. */
        {0x00000210U, 0xe8fd8f00U}, /* LDMIA sp!, {r8-fp, pc}^. */
        {0x00011928U, 0xe3a0da13U}, /* MOV sp, #0x13000. */
        {0x0001192cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x11934. */
        {0x00011930U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00011934U, 0xe3a07c01U}, /* MOV r7, #0x100. */
        {0x00011938U, 0xe3a01010U}, /* MOV r1, #0x10. */
        {0x0001193cU, 0xe169f001U}, /* MSR SPSR, r1. */
        {0x00011940U, 0xe3a0e802U}, /* MOV lr, #0x20000. */
        {0x00011944U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x00020000U, 0xef000000U}, /* SWI, handled at 0x100. */
        {0x00020004U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2000c. */
        {0x00020008U, 0xea00003cU}, /* B 0x00020100. */
        {0x0002000cU, 0xe28f7000U}, /* ADD r7, pc, #0: 0x20014. */
        {0x00020010U, 0xe3a0f008U}, /* MOV pc, #8. */
        {0x00020014U, 0xe28f5000U}, /* ADD r5, pc, #0: 0x2001c. */
        {0x00020018U, 0xea000284U}, /* B 0x00020a30. */
        {0x0002001cU, 0xe3a07c02U}, /* MOV r7, #0x200. */
        {0x00020020U, 0xea000280U}, /* B 0x00020a28. */
        {0x00020100U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a28U, 0xe3a06000U}, /* MOV r6, #0. */
        {0x00020a2cU, 0xef000000U}, /* SWI, handled at 0x200. */
        {0x00020a30U, 0xe1a0f005U}, /* MOV pc, r5. */
        {0x00020a40U, 0xe3a07c05U}, /* MOV r7, #0x500. */
        {0x00020a44U, 0xef000000U}, /* SWI, handled at 0x500. */
        {0x00000500U, 0xe3a0ea21U}, /* MOV lr, #0x21000. */
        {0x00000504U, 0xe28ee0f0U}, /* ADD lr, lr, #0xf0. */
        {0x00000508U, 0xe1b0f00eU}, /* MOVS pc, lr. */
        {0x000210f0U, 0xe2866001U}, /* ADD r6, r6, #1. */
        {0x000210f4U, 0xee000000U}, /* Stop. */
    };
    patch_kernel(image, patches, COUNT_OF(patches));
  }
  put_be32(image, 0xc0U, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
  put_be32(image, 0xc4U, header_exit);
  put_be32(image, 0xc8U, UINT32_C(0x0001000c));
  put_be32(image, 0xccU, UINT32_C(0xeaffffbe)); /* B 0x00010000. */
}

static int export_kernel_fixture(const char *path, kernel_variant variant) {
  uint8_t *image = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_kernel_image(image, variant);
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

static void test_mode_switch_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_MODES);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 7997U &&
              stop.cpu_address == UINT32_C(0x00011928),
          "the mode guest reaches its unaligned PC target");
  REQUIRE(reg(instance, 0U) == UINT32_C(0x600000d3) &&
              reg(instance, 1U) == UINT32_C(0x600000d2),
          "status reads show the mode before and after the switch");
  REQUIRE(reg(instance, 2U) == 2U && reg(instance, 13U) == 1U,
          "each mode keeps its own stack pointer");
  free(image);
  machine_destroy(instance);
}

static void test_kernel_create_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  uint32_t value = 1U;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_CREATE);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 8005U &&
              stop.cpu_address == UINT32_C(0x00011858),
          "the create guest reaches operator task creation");
  REQUIRE(reg(instance, 3U) == 21U && reg(instance, 4U) == 42U,
          "the create guest multiplies and accumulates");
  REQUIRE(reg(instance, 6U) == 0U &&
              machine_inspect_word(instance, UINT32_C(0x03300020), &value) ==
                  MACHINE_STATUS_OK &&
              value == 0U,
          "the abort bits word stores zero and reads back");
  free(image);
  machine_destroy(instance);
}

static void test_operator_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  uint32_t value = 0U;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_OPERATOR);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 8025U &&
              stop.cpu_address == UINT32_C(0x00020100),
          "the operator guest reaches the operator code");
  REQUIRE(reg(instance, 14U) == UINT32_C(0x00020100) && reg(instance, 2U) == 0U,
          "the operator guest runs on the loaded user registers");
  REQUIRE(machine_inspect_word(instance, UINT32_C(0x03300218), &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0x03300000),
          "the fence word reads back the stored word");
  free(image);
  machine_destroy(instance);
}

/* The guest's own view of its mode changes, independent of the tracer: every
   DRAM fetch in user mode that follows a supervisor fetch, and every DRAM
   fetch of 0x000210f0 in user or supervisor mode. */
#define RETURN_LOG 8U

typedef struct return_log {
  uint32_t last_mode;
  size_t count;
  uint64_t tick[RETURN_LOG];
  uint32_t address[RETURN_LOG];
  size_t ram_count;
  uint64_t ram_tick[RETURN_LOG];
  size_t svc_count;
  uint64_t svc_tick[RETURN_LOG];
  uint32_t svc_previous_mode[RETURN_LOG];
  size_t before_svc_count;
  /* Exception events, in order. The kernel guests emit no return event. */
  size_t exception_count;
  machine_exception_kind exception_kind[RETURN_LOG];
  uint32_t exception_from[RETURN_LOG];
  uint32_t exception_to[RETURN_LOG];
  uint32_t exception_vector[RETURN_LOG];
  uint32_t exception_saved[RETURN_LOG];
  uint32_t exception_instruction[RETURN_LOG];
} return_log;

static void observe_returns(void *context, const machine_event *event) {
  return_log *log = (return_log *)context;
  if (event->kind == MACHINE_EVENT_EXCEPTION) {
    if (log->exception_count < RETURN_LOG) {
      size_t index = log->exception_count;
      log->exception_kind[index] = event->exception;
      log->exception_from[index] = event->from_mode;
      log->exception_to[index] = event->to_mode;
      log->exception_vector[index] = event->vector;
      log->exception_saved[index] = event->saved_address;
      log->exception_instruction[index] = event->instruction_address;
      log->exception_count += 1U;
    }
    return;
  }
  if (event->kind != MACHINE_EVENT_FETCH) {
    return;
  }
  if (event->fetch_from_dram && event->mode == 0x10U) {
    if (log->last_mode == 0x13U && log->count < RETURN_LOG) {
      log->tick[log->count] = event->tick;
      log->address[log->count] = event->address;
      log->count += 1U;
    }
    if (event->address == UINT32_C(0x000210f0) &&
        log->ram_count < RETURN_LOG) {
      log->ram_tick[log->ram_count] = event->tick;
      log->ram_count += 1U;
    }
  }
  if (event->fetch_from_dram && event->mode == 0x13U &&
      event->address == UINT32_C(0x000210f0) && log->svc_count < RETURN_LOG) {
    log->svc_tick[log->svc_count] = event->tick;
    log->svc_previous_mode[log->svc_count] = log->last_mode;
    log->svc_count += 1U;
  }
  if (event->fetch_from_dram && event->mode == 0x13U &&
      event->address == UINT32_C(0x000210ec)) {
    log->before_svc_count += 1U;
  }
  log->last_mode = event->mode;
}

static void test_software_interrupt_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  return_log log = {0};
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_SWI);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, observe_returns, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 8119U &&
              stop.cpu_address == UINT32_C(0x00020a4c),
          "the interrupt guest returns past its software interrupt");
  REQUIRE(reg(instance, 6U) == 2U, "the interrupt guest interrupts twice more");
  REQUIRE(reg(instance, 5U) == UINT32_C(0x00020a40) &&
              reg(instance, 7U) == UINT32_C(0x00000200),
          "the interrupt guest takes the second handler and its last visit");
  REQUIRE(reg(instance, 13U) == 0U && reg(instance, 14U) == 0U,
          "the interrupt guest stops on the user stack and link registers");
  REQUIRE(reg(instance, 8U) == UINT32_C(0x03400000) &&
              word_at(instance, UINT32_C(0x00012fec)) ==
                  UINT32_C(0x03400000) &&
              word_at(instance, UINT32_C(0x00012ffc)) == UINT32_C(0x00020a30),
          "the handler pushed the shared register and its link");
  /* Three returns up to swi-return, then the second one to 0x00020a30. */
  REQUIRE(log.count == 4U && log.tick[0] == 8077U && log.tick[1] == 8083U &&
              log.tick[2] == 8103U && log.tick[3] == 8115U &&
              log.address[3] == UINT32_C(0x00020a30),
          "the interrupt guest returns once more after swi-return");
  REQUIRE(log.exception_count == 3U,
          "each software interrupt emits one explicit exception event");
  for (index = 0U; index < log.exception_count; index += 1U) {
    REQUIRE(log.exception_kind[index] == MACHINE_EXCEPTION_SWI &&
                log.exception_from[index] == UINT32_C(0x10) &&
                log.exception_to[index] == UINT32_C(0x13) &&
                log.exception_vector[index] == UINT32_C(0x08) &&
                log.exception_saved[index] ==
                    log.exception_instruction[index] + UINT32_C(4),
            "a software interrupt event names its modes, vector and link");
  }
  free(image);
  machine_destroy(instance);
}

static void test_ram_device_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  return_log log = {0};

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_RAM_DEVICE);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, observe_returns, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 8150U &&
              stop.cpu_address == UINT32_C(0x000210fc),
          "the RAM device guest reaches its stop word");
  REQUIRE(reg(instance, 3U) == 0U, "the word at 0x0340c000 reads zero");
  REQUIRE(reg(instance, 6U) == 2U, "the RAM device guest returns twice");
  REQUIRE(log.ram_count == 2U && log.ram_tick[0] == 8141U &&
              log.ram_tick[1] == 8147U,
          "user mode fetches 0x000210f0 twice");
  REQUIRE(log.count == 5U && log.tick[2] == 8130U && log.tick[3] == 8141U &&
              log.address[3] == UINT32_C(0x000210f0) && log.tick[4] == 8147U &&
              log.address[4] == UINT32_C(0x000210f0),
          "both returns after swi-return go to 0x000210f0");
  free(image);
  machine_destroy(instance);
}

static void test_ram_device_none_path(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  return_log log = {0};

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_RAM_DEVICE_NONE);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, observe_returns, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 8159U &&
              stop.cpu_address == UINT32_C(0x00020a50),
          "the near-miss guest reaches its stop word");
  REQUIRE(log.ram_count == 2U && log.ram_tick[0] == 8126U &&
              log.ram_tick[1] == 8158U,
          "user mode fetches 0x000210f0 before swi-return and by a branch");
  /* Only the user-mode condition keeps this visit from printing the line. */
  REQUIRE(log.svc_count == 1U && log.svc_tick[0] == 8154U &&
              log.svc_previous_mode[0] == 0x13U,
          "supervisor mode fetches 0x000210f0 once, after supervisor mode");
  REQUIRE(log.count == 5U && log.tick[2] == 8126U &&
              log.address[2] == UINT32_C(0x000210f0) && log.tick[3] == 8148U &&
              log.tick[4] == 8156U &&
              log.address[4] == UINT32_C(0x00020a48),
          "one return follows swi-return and goes elsewhere");
  free(image);
  machine_destroy(instance);
}

/* Two guests that reach the checkpoint without a software interrupt at the
   word before it. Each fetches it once in user mode, straight after
   supervisor mode, and each runs on to a stop word. */
static void test_ram_device_miss_path(kernel_variant variant,
                                      uint64_t stop_tick,
                                      uint64_t return_tick,
                                      size_t before_visits) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  return_log log = {0};

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, variant);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, observe_returns, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == stop_tick &&
              stop.cpu_address == UINT32_C(0x000210f4),
          "the checkpoint guest reaches a decode stop at its stop word");
  REQUIRE(reg(instance, 6U) == 1U, "the checkpoint is passed once");
  REQUIRE(log.ram_count == 1U && log.ram_tick[0] == return_tick &&
              log.svc_count == 0U,
          "user mode fetches 0x000210f0 once and supervisor mode never");
  REQUIRE(log.before_svc_count == before_visits,
          "the word before the checkpoint is visited as authored");
  REQUIRE(log.count == 4U && log.tick[3] == return_tick &&
              log.address[3] == UINT32_C(0x000210f0),
          "the one return after swi-return goes to 0x000210f0");
  free(image);
  machine_destroy(instance);
}

static void test_ram_device_miss_paths(void) {
  /* The word before the checkpoint is fetched in supervisor mode only by the
     MSR guest: it is the MSR itself. */
  test_ram_device_miss_path(KERNEL_RAM_DEVICE_MSR, 8116U, 8115U, 1U);
  test_ram_device_miss_path(KERNEL_RAM_DEVICE_SWI, 8120U, 8119U, 0U);
}

/* Straight-line processor mode programs, run from ROM address zero. */
#define PROGRAM_POOL UINT32_C(0x800)

typedef struct program {
  uint8_t *image;
  uint32_t at;
  uint32_t pool;
} program;

static void start_program(program *code, uint8_t *image) {
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  code->image = image;
  code->at = 0U;
  code->pool = PROGRAM_POOL;
}

/* Returns the address of the emitted word. */
static uint32_t emit(program *code, uint32_t word) {
  uint32_t address = code->at;
  put_be32(code->image, address, word);
  code->at += 4U;
  return address;
}

static void emit_load(program *code, unsigned destination, uint32_t value) {
  put_be32(code->image, code->pool, value);
  (void)emit(code, UINT32_C(0xe59f0000) | ((uint32_t)destination << 12U) |
                       (code->pool - code->at - 8U));
  code->pool += 4U;
}

static void emit_mov(program *code, unsigned destination, uint32_t value) {
  (void)emit(code,
             UINT32_C(0xe3a00000) | ((uint32_t)destination << 12U) | value);
}

/* MSR CPSR_c, #control. */
static void emit_mode(program *code, uint32_t control) {
  (void)emit(code, UINT32_C(0xe321f000) | control);
}

/* Run the straight line from the current PC up to, not including, address. */
static void run_to(machine *instance, uint32_t address) {
  machine_stop stop;
  REQUIRE(machine_advance(instance, (address - reg(instance, 15U)) / 4U, NULL,
                          NULL, &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == address,
          "a processor mode program runs to its checkpoint");
}

/* The word at address stops at decode and changes no register. */
static void require_refused(machine *instance, uint32_t address,
                            uint32_t word) {
  uint32_t before[16];
  machine_stop stop;
  unsigned index;
  int okay;
  run_to(instance, address);
  for (index = 0U; index < 16U; index += 1U) {
    before[index] = reg(instance, index);
  }
  okay = machine_advance(instance, 1U, NULL, NULL, &stop) ==
             MACHINE_STATUS_UNSUPPORTED &&
         stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == address;
  for (index = 0U; index < 16U; index += 1U) {
    okay &= reg(instance, index) == before[index];
  }
  if (!okay) {
    (void)fprintf(stderr, "word %08x\n", (unsigned)word);
    REQUIRE(0, "a refused word stops at decode without effect");
  }
}

enum { FIQ_SLOT = 4, PRIVILEGED_MODES = 5 };
/* svc, irq, abt, und and fiq, each with I and F set. */
static const uint32_t privileged[PRIVILEGED_MODES] = {0xd3U, 0xd2U, 0xd7U,
                                                      0xdbU, 0xd1U};

/* Give every privileged mode its own r13, r14 and SPSR, and each register set
   its own r8 to r12. Ends in FIQ mode. */
static void emit_seed(program *code) {
  size_t index;
  unsigned number;
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    emit_mode(code, privileged[index]);
    emit_mov(code, 13U, 0x10U + (uint32_t)index);
    emit_mov(code, 14U, 0x20U + (uint32_t)index);
    emit_load(code, 1U, (0x10000000U * (uint32_t)(index + 1U)) | 0xd0U);
    (void)emit(code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    if (index == 0U || index == FIQ_SLOT) {
      for (number = 8U; number <= 12U; number += 1U) {
        emit_mov(code, number, (index == 0U ? 0x30U : 0x40U) + number);
      }
    }
  }
  emit_mov(code, 7U, 0x77U);
}

static int bank_reads(const machine *instance, size_t slot, int seeded) {
  uint32_t high = slot == FIQ_SLOT ? 0x40U : 0x30U;
  int okay = reg(instance, 13U) == (seeded ? 0x10U + (uint32_t)slot : 0U) &&
             reg(instance, 14U) == (seeded ? 0x20U + (uint32_t)slot : 0U) &&
             reg(instance, 7U) == (seeded ? 0x77U : 0U);
  unsigned number;
  for (number = 8U; number <= 12U; number += 1U) {
    okay &= reg(instance, number) == (seeded ? high + number : 0U);
  }
  return okay;
}

static void test_register_banks(machine *instance, uint8_t *image) {
  /* Revisiting in this order crosses the FIQ boundary twice. */
  static const size_t order[] = {0U, FIQ_SLOT, 1U, FIQ_SLOT, 2U, 3U, 0U};
  program code;
  uint32_t visits[COUNT_OF(order)];
  uint32_t user;
  size_t index;

  start_program(&code, image);
  emit_seed(&code);
  for (index = 0U; index < COUNT_OF(order); index += 1U) {
    emit_mode(&code, privileged[order[index]]);
    visits[index] = code.at;
  }
  /* User mode is entered last: nothing can leave it, so no round trip. */
  emit_mode(&code, 0xd0U);
  user = code.at;
  load_fixture(instance, image);
  for (index = 0U; index < COUNT_OF(order); index += 1U) {
    run_to(instance, visits[index]);
    REQUIRE(bank_reads(instance, order[index], 1),
            "each privileged mode reads back its own registers");
  }
  run_to(instance, user);
  REQUIRE(reg(instance, 13U) == 0U && reg(instance, 14U) == 0U &&
              reg(instance, 8U) == 0x38U && reg(instance, 7U) == 0x77U,
          "user mode has its own stack pointer and link register");
}

/* Entry from each privileged mode, each in its own run since user mode cannot
   be left. FIQ is the one whose r8 to r12 differ from the user registers. */
static void test_user_entry(machine *instance, uint8_t *image) {
  size_t index;
  unsigned number;
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    program code;
    int okay;
    start_program(&code, image);
    emit_seed(&code);
    emit_mode(&code, privileged[index]);
    emit_mode(&code, 0xd0U);
    load_fixture(instance, image);
    run_to(instance, code.at);
    okay = reg(instance, 13U) == 0U && reg(instance, 14U) == 0U &&
           reg(instance, 7U) == 0x77U;
    for (number = 8U; number <= 12U; number += 1U) {
      okay &= reg(instance, number) == 0x30U + number;
    }
    REQUIRE(okay, "user registers are separate on entry from every mode");
  }
}

static void test_mode_lifetime(machine *instance, uint8_t *image) {
  machine *other = NULL;
  program code;
  uint32_t observed[PRIVILEGED_MODES];
  uint32_t reset_status;
  uint32_t seeded;
  size_t index;
  int pass;

  /* Observe every bank first, then seed them all. */
  start_program(&code, image);
  (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
  reset_status = code.at;
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    emit_mode(&code, privileged[index]);
    observed[index] = code.at;
  }
  emit_seed(&code);
  seeded = code.at;

  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK, "second mode machine");
  if (other == NULL) {
    return;
  }
  load_fixture(instance, image);
  load_fixture(other, image);
  run_to(instance, seeded);
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    run_to(other, observed[index]);
    REQUIRE(bank_reads(other, index, 0), "two machines keep separate banks");
  }
  /* Load the reader before seeding, since a load clears saved statuses. */
  {
    program reader;
    uint32_t read;
    uint8_t *own = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
    REQUIRE(own != NULL, "second mode image allocation");
    if (own != NULL) {
      start_program(&reader, own);
      read = emit(&reader, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
      load_fixture(other, own);
      load_fixture(instance, image);
      run_to(instance, seeded); /* Writes every saved status. */
      require_refused(other, read, UINT32_C(0xe14f0000));
      free(own);
    }
  }
  machine_destroy(other);

  for (pass = 0; pass < 2; pass += 1) {
    load_fixture(instance, image);
    run_to(instance, seeded);
    if (pass == 0) {
      REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK, "mode reset");
    } else {
      load_fixture(instance, image);
    }
    run_to(instance, reset_status);
    REQUIRE(reg(instance, 0U) == 0xd3U, "reset and reload restore the mode");
    for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
      run_to(instance, observed[index]);
      REQUIRE(bank_reads(instance, index, 0), "reset and reload clear banks");
    }
  }

  /* A new image resets too: every saved status is unwritten again. */
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    uint32_t read;
    start_program(&code, image);
    emit_seed(&code);
    load_fixture(instance, image);
    run_to(instance, code.at);
    start_program(&code, image);
    emit_mode(&code, privileged[index]);
    read = emit(&code, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
    load_fixture(instance, image);
    require_refused(instance, read, UINT32_C(0xe14f0000));
  }
}

static void test_status_forms(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t source; /* Loaded into r1 before the word. */
    uint32_t word;
    uint32_t status;
  } steps[] = {
      {0U, 0xe1a00000U, 0x000000d3U},          /* Reset. */
      {0U, 0xe321f013U, 0x00000013U},          /* I and F clear. */
      {0U, 0xe321f093U, 0x00000093U},          /* I set. */
      {0U, 0xe321f053U, 0x00000053U},          /* F set. */
      {0U, 0xe321f0d3U, 0x000000d3U},          /* Both set. */
      {0U, 0xe328f20fU, 0xf00000d3U},          /* Immediate flags. */
      {0x9fffff3fU, 0xe128f001U, 0x900000d3U}, /* Flags ignore the rest. */
      {0U, 0xe321f0d2U, 0x900000d2U},
      {0xffffff13U, 0xe121f001U, 0x90000013U}, /* Control ignores the rest. */
      {0x200000d2U, 0xe129f001U, 0x200000d2U}, /* Register both. */
      {0U, 0xe329f0d7U, 0x000000d7U},          /* Immediate both. */
  };
  program code;
  uint32_t checks[COUNT_OF(steps)];
  size_t index;

  start_program(&code, image);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    emit_load(&code, 1U, steps[index].source);
    (void)emit(&code, steps[index].word);
    (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
    checks[index] = code.at;
  }
  load_fixture(instance, image);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    run_to(instance, checks[index]);
    REQUIRE(reg(instance, 0U) == steps[index].status,
            "a status write reads back");
  }
}

static void test_user_status(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t source;
    uint32_t word;
    uint32_t status;
  } steps[] = {
      {0xa00000d3U, 0xe129f001U, 0xa00000d0U}, /* Flags only change. */
      {0U, 0xe321f0d3U, 0xa00000d0U},          /* Control has no effect. */
      {0x400000dfU, 0xe129f001U, 0x400000d0U}, /* Control is ignored. */
      {0x00000033U, 0xe121f001U, 0x400000d0U},
      {0U, 0xe328f20fU, 0xf00000d0U},
      {0x10000000U, 0xe128f001U, 0x100000d0U},
  };
  static const uint32_t refused[] = {
      0xe14f0000U, /* MRS r0, SPSR. */
      0xe169f001U, 0xe168f001U, 0xe161f001U, 0xe368f20fU, /* MSR SPSR. */
      0xe1b0f00eU, /* MOVS pc, lr. */
  };
  program code;
  uint32_t checks[COUNT_OF(steps)];
  size_t index;

  start_program(&code, image);
  emit_mode(&code, 0xd0U);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    emit_load(&code, 1U, steps[index].source);
    (void)emit(&code, steps[index].word);
    (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
    checks[index] = code.at;
  }
  load_fixture(instance, image);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    run_to(instance, checks[index]);
    REQUIRE(reg(instance, 0U) == steps[index].status,
            "a user mode status write changes flags only");
  }

  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    uint32_t address;
    start_program(&code, image);
    emit_load(&code, 1U, 0x000000d3U);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    emit_mode(&code, 0xd0U);
    address = emit(&code, refused[index]);
    load_fixture(instance, image);
    require_refused(instance, address, refused[index]);
  }

  /* Reserved bits above the control byte are refused in user mode too. */
  {
    uint32_t address;
    start_program(&code, image);
    emit_mode(&code, 0xd0U);
    emit_load(&code, 1U, 0x400001d0U);
    address = emit(&code, UINT32_C(0xe129f001)); /* MSR CPSR, r1. */
    load_fixture(instance, image);
    require_refused(instance, address, UINT32_C(0xe129f001));
  }
}

/* One refused word after a valid SPSR write, with source in r1. */
static void refuse_word(machine *instance, uint8_t *image, uint32_t word,
                        uint32_t source) {
  program code;
  uint32_t address;
  start_program(&code, image);
  /* IRQ and the current svc bank differ, so a switch ahead of the refusal
     shows in r13 and r14. */
  emit_mode(&code, 0xd2U);
  emit_mov(&code, 13U, 0x51U);
  emit_mov(&code, 14U, 0x52U);
  emit_mode(&code, 0xd3U);
  emit_mov(&code, 13U, 0x61U);
  emit_mov(&code, 14U, 0x62U);
  emit_load(&code, 1U, 0x000000d3U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  emit_load(&code, 1U, source);
  address = emit(&code, word);
  load_fixture(instance, image);
  require_refused(instance, address, word);
}

static void test_refused_status_forms(machine *instance, uint8_t *image) {
  static const uint32_t words[] = {
      0xe10ff000U, 0xe14ff000U, /* MRS with R15. */
      0xe129f00fU, 0xe128f00fU, 0xe121f00fU, /* MSR from R15. */
      0xe169f00fU, 0xe168f00fU, 0xe161f00fU,
      0xe120f001U, 0xe122f001U, 0xe124f001U, 0xe12ff001U, /* Field values. */
      0xe160f001U, 0xe162f001U, 0xe164f001U, 0xe16ff001U,
      0xe320f0d3U, 0xe322f0d3U, 0xe324f0d3U, 0xe32ff0d3U,
      0xe360f0d3U, 0xe362f0d3U, 0xe364f0d3U, 0xe36ff0d3U,
      0xe10f0001U, /* MRS with low bits. */
  };
  /* The last source names another modelled mode, IRQ. */
  static const uint32_t reserved[] = {0x400001d3U, 0x080000d3U, 0x000001d3U,
                                      0x400001d2U};
  static const uint32_t modes[] = {0x00U, 0x14U, 0x15U, 0x16U,
                                   0x1aU, 0x1fU, 0x33U};
  size_t index;
  unsigned bit;
  for (index = 0U; index < COUNT_OF(words); index += 1U) {
    refuse_word(instance, image, words[index], 0x400000d2U);
  }
  for (bit = 4U; bit <= 11U; bit += 1U) {
    refuse_word(instance, image, 0xe129f001U | (1U << bit), 0x400000d2U);
    refuse_word(instance, image, 0xe169f001U | (1U << bit), 0x400000d2U);
    /* MOVS pc, lr with a shifted operand is another form. */
    refuse_word(instance, image, 0xe1b0f00eU | (1U << bit), 0x400000d2U);
  }
  /* The bits each encoding fixes: MSR 15:12, MRS 19:16 and 11:0. */
  for (bit = 12U; bit <= 15U; bit += 1U) {
    refuse_word(instance, image, 0xe129f001U & ~(1U << bit), 0x400000d2U);
    refuse_word(instance, image, 0xe169f001U & ~(1U << bit), 0x400000d2U);
    refuse_word(instance, image, 0xe329f0d3U & ~(1U << bit), 0U);
    refuse_word(instance, image, 0xe369f0d3U & ~(1U << bit), 0U);
  }
  for (bit = 16U; bit <= 19U; bit += 1U) {
    refuse_word(instance, image, 0xe10f0000U & ~(1U << bit), 0U);
    refuse_word(instance, image, 0xe14f0000U & ~(1U << bit), 0U);
  }
  for (bit = 0U; bit <= 11U; bit += 1U) {
    refuse_word(instance, image, 0xe10f0000U | (1U << bit), 0U);
    refuse_word(instance, image, 0xe14f0000U | (1U << bit), 0U);
  }
  for (index = 0U; index < COUNT_OF(reserved); index += 1U) {
    refuse_word(instance, image, 0xe129f001U, reserved[index]);
    refuse_word(instance, image, 0xe169f001U, reserved[index]);
  }
  for (index = 0U; index < COUNT_OF(modes); index += 1U) {
    uint32_t control = 0xc0U | modes[index];
    refuse_word(instance, image, 0xe121f001U, control);
    refuse_word(instance, image, 0xe129f001U, control);
    refuse_word(instance, image, 0xe321f000U | control, 0U);
    refuse_word(instance, image, 0xe161f001U, control);
    refuse_word(instance, image, 0xe169f001U, control);
  }
}

static void test_processor_modes(void) {
  machine *instance;
  uint8_t *image;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_register_banks(instance, image);
  test_user_entry(instance, image);
  test_mode_lifetime(instance, image);
  test_status_forms(instance, image);
  test_user_status(instance, image);
  test_refused_status_forms(instance, image);
  free(image);
  machine_destroy(instance);
}

static void test_saved_status_values(machine *instance, uint8_t *image) {
  /* Indexed like privileged[]. Partial writes then replace one field. */
  static const uint32_t full[PRIVILEGED_MODES] = {
      0x10000010U, 0x20000051U, 0x30000092U, 0x400000d3U, 0x50000017U};
  program code;
  uint32_t reads[3][PRIVILEGED_MODES];
  size_t index;
  int round;

  start_program(&code, image);
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    emit_mode(&code, privileged[index]);
    emit_load(&code, 1U, full[index]);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  }
  for (round = 0; round < 3; round += 1) {
    for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
      emit_mode(&code, privileged[index]);
      if (round == 1) {
        (void)emit(&code, UINT32_C(0xe368f20f)); /* Flags only, immediate. */
      } else if (round == 2) {
        emit_load(&code, 1U, 0xffffff1bU);
        (void)emit(&code, UINT32_C(0xe161f001)); /* Control only. */
      }
      (void)emit(&code, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
      reads[round][index] = code.at;
    }
  }
  load_fixture(instance, image);
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    run_to(instance, reads[0][index]);
    REQUIRE(reg(instance, 0U) == full[index],
            "each exception mode holds its own saved status");
  }
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    run_to(instance, reads[1][index]);
    REQUIRE(reg(instance, 0U) == (0xf0000000U | (full[index] & 0xffU)),
            "a flags-only write keeps the saved control bits");
  }
  for (index = 0U; index < PRIVILEGED_MODES; index += 1U) {
    run_to(instance, reads[2][index]);
    REQUIRE(reg(instance, 0U) == 0xf000001bU,
            "a control-only write keeps the saved flags");
  }
}

/* The saved status forms the banked controls above do not write. */
static void test_saved_status_forms(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t source; /* Loaded into r1 before the word. */
    uint32_t word;
    uint32_t status;
  } steps[] = {
      {0U, 0xe369f0d7U, 0x000000d7U},          /* Immediate both, first. */
      {0x9fffff3fU, 0xe168f001U, 0x900000d7U}, /* Register flags. */
      {0U, 0xe361f092U, 0x90000092U},          /* Immediate control. */
      {0U, 0xe369f0d1U, 0x000000d1U},          /* Immediate both, again. */
  };
  program code;
  uint32_t checks[COUNT_OF(steps)];
  size_t index;

  start_program(&code, image);
  emit_mode(&code, 0xd2U);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    emit_load(&code, 1U, steps[index].source);
    (void)emit(&code, steps[index].word);
    (void)emit(&code, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
    checks[index] = code.at;
  }
  load_fixture(instance, image);
  for (index = 0U; index < COUNT_OF(steps); index += 1U) {
    run_to(instance, checks[index]);
    REQUIRE(reg(instance, 0U) == steps[index].status,
            "a saved status write reads back");
  }
}

static void test_unwritten_saved_status(machine *instance, uint8_t *image) {
  static const uint32_t refused[] = {
      0xe14f0000U, /* MRS r0, SPSR. */
      0xe168f001U, 0xe368f20fU, /* Flags only. */
      0xe161f001U, /* Control only. */
      0xe1b0f00eU, /* MOVS pc, lr. */
  };
  size_t mode;
  size_t index;
  for (mode = 0U; mode < PRIVILEGED_MODES; mode += 1U) {
    for (index = 0U; index < COUNT_OF(refused); index += 1U) {
      program code;
      uint32_t address;
      start_program(&code, image);
      /* Another mode's saved status is written. */
      emit_mode(&code, privileged[(mode + 1U) % PRIVILEGED_MODES]);
      emit_load(&code, 1U, 0x000000d3U);
      (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
      emit_mode(&code, privileged[mode]);
      emit_mov(&code, 14U, 0x40U);
      address = emit(&code, refused[index]);
      load_fixture(instance, image);
      require_refused(instance, address, refused[index]);
    }
  }
}

static void test_saved_status_restores(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t from; /* Control byte of the returning mode. */
    uint32_t saved;
  } rows[] = {
      {0xd3U, 0x90000050U}, /* To usr. */
      {0xd3U, 0xa0000091U}, /* To fiq. */
      {0xd3U, 0x60000012U}, /* To irq. */
      {0xd2U, 0x500000d3U}, /* From irq to svc. */
      {0xd3U, 0x30000017U}, /* To abt. */
      {0xd3U, 0xc000005bU}, /* To und. */
  };
  size_t index;
  for (index = 0U; index < COUNT_OF(rows); index += 1U) {
    uint32_t to = rows[index].saved & 0x1fU;
    int user = to == 0x10U;
    program code;
    uint32_t movs;
    machine_stop stop;

    start_program(&code, image);
    if (!user) {
      emit_mode(&code, 0xc0U | to);
      emit_mov(&code, 8U, 0x18U);
      emit_mov(&code, 13U, 0x51U);
      emit_mov(&code, 14U, 0x52U);
    }
    emit_mode(&code, rows[index].from);
    emit_mov(&code, 13U, 0x61U);
    emit_load(&code, 1U, rows[index].saved);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    /* The target is past the stop word that follows the return. */
    emit_mov(&code, 14U, code.at + 12U);
    movs = emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
    (void)emit(&code, UINT32_C(0xee000000));
    (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
    load_fixture(instance, image);
    run_to(instance, movs);
    REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                stop.cpu_address == movs + 12U,
            "MOVS returns to the old mode's link address");
    REQUIRE(reg(instance, 0U) == rows[index].saved,
            "MOVS restores flags, masks and mode");
    REQUIRE(reg(instance, 13U) == (user ? 0U : 0x51U) &&
                reg(instance, 14U) == (user ? 0U : 0x52U) &&
                reg(instance, 8U) == (user ? 0U : 0x18U),
            "MOVS shows the destination mode's registers");
  }
}

static void test_saved_status_banks(void) {
  machine *instance;
  uint8_t *image;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_saved_status_values(instance, image);
  test_saved_status_forms(instance, image);
  test_unwritten_saved_status(instance, image);
  test_saved_status_restores(instance, image);
  free(image);
  machine_destroy(instance);
}

/* Every PC write form, with each low-bit value, continues at 0x40. */
static void test_aligned_pc_writes(void) {
  enum { BY_MOV, BY_ADD, BY_LDR, BY_LDM, BY_MOVS, FORMS };
  machine *instance;
  uint8_t *image;
  uint32_t low;
  int form;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  for (form = 0; form < FORMS; form += 1) {
    for (low = 1U; low <= 3U; low += 1U) {
      uint32_t target = 0x40U + low;
      program code;
      event_log log;
      machine_stop stop;
      size_t index;
      int fetched = 0;
      int okay;

      start_program(&code, image);
      if (form == BY_MOV || form == BY_ADD) {
        emit_load(&code, 1U, target);
        /* MOV pc, r1 or ADD pc, r1, #0. */
        (void)emit(&code, form == BY_MOV ? UINT32_C(0xe1a0f001)
                                         : UINT32_C(0xe281f000));
      } else if (form == BY_LDR) {
        emit_load(&code, 15U, target);
      } else if (form == BY_LDM) {
        put_be32(image, 0x900U, 0x33U);
        put_be32(image, 0x904U, target);
        emit_load(&code, 2U, MACHINE_ROM_BASE + 0x900U);
        (void)emit(&code, UINT32_C(0xe8b28008)); /* LDMIA r2!, {r3, pc}. */
      } else {
        emit_load(&code, 1U, 0xd3U);
        (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
        emit_load(&code, 14U, target);
        (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
      }
      put_be32(image, 0x40U, UINT32_C(0xe3a0705a)); /* MOV r7, #0x5a. */
      put_be32(image, 0x44U, UINT32_C(0xee000000)); /* Stop. */
      load_fixture(instance, image);
      (void)memset(&log, 0, sizeof(log));
      okay = machine_advance(instance, 16U, observe, &log, &stop) ==
                 MACHINE_STATUS_UNSUPPORTED &&
             stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == 0x44U &&
             reg(instance, 7U) == 0x5aU && !log.overflow;
      for (index = 0U; index < log.count; index += 1U) {
        fetched |= log.events[index].kind == MACHINE_EVENT_FETCH &&
                   log.events[index].address == 0x40U;
      }
      okay &= fetched;
      if (form == BY_LDM) {
        okay &= reg(instance, 2U) == MACHINE_ROM_BASE + 0x908U &&
                reg(instance, 3U) == 0x33U;
      }
      if (!okay) {
        (void)fprintf(stderr, "form %d low %u\n", form, (unsigned)low);
        REQUIRE(0, "an unaligned PC write continues at the aligned word");
      }
    }
  }
  free(image);
  machine_destroy(instance);
}

static void test_kernel_handoff(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_kernel_image(image, KERNEL_ENTRY);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.tick == 7958U &&
              stop.cpu_address == UINT32_C(0x00010100),
          "the hand-off guest reaches its kernel entry");
  REQUIRE(reg(instance, 3U) == 10U, "the line poll loads line 10");
  REQUIRE(word_at(instance, UINT32_C(0x03300008)) == UINT32_C(0x6000),
          "the display enable bits are set in MCTL");
  REQUIRE(word_at(instance, UINT32_C(0x03400084)) == UINT32_C(0x33),
          "both ADBIO pins are driven high");
  free(image);
  machine_destroy(instance);
}

static void test_condition_field(void) {
  /* One flag vector that passes and one that fails for EQ through LE. */
  static const uint32_t vectors[14][2] = {
      {0x40000000U, 0x00000000U}, {0x00000000U, 0x40000000U},
      {0x20000000U, 0x00000000U}, {0x00000000U, 0x20000000U},
      {0x80000000U, 0x00000000U}, {0x00000000U, 0x80000000U},
      {0x10000000U, 0x00000000U}, {0x00000000U, 0x10000000U},
      {0x20000000U, 0x60000000U}, {0x60000000U, 0x20000000U},
      {0x90000000U, 0x80000000U}, {0x80000000U, 0x90000000U},
      {0x00000000U, 0x40000000U}, {0x40000000U, 0x00000000U},
  };
  /* Each runs with Z set under NE, so none of them may have an effect. */
  static const uint32_t skipped[] = {
      0x1129f006U, /* MSR CPSR, r6 would clear Z. */
      0x1169f004U, /* MSR SPSR, r4. */
      0x114f7000U, /* MRS r7, SPSR. */
      0x11b0f00eU, /* MOVS pc, lr. */
      0x1f000000U, /* SWI. */
      0x10070392U, /* MUL r7, r2, r3. */
  };
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  uint32_t condition;
  uint32_t passes;
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  put_be32(image, 0U, UINT32_C(0xe59f4008)); /* LDR r4, =flags. */
  put_be32(image, 4U, UINT32_C(0xe129f004)); /* MSR CPSR, r4. */
  for (condition = 0U; condition < 15U; condition += 1U) {
    for (passes = 0U; passes < 2U; passes += 1U) {
      uint32_t flags = 0U;
      uint32_t expected = 1U;
      if (condition < 14U) {
        flags = vectors[condition][passes == 0U ? 1 : 0];
        expected = passes;
      }
      put_be32(image, 8U, (condition << 28U) | UINT32_C(0x03a05001));
      put_be32(image, 16U, flags | UINT32_C(0xd3));
      load_fixture(instance, image);
      REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                      MACHINE_STATUS_BUDGET &&
                  stop.cpu_address == 12U && reg(instance, 5U) == expected,
              "a condition gates the marker move");
    }
  }
  /* HI and LS with carry and zero both clear isolate the carry term. */
  for (condition = 8U; condition < 10U; condition += 1U) {
    put_be32(image, 8U, (condition << 28U) | UINT32_C(0x03a05001));
    put_be32(image, 16U, UINT32_C(0xd3));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                reg(instance, 5U) == (condition == 9U ? 1U : 0U),
            "HI needs carry and LS passes without it");
  }
  put_be32(image, 8U, UINT32_C(0xf3a05001));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == 8U &&
              reg(instance, 5U) == 0U,
          "condition 1111 stops at decode");

  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0U, UINT32_C(0xe59f4018));  /* LDR r4, =Z set. */
  put_be32(image, 4U, UINT32_C(0xe59f6018));  /* LDR r6, =flags clear. */
  put_be32(image, 8U, UINT32_C(0xe129f004));  /* MSR CPSR, r4. */
  put_be32(image, 16U, UINT32_C(0x03a05001)); /* MOVEQ r5, #1. */
  put_be32(image, 20U, UINT32_C(0xe14f7000)); /* MRS r7, SPSR. */
  put_be32(image, 32U, UINT32_C(0x400000d3));
  put_be32(image, 36U, UINT32_C(0x000000d3));
  for (index = 0U; index < sizeof(skipped) / sizeof(skipped[0]); index += 1U) {
    put_be32(image, 12U, skipped[index]);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                stop.cpu_address == 16U,
            "a skipped instruction only advances the program counter");
    REQUIRE(machine_advance(instance, 2U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_UNSUPPORTED &&
                stop.cpu_address == 20U,
            "a skipped instruction leaves SPSR uninitialized");
    REQUIRE(reg(instance, 4U) == UINT32_C(0x400000d3) &&
                reg(instance, 5U) == 1U &&
                reg(instance, 6U) == UINT32_C(0xd3) &&
                reg(instance, 7U) == 0U && reg(instance, 14U) == 0U,
            "a skipped instruction changes no register or flag");
  }
  free(image);
  machine_destroy(instance);
}

/* One data-processing word under test. The operands are Rn=r0, Rm=r1, Rs=r2
   and Rd=r4. Flags are NZCV nibbles. */
typedef struct alu_vector {
  uint32_t word;
  uint32_t rn;
  uint32_t rm;
  uint32_t rs;
  uint32_t flags_in;
  uint32_t expected_rd;
  uint32_t flags_out;
} alu_vector;

#define ALU_SENTINEL UINT32_C(0x13579bdf)
#define ALU_WORD_ADDRESS UINT32_C(0x18)

static void build_alu_image(uint8_t *image, const alu_vector *vector) {
  static const uint32_t program[] = {
      UINT32_C(0xe59f0078), /* 0x00 LDR r0, [0x80]. */
      UINT32_C(0xe59f1078), /* 0x04 LDR r1, [0x84]. */
      UINT32_C(0xe59f2078), /* 0x08 LDR r2, [0x88]. */
      UINT32_C(0xe59f4078), /* 0x0c LDR r4, [0x8c]. */
      UINT32_C(0xe59f3078), /* 0x10 LDR r3, [0x90]. */
      UINT32_C(0xe129f003), /* 0x14 MSR CPSR, r3. */
      UINT32_C(0x00000000), /* 0x18 word under test. */
      UINT32_C(0x43a08001), /* 0x1c MOVMI r8, #1. */
      UINT32_C(0x03a09001), /* 0x20 MOVEQ r9, #1. */
      UINT32_C(0x23a0a001), /* 0x24 MOVCS r10, #1. */
      UINT32_C(0x63a0b001), /* 0x28 MOVVS r11, #1. */
  };
  size_t index;
  for (index = 0U; index < sizeof(program) / sizeof(program[0]); index += 1U) {
    put_be32(image, index * 4U, program[index]);
  }
  put_be32(image, ALU_WORD_ADDRESS, vector->word);
  put_be32(image, 0x80U, vector->rn);
  put_be32(image, 0x84U, vector->rm);
  put_be32(image, 0x88U, vector->rs);
  put_be32(image, 0x8cU, ALU_SENTINEL);
  put_be32(image, 0x90U, (vector->flags_in << 28U) | UINT32_C(0xd3));
}

static void check_alu(machine *instance, uint8_t *image,
                      const alu_vector *vector, size_t index) {
  machine_stop stop;
  uint32_t flags;
  build_alu_image(image, vector);
  load_fixture(instance, image);
  if (machine_advance(instance, 11U, NULL, NULL, &stop) !=
          MACHINE_STATUS_BUDGET ||
      stop.cpu_address != UINT32_C(0x2c)) {
    (void)fprintf(stderr, "vector %zu word %08x\n", index,
                  (unsigned)vector->word);
    REQUIRE(0, "data-processing vector executes");
    return;
  }
  flags = (reg(instance, 8U) << 3U) | (reg(instance, 9U) << 2U) |
          (reg(instance, 10U) << 1U) | reg(instance, 11U);
  if (reg(instance, 4U) != vector->expected_rd || flags != vector->flags_out) {
    (void)fprintf(stderr, "vector %zu word %08x: rd %08x flags %x\n", index,
                  (unsigned)vector->word, (unsigned)reg(instance, 4U),
                  (unsigned)flags);
    REQUIRE(0, "data-processing result and flags");
  }
}

static void test_opcode_forms(machine *instance, uint8_t *image) {
  /* Rn is 0x81000001 and the second operand is 0xff000000 in every form.
     Carry and overflow start set. A logical row lists only N and Z. */
  static const struct {
    uint32_t result;
    uint32_t flags;
    int writes;
    int logical;
  } rows[16] = {
      {0x81000000U, 0x8U, 1, 1}, /* AND */
      {0x7e000001U, 0x0U, 1, 1}, /* EOR */
      {0x82000001U, 0x8U, 1, 0}, /* SUB */
      {0x7dffffffU, 0x2U, 1, 0}, /* RSB */
      {0x80000001U, 0xaU, 1, 0}, /* ADD */
      {0x80000002U, 0xaU, 1, 0}, /* ADC */
      {0x82000001U, 0x8U, 1, 0}, /* SBC */
      {0x7dffffffU, 0x2U, 1, 0}, /* RSC */
      {0x81000000U, 0x8U, 0, 1}, /* TST */
      {0x7e000001U, 0x0U, 0, 1}, /* TEQ */
      {0x82000001U, 0x8U, 0, 0}, /* CMP */
      {0x80000001U, 0xaU, 0, 0}, /* CMN */
      {0xff000001U, 0x8U, 1, 1}, /* ORR */
      {0xff000000U, 0x8U, 1, 1}, /* MOV */
      {0x00000001U, 0x0U, 1, 1}, /* BIC */
      {0x00ffffffU, 0x0U, 1, 1}, /* MVN */
  };
  static const struct {
    uint32_t operand;
    uint32_t rm;
    uint32_t rs;
    uint32_t carry;
  } forms[3] = {
      {0x020004ffU, 0U, 0U, 0x2U},           /* #0xff ROR 8. */
      {0x00000201U, 0x0ff00000U, 0U, 0x0U},  /* r1, LSL #4. */
      {0x00000211U, 0x00000ff0U, 20U, 0x0U}, /* r1, LSL r2. */
  };
  uint32_t opcode;
  size_t form;
  for (opcode = 0U; opcode < 16U; opcode += 1U) {
    for (form = 0U; form < 3U; form += 1U) {
      uint32_t compare = opcode >= 8U && opcode <= 11U ? 1U : 0U;
      uint32_t move = opcode == 13U || opcode == 15U ? 1U : 0U;
      alu_vector vector;
      vector.word = UINT32_C(0xe0100000) | (opcode << 21U) |
                    (compare != 0U ? 0U : UINT32_C(0x4000)) |
                    forms[form].operand;
      vector.rn = move != 0U ? 0U : UINT32_C(0x81000001);
      vector.rm = forms[form].rm;
      vector.rs = forms[form].rs;
      vector.flags_in = 0x3U;
      vector.expected_rd =
          rows[opcode].writes ? rows[opcode].result : ALU_SENTINEL;
      vector.flags_out = rows[opcode].logical
                             ? rows[opcode].flags | forms[form].carry | 0x1U
                             : rows[opcode].flags;
      check_alu(instance, image, &vector, (size_t)opcode * 3U + form);
    }
  }
}

static void test_shifter_rows(machine *instance, uint8_t *image) {
  /* MOVS r4, <operand>. V starts set and a logical operation keeps it. */
  static const alu_vector rows[] = {
      /* word, rn, rm, rs, flags in, rd, flags out */
      {0xe3b04080U, 0U, 0U, 0U, 0x1U, 0x80U, 0x1U}, /* #0x80 keeps C clear. */
      {0xe3b04080U, 0U, 0U, 0U, 0x3U, 0x80U, 0x3U}, /* #0x80 keeps C set. */
      {0xe3b04102U, 0U, 0U, 0U, 0x1U, 0x80000000U, 0xbU}, /* rotated, C=1. */
      {0xe3b04801U, 0U, 0U, 0U, 0x3U, 0x00010000U, 0x1U}, /* rotated, C=0. */
      {0xe1b04001U, 0U, 0x80000001U, 0U, 0x1U, 0x80000001U, 0x9U}, /* LSL #0 */
      {0xe1b04001U, 0U, 0x80000001U, 0U, 0x3U, 0x80000001U, 0xbU},
      {0xe1b04081U, 0U, 0x80000001U, 0U, 0x1U, 0x00000002U, 0x3U}, /* LSL #1 */
      {0xe1b04f81U, 0U, 0x80000003U, 0U, 0x1U, 0x80000000U, 0xbU}, /* LSL #31 */
      {0xe1b04201U, 0U, 0x0ff00000U, 0U, 0x3U, 0xff000000U, 0x9U}, /* LSL #4 */
      {0xe1b04021U, 0U, 0x80000000U, 0U, 0x1U, 0U, 0x7U}, /* LSR #32 */
      {0xe1b04021U, 0U, 0x7fffffffU, 0U, 0x3U, 0U, 0x5U},
      {0xe1b040a1U, 0U, 3U, 0U, 0x1U, 1U, 0x3U},           /* LSR #1 */
      {0xe1b04fa1U, 0U, 0x80000000U, 0U, 0x3U, 1U, 0x1U},  /* LSR #31 */
      {0xe1b04041U, 0U, 0x80000000U, 0U, 0x1U, 0xffffffffU, 0xbU}, /* ASR #32 */
      {0xe1b04041U, 0U, 0x7fffffffU, 0U, 0x3U, 0U, 0x5U},
      {0xe1b04241U, 0U, 0x80000008U, 0U, 0x1U, 0xf8000000U, 0xbU}, /* ASR #4 */
      {0xe1b04fc1U, 0U, 0x40000000U, 0U, 0x1U, 0U, 0x7U},  /* ASR #31 */
      {0xe1b04061U, 0U, 3U, 0U, 0x1U, 1U, 0x3U},           /* RRX, C clear. */
      {0xe1b04061U, 0U, 3U, 0U, 0x3U, 0x80000001U, 0xbU},  /* RRX, C set. */
      {0xe1b04061U, 0U, 2U, 0U, 0x3U, 0x80000001U, 0x9U},
      {0xe1b04461U, 0U, 0xffU, 0U, 0x1U, 0xff000000U, 0xbU}, /* ROR #8 */
      /* LSL r2: only the low byte of Rs counts. */
      {0xe1b04211U, 0U, 0x80000001U, 0U, 0x1U, 0x80000001U, 0x9U},
      {0xe1b04211U, 0U, 0x80000001U, 0U, 0x3U, 0x80000001U, 0xbU},
      {0xe1b04211U, 0U, 0x80000001U, 1U, 0x1U, 2U, 0x3U},
      {0xe1b04211U, 0U, 0x80000001U, 31U, 0x3U, 0x80000000U, 0x9U},
      {0xe1b04211U, 0U, 0x80000001U, 32U, 0x1U, 0U, 0x7U},
      {0xe1b04211U, 0U, 0x80000000U, 32U, 0x3U, 0U, 0x5U},
      {0xe1b04211U, 0U, 0x80000001U, 33U, 0x3U, 0U, 0x5U},
      {0xe1b04211U, 0U, 0x80000001U, 256U, 0x1U, 0x80000001U, 0x9U},
      /* LSR r2. */
      {0xe1b04231U, 0U, 0x80000001U, 0U, 0x3U, 0x80000001U, 0xbU},
      {0xe1b04231U, 0U, 0x80000001U, 1U, 0x1U, 0x40000000U, 0x3U},
      {0xe1b04231U, 0U, 0x80000001U, 31U, 0x3U, 1U, 0x1U},
      {0xe1b04231U, 0U, 0x80000001U, 32U, 0x1U, 0U, 0x7U},
      {0xe1b04231U, 0U, 0x00000001U, 32U, 0x3U, 0U, 0x5U},
      {0xe1b04231U, 0U, 0x80000001U, 33U, 0x3U, 0U, 0x5U},
      {0xe1b04231U, 0U, 0x80000001U, 256U, 0x1U, 0x80000001U, 0x9U},
      /* ASR r2. */
      {0xe1b04251U, 0U, 0x80000001U, 0U, 0x3U, 0x80000001U, 0xbU},
      {0xe1b04251U, 0U, 0x80000001U, 1U, 0x1U, 0xc0000000U, 0xbU},
      {0xe1b04251U, 0U, 0x80000001U, 31U, 0x3U, 0xffffffffU, 0x9U},
      {0xe1b04251U, 0U, 0x80000001U, 32U, 0x1U, 0xffffffffU, 0xbU},
      {0xe1b04251U, 0U, 0x80000001U, 33U, 0x1U, 0xffffffffU, 0xbU},
      {0xe1b04251U, 0U, 0x7fffffffU, 33U, 0x3U, 0U, 0x5U},
      {0xe1b04251U, 0U, 0x80000001U, 256U, 0x1U, 0x80000001U, 0x9U},
      /* ROR r2. */
      {0xe1b04271U, 0U, 0x80000001U, 0U, 0x3U, 0x80000001U, 0xbU},
      {0xe1b04271U, 0U, 0x80000001U, 1U, 0x1U, 0xc0000000U, 0xbU},
      {0xe1b04271U, 0U, 0x80000001U, 31U, 0x3U, 3U, 0x1U},
      {0xe1b04271U, 0U, 0x80000001U, 32U, 0x1U, 0x80000001U, 0xbU},
      {0xe1b04271U, 0U, 0x80000001U, 33U, 0x1U, 0xc0000000U, 0xbU},
      {0xe1b04271U, 0U, 0x80000001U, 256U, 0x1U, 0x80000001U, 0x9U},
      /* R15 reads the instruction address plus eight. */
      {0xe1a0400fU, 0U, 0U, 0U, 0x0U, 0x20U, 0x0U},  /* MOV r4, pc. */
      {0xe28f4000U, 0U, 0U, 0U, 0x0U, 0x20U, 0x0U},  /* ADD r4, pc, #0. */
      {0xe1a0408fU, 0U, 0U, 0U, 0x0U, 0x40U, 0x0U},  /* MOV r4, pc, LSL #1. */
      /* A false condition leaves a flag-setting operation without effect. */
      {0x10904001U, 1U, 1U, 0U, 0x4U, ALU_SENTINEL, 0x4U}, /* ADDSNE. */
  };
  size_t index;
  for (index = 0U; index < sizeof(rows) / sizeof(rows[0]); index += 1U) {
    check_alu(instance, image, &rows[index], index);
  }
}

static int64_t as_signed(uint32_t value) {
  return value >= UINT32_C(0x80000000) ? (int64_t)value - INT64_C(0x100000000)
                                       : (int64_t)value;
}

static void test_arithmetic_sweep(machine *instance, uint8_t *image) {
  static const uint32_t values[] = {0U, 1U, 0x7fffffffU, 0x80000000U,
                                    0xffffffffU};
  static const uint32_t opcodes[] = {2U, 3U, 4U, 5U, 6U, 7U, 10U, 11U};
  size_t op;
  size_t i;
  size_t j;
  uint32_t carry;
  for (op = 0U; op < sizeof(opcodes) / sizeof(opcodes[0]); op += 1U) {
    for (i = 0U; i < 5U; i += 1U) {
      for (j = 0U; j < 5U; j += 1U) {
        for (carry = 0U; carry < 2U; carry += 1U) {
          uint32_t opcode = opcodes[op];
          int reverse = opcode == 3U || opcode == 7U;
          int add = opcode == 4U || opcode == 5U || opcode == 11U;
          uint32_t x = reverse ? values[j] : values[i];
          uint32_t y = reverse ? values[i] : values[j];
          uint64_t extra = 0U;
          uint32_t result;
          int64_t wide;
          uint32_t carry_out;
          alu_vector vector;
          if (opcode == 5U) {
            extra = carry;
          } else if (opcode == 6U || opcode == 7U) {
            extra = 1U - carry; /* Borrow. */
          }
          if (add) {
            result = (uint32_t)((uint64_t)x + y + extra);
            carry_out = (uint64_t)x + y + extra > UINT64_C(0xffffffff);
            wide = as_signed(x) + as_signed(y) + (int64_t)extra;
          } else {
            result = (uint32_t)((uint64_t)x - y - extra);
            carry_out = (uint64_t)x >= (uint64_t)y + extra;
            wide = as_signed(x) - as_signed(y) - (int64_t)extra;
          }
          vector.word = UINT32_C(0xe0100001) | (opcode << 21U) |
                        (opcode >= 8U ? 0U : UINT32_C(0x4000));
          vector.rn = values[i];
          vector.rm = values[j];
          vector.rs = 0U;
          vector.flags_in = carry << 1U;
          vector.expected_rd = opcode >= 8U ? ALU_SENTINEL : result;
          vector.flags_out =
              ((result >> 31U) << 3U) | ((result == 0U ? 1U : 0U) << 2U) |
              (carry_out << 1U) |
              (wide < INT32_MIN || wide > INT32_MAX ? 1U : 0U);
          check_alu(instance, image, &vector,
                    op * 100U + i * 20U + j * 2U + carry);
        }
      }
    }
  }
}

static void test_signed_branches(machine *instance, uint8_t *image) {
  /* Both comparisons overflow: the first is signed less, the second greater. */
  static const uint32_t pairs[2][2] = {{0x80000000U, 1U},
                                       {0x7fffffffU, 0xffffffffU}};
  static const struct {
    uint32_t condition;
    int taken[2];
  } branches[] = {
      {0xaU, {0, 1}}, {0xbU, {1, 0}}, {0xcU, {0, 1}}, {0xdU, {1, 0}}};
  machine_stop stop;
  size_t pair;
  size_t index;
  for (pair = 0U; pair < 2U; pair += 1U) {
    for (index = 0U; index < 4U; index += 1U) {
      (void)memset(image, 0, BOOT_IMAGE_SIZE);
      put_be32(image, 0U, UINT32_C(0xe59f0078)); /* LDR r0, [0x80]. */
      put_be32(image, 4U, UINT32_C(0xe59f1078)); /* LDR r1, [0x84]. */
      put_be32(image, 8U, UINT32_C(0xe1500001)); /* CMP r0, r1. */
      put_be32(image, 12U,
               (branches[index].condition << 28U) | UINT32_C(0x0a000001));
      put_be32(image, 0x80U, pairs[pair][0]);
      put_be32(image, 0x84U, pairs[pair][1]);
      load_fixture(instance, image);
      REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
                      MACHINE_STATUS_BUDGET &&
                  stop.cpu_address ==
                      (branches[index].taken[pair] ? UINT32_C(0x18)
                                                   : UINT32_C(0x10)),
              "a signed branch follows an overflowing comparison");
    }
  }
}

static void test_pc_writes_and_refusals(machine *instance, uint8_t *image) {
  static const uint32_t transfers[] = {
      0xe1a0f001U, /* MOV pc, r1. */
      0xe281f000U, /* ADD pc, r1, #0. */
  };
  static const uint32_t refused[] = {
      0xe080f211U, 0xe08f4211U, 0xe080421fU, 0xe0804f11U, /* R15 shifts. */
      0xe1b0f001U, 0xe3b0f000U, /* S with Rd of 15. */
      /* The accepted SUBS form is refused here because this fixture writes no
         saved status; the written-status check, not the blanket rule, decides. */
      0xe25ef004U,
      0xe1004001U, 0xe3204001U, 0xe1404001U, 0xe1604001U, /* S clear. */
      0xe0040294U, 0xe1404091U, 0xe1d040b0U, 0xe0004ff1U, /* Bits 7 and 4. */
      0xe1104001U, 0xe1304001U, 0xe1504001U, 0xe1704001U, /* Compare Rd. */
      0xe3504001U,
      0xe1a14001U, 0xe1e14001U, 0xe3a14001U, /* Move with Rn. */
      0xf1a04001U, /* Condition 1111. */
  };
  machine_stop stop;
  alu_vector vector = {0U, 1U, 0x40U, 1U, 0x0U, 0U, 0U};
  size_t index;
  for (index = 0U; index < sizeof(transfers) / sizeof(transfers[0]);
       index += 1U) {
    vector.word = transfers[index];
    build_alu_image(image, &vector);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 7U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                stop.cpu_address == 0x40U,
            "a data-processing write to R15 transfers control");
  }
  for (index = 0U; index < sizeof(refused) / sizeof(refused[0]); index += 1U) {
    unsigned number;
    int unchanged = 1;
    vector.word = refused[index];
    build_alu_image(image, &vector);
    load_fixture(instance, image);
    if (machine_advance(instance, 11U, NULL, NULL, &stop) !=
            MACHINE_STATUS_UNSUPPORTED ||
        stop.stage != MACHINE_STAGE_DECODE ||
        stop.cpu_address != ALU_WORD_ADDRESS) {
      (void)fprintf(stderr, "word %08x\n", (unsigned)refused[index]);
      REQUIRE(0, "a refused encoding stops at decode");
      continue;
    }
    for (number = 5U; number < 15U; number += 1U) {
      unchanged &= reg(instance, number) == 0U;
    }
    unchanged &= reg(instance, 0U) == 1U && reg(instance, 1U) == 0x40U &&
                 reg(instance, 2U) == 1U && reg(instance, 3U) == 0xd3U &&
                 reg(instance, 4U) == ALU_SENTINEL &&
                 reg(instance, 15U) == ALU_WORD_ADDRESS;
    REQUIRE(unchanged, "a refused encoding changes no register");
  }
}

/* r0, r1 and r3 hold the operands and r4 a sentinel. The flags are preset,
   the word runs and the flags are read back. */
static void test_multiply_results(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word;
    uint32_t r0;
    uint32_t r1;
    uint32_t r3;
    unsigned destination;
    uint32_t result;
    uint32_t flags_in;
    uint32_t flags_out;
  } rows[] = {
      /* MUL r4, r0, r1 keeps all four flags. */
      {0xe0040190U, 3U, 7U, 100U, 4U, 21U, 0U, 0U},
      {0xe0040190U, 0xffffffffU, 0xffffffffU, 0U, 4U, 1U, 0xf0000000U,
       0xf0000000U},
      {0xe0040190U, 0xffffffffU, 7U, 0U, 4U, 0xfffffff9U, 0x40000000U,
       0x40000000U},
      {0xe0040190U, 0x10000U, 0x10000U, 0U, 4U, 0U, 0x80000000U, 0x80000000U},
      /* MLA r4, r0, r1, r3 wraps and keeps the flags. */
      {0xe0243190U, 3U, 7U, 100U, 4U, 121U, 0xf0000000U, 0xf0000000U},
      {0xe0243190U, 0xffffffffU, 1U, 2U, 4U, 1U, 0U, 0U},
      /* MULS: N and Z follow the result, C and V stay as they were. */
      {0xe0140190U, 0xffffffffU, 7U, 0U, 4U, 0xfffffff9U, 0x70000000U,
       0xb0000000U},
      {0xe0140190U, 0xffffffffU, 7U, 0U, 4U, 0xfffffff9U, 0x40000000U,
       0x80000000U},
      {0xe0140190U, 0x10000U, 0x10000U, 0U, 4U, 0U, 0xb0000000U, 0x70000000U},
      {0xe0140190U, 0x10000U, 0x10000U, 0U, 4U, 0U, 0x80000000U, 0x40000000U},
      {0xe0140190U, 3U, 7U, 0U, 4U, 21U, 0xf0000000U, 0x30000000U},
      /* MLAS takes its flags from the sum. */
      {0xe0343190U, 3U, 7U, 0x80000000U, 4U, 0x80000015U, 0x70000000U,
       0xb0000000U},
      {0xe0343190U, 3U, 7U, 0x80000000U, 4U, 0x80000015U, 0x40000000U,
       0x80000000U},
      {0xe0343190U, 0xffffffffU, 1U, 1U, 4U, 0U, 0xb0000000U, 0x70000000U},
      {0xe0343190U, 0xffffffffU, 1U, 1U, 4U, 0U, 0x80000000U, 0x40000000U},
      /* Rd equal to Rs, Rd equal to Rn and Rm equal to Rs are legal. */
      {0xe0010190U, 3U, 7U, 0U, 1U, 21U, 0U, 0U},
      {0xe0233190U, 3U, 7U, 100U, 3U, 121U, 0U, 0U},
      {0xe0040090U, 9U, 7U, 0U, 4U, 81U, 0U, 0U},
      /* MUL ignores its Rn field, including 15. */
      {0xe0043190U, 3U, 7U, 100U, 4U, 21U, 0U, 0U},
      {0xe004f190U, 3U, 7U, 100U, 4U, 21U, 0U, 0U},
      /* A failed condition: MULEQ, MLASEQ and MULSNE. */
      {0x00040190U, 3U, 7U, 0U, 4U, 0x5aU, 0x30000000U, 0x30000000U},
      {0x00343190U, 3U, 7U, 100U, 4U, 0x5aU, 0x80000000U, 0x80000000U},
      {0x10140190U, 3U, 7U, 0U, 4U, 0x5aU, 0x40000000U, 0x40000000U},
  };
  size_t index;
  for (index = 0U; index < COUNT_OF(rows); index += 1U) {
    program code;
    uint32_t expected[5];
    unsigned number;
    int okay;
    start_program(&code, image);
    emit_load(&code, 0U, rows[index].r0);
    emit_load(&code, 1U, rows[index].r1);
    emit_load(&code, 3U, rows[index].r3);
    emit_mov(&code, 4U, 0x5aU);
    emit_load(&code, 5U, rows[index].flags_in);
    (void)emit(&code, UINT32_C(0xe128f005)); /* MSR CPSR_f, r5. */
    (void)emit(&code, rows[index].word);
    (void)emit(&code, UINT32_C(0xe10f6000)); /* MRS r6, CPSR. */
    load_fixture(instance, image);
    run_to(instance, code.at);
    expected[0] = rows[index].r0;
    expected[1] = rows[index].r1;
    expected[2] = 0U;
    expected[3] = rows[index].r3;
    expected[4] = 0x5aU;
    expected[rows[index].destination] = rows[index].result;
    okay = reg(instance, 6U) == (rows[index].flags_out | 0xd3U);
    for (number = 0U; number < 5U; number += 1U) {
      okay &= reg(instance, number) == expected[number];
    }
    if (!okay) {
      (void)fprintf(stderr, "multiply row %zu word %08x\n", index,
                    (unsigned)rows[index].word);
      REQUIRE(0, "a multiply gives its result and flags");
    }
  }
}

static void test_refused_multiplies(machine *instance, uint8_t *image) {
  static const uint32_t refused[] = {
      0xe0010291U, 0xe0110291U, /* Rd equal to Rm. */
      0xe00f0291U, 0xe01f0291U, /* Rd of 15. */
      0xe004029fU, 0xe014029fU, /* Rm of 15. */
      0xe0040f91U, 0xe0140f91U, /* Rs of 15. */
      0xe024f291U, 0xe034f291U, /* MLA with Rn of 15. */
      0xe0840291U, 0xe0940291U, /* Long multiply. */
      0xe0440291U, 0xe0540291U, /* Bit 22. */
      0xe1404091U,              /* Byte swap. */
      0xe00402b1U, 0xe00402d1U, 0xe00402f1U, /* Halfword spaces. */
  };
  size_t index;
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    program code;
    unsigned number;
    uint32_t address;
    start_program(&code, image);
    for (number = 0U; number < 15U; number += 1U) {
      emit_mov(&code, number, 0x21U + number);
    }
    address = emit(&code, refused[index]);
    load_fixture(instance, image);
    require_refused(instance, address, refused[index]);
  }
}

static void test_multiply(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_multiply_results(instance, image);
  test_refused_multiplies(instance, image);
  free(image);
  machine_destroy(instance);
}

/* Word SWP with Rn=r0, or r2 where the row says so. r1 holds the value to
   store and SWAP_OLD is at SWAP_AT before the swap. */
#define SWAP_AT UINT32_C(0x00200100)
#define SWAP_OLD UINT32_C(0x11223344)
#define SWAP_NEW UINT32_C(0xaabbccdd)

static void build_swap(program *code, uint8_t *image, uint32_t address,
                       uint32_t flags) {
  start_program(code, image);
  emit_load(code, 0U, SWAP_AT);
  emit_load(code, 1U, SWAP_OLD);
  (void)emit(code, UINT32_C(0xe5801000)); /* STR r1, [r0]. */
  emit_load(code, 0U, address);
  emit_load(code, 2U, address);
  emit_load(code, 1U, SWAP_NEW);
  emit_mov(code, 4U, 0x5aU);
  emit_load(code, 5U, flags);
  (void)emit(code, UINT32_C(0xe128f005)); /* MSR CPSR_f, r5. */
}

static void test_swap_results(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word;
    unsigned destination;
    uint32_t stored;
  } rows[] = {
      {0xe1004091U, 4U, SWAP_NEW}, /* Distinct registers. */
      {0xe1022091U, 2U, SWAP_NEW}, /* Rd is the base. */
      {0xe1001091U, 1U, SWAP_NEW}, /* Rd is the source. */
      {0xe1004090U, 4U, SWAP_AT},  /* Rm is the base. */
  };
  size_t index;
  for (index = 0U; index < COUNT_OF(rows); index += 1U) {
    program code;
    uint32_t expected[5];
    machine_stop stop;
    event_log log;
    unsigned number;
    int okay;
    build_swap(&code, image, SWAP_AT, 0xf0000000U);
    (void)emit(&code, rows[index].word);
    load_fixture(instance, image);
    run_to(instance, code.at - 4U);
    for (number = 0U; number < 5U; number += 1U) {
      expected[number] = reg(instance, number);
    }
    expected[rows[index].destination] = SWAP_OLD;
    (void)memset(&log, 0, sizeof(log));
    okay = machine_advance(instance, 1U, observe, &log, &stop) ==
               MACHINE_STATUS_BUDGET &&
           stop.cpu_address == code.at &&
           count_kind(&log, MACHINE_EVENT_READ) == 1U &&
           count_kind(&log, MACHINE_EVENT_WRITE) == 1U &&
           word_at(instance, SWAP_AT) == rows[index].stored;
    for (number = 0U; number < 5U; number += 1U) {
      okay &= reg(instance, number) == expected[number];
    }
    if (!okay) {
      (void)fprintf(stderr, "swap word %08x\n", (unsigned)rows[index].word);
      REQUIRE(0, "a word swap exchanges a register with memory");
    }
  }
}

static void test_refused_swaps(machine *instance, uint8_t *image) {
  static const uint32_t refused[] = {
      0xe1404091U,              /* Byte swap. */
      0xe100f091U,              /* Rd of 15. */
      0xe100409fU,              /* Rm of 15. */
      0xe10f4091U,              /* Rn of 15. */
      0xe1004191U,              /* Bits 11:8 set. */
      0xe1104091U, 0xe1204091U, /* Bits 20 and 21. */
  };
  static const struct {
    uint32_t address;
    machine_status status;
    machine_stage stage;
  } failed[] = {
      {0x00700000U, MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {SWAP_AT + 2U, MACHINE_STATUS_DATA_UNALIGNED, MACHINE_STAGE_DATA_READ},
      {0x03000000U, MACHINE_STATUS_READ_ONLY, MACHINE_STAGE_DATA_WRITE},
      /* The assumed zero word reads but takes no write. */
      {0x0340c000U, MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
  };
  program code;
  machine_stop stop;
  event_log log;
  size_t index;
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    build_swap(&code, image, SWAP_AT, 0U);
    (void)emit(&code, refused[index]);
    load_fixture(instance, image);
    require_refused(instance, code.at - 4U, refused[index]);
    REQUIRE(word_at(instance, SWAP_AT) == SWAP_OLD,
            "a refused swap word stores nothing");
  }
  for (index = 0U; index < COUNT_OF(failed); index += 1U) {
    build_swap(&code, image, failed[index].address, 0U);
    (void)emit(&code, UINT32_C(0xe1004091));
    load_fixture(instance, image);
    run_to(instance, code.at - 4U);
    if (machine_advance(instance, 1U, NULL, NULL, &stop) !=
            failed[index].status ||
        stop.stage != failed[index].stage || reg(instance, 4U) != 0x5aU ||
        reg(instance, 15U) != code.at - 4U ||
        word_at(instance, SWAP_AT) != SWAP_OLD) {
      (void)fprintf(stderr, "swap address %08x\n",
                    (unsigned)failed[index].address);
      REQUIRE(0, "a failed swap has its typed stop and changes nothing");
    }
  }
  build_swap(&code, image, SWAP_AT, 0U);
  (void)emit(&code, UINT32_C(0x01004091)); /* SWPEQ with Z clear. */
  load_fixture(instance, image);
  run_to(instance, code.at - 4U);
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, 1U, observe, &log, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              count_kind(&log, MACHINE_EVENT_READ) == 0U &&
              count_kind(&log, MACHINE_EVENT_WRITE) == 0U &&
              reg(instance, 4U) == 0x5aU &&
              word_at(instance, SWAP_AT) == SWAP_OLD,
          "a skipped swap touches no bus");
}

static void test_swap(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_swap_results(instance, image);
  test_refused_swaps(instance, image);
  free(image);
  machine_destroy(instance);
}

static void test_data_processing(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_opcode_forms(instance, image);
  test_shifter_rows(instance, image);
  test_arithmetic_sweep(instance, image);
  test_signed_branches(instance, image);
  test_pc_writes_and_refusals(instance, image);
  free(image);
  machine_destroy(instance);
}

/* One transfer word under test with Rn=r0, Rm=r1 and Rd=r2. It sits at
   0x14 after the operand loads and the flag write. */
#define XFER_WORD_ADDRESS UINT32_C(0x14)
#define XFER_TABLE UINT32_C(0x03000200)
#define XFER_SCRATCH UINT32_C(0x00200100)
#define XFER_DATA UINT32_C(0xaabbccdd)

static void build_transfer_image(uint8_t *image, uint32_t word, uint32_t base,
                                 uint32_t index, uint32_t flags) {
  static const uint32_t program[] = {
      UINT32_C(0xe59f0078), /* 0x00 LDR r0, [0x80]. */
      UINT32_C(0xe59f1078), /* 0x04 LDR r1, [0x84]. */
      UINT32_C(0xe59f2078), /* 0x08 LDR r2, [0x88]. */
      UINT32_C(0xe59f3078), /* 0x0c LDR r3, [0x8c]. */
      UINT32_C(0xe129f003), /* 0x10 MSR CPSR, r3. */
      UINT32_C(0x00000000), /* 0x14 word under test. */
      UINT32_C(0x43a08001), /* 0x18 MOVMI r8, #1. */
      UINT32_C(0x03a09001), /* 0x1c MOVEQ r9, #1. */
      UINT32_C(0x23a0a001), /* 0x20 MOVCS r10, #1. */
      UINT32_C(0x63a0b001), /* 0x24 MOVVS r11, #1. */
  };
  size_t offset;
  for (offset = 0U; offset < sizeof(program) / sizeof(program[0]);
       offset += 1U) {
    put_be32(image, offset * 4U, program[offset]);
  }
  put_be32(image, XFER_WORD_ADDRESS, word);
  put_be32(image, 0x80U, base);
  put_be32(image, 0x84U, index);
  put_be32(image, 0x88U, XFER_DATA);
  put_be32(image, 0x8cU, (flags << 28U) | UINT32_C(0xd3));
  put_be32(image, 0x1f8U, UINT32_C(0x0f1e2d3c));
  put_be32(image, 0x1fcU, UINT32_C(0x55667788));
  put_be32(image, 0x200U, UINT32_C(0x11223344));
  put_be32(image, 0x204U, UINT32_C(0x99aabbcc));
  put_be32(image, 0x208U, UINT32_C(0xddeeff00));
  put_be32(image, 0x20cU, UINT32_C(0x00000040));
}

static uint32_t flag_markers(const machine *instance) {
  return (reg(instance, 8U) << 3U) | (reg(instance, 9U) << 2U) |
         (reg(instance, 10U) << 1U) | reg(instance, 11U);
}

static void test_loads(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word;
    uint32_t base;
    uint32_t index;
    uint32_t flags;
    uint32_t address;
    uint32_t value;
    uint32_t base_after;
  } rows[] = {
      /* 12-bit immediate offsets. */
      {0xe5902004U, XFER_TABLE, 0U, 0xaU, 0x03000204U, 0x99aabbccU,
       XFER_TABLE},
      {0xe5102004U, XFER_TABLE, 0U, 0x5U, 0x030001fcU, 0x55667788U,
       XFER_TABLE},
      {0xe5b02004U, XFER_TABLE, 0U, 0U, 0x03000204U, 0x99aabbccU, 0x03000204U},
      {0xe5302004U, XFER_TABLE, 0U, 0U, 0x030001fcU, 0x55667788U, 0x030001fcU},
      {0xe4902004U, XFER_TABLE, 0U, 0U, XFER_TABLE, 0x11223344U, 0x03000204U},
      {0xe4102004U, XFER_TABLE, 0U, 0U, XFER_TABLE, 0x11223344U, 0x030001fcU},
      /* Register offsets. */
      {0xe7902001U, XFER_TABLE, 8U, 0U, 0x03000208U, 0xddeeff00U, XFER_TABLE},
      {0xe7102001U, XFER_TABLE, 8U, 0U, 0x030001f8U, 0x0f1e2d3cU, XFER_TABLE},
      {0xe7b02001U, XFER_TABLE, 8U, 0U, 0x03000208U, 0xddeeff00U, 0x03000208U},
      {0xe7302001U, XFER_TABLE, 8U, 0U, 0x030001f8U, 0x0f1e2d3cU, 0x030001f8U},
      {0xe6902001U, XFER_TABLE, 8U, 0U, XFER_TABLE, 0x11223344U, 0x03000208U},
      {0xe6102001U, XFER_TABLE, 8U, 0U, XFER_TABLE, 0x11223344U, 0x030001f8U},
      /* Offsets shifted by an immediate. */
      {0xe7902101U, XFER_TABLE, 2U, 0U, 0x03000208U, 0xddeeff00U, XFER_TABLE},
      {0xe79020a1U, XFER_TABLE, 8U, 0U, 0x03000204U, 0x99aabbccU, XFER_TABLE},
      {0xe7902021U, XFER_TABLE, 0xffffffffU, 0U, XFER_TABLE, 0x11223344U,
       XFER_TABLE},
      {0xe7902141U, XFER_TABLE, 0xfffffff0U, 0U, 0x030001fcU, 0x55667788U,
       XFER_TABLE},
      {0xe7d02041U, XFER_TABLE, 0x80000000U, 0U, 0x030001ffU, 0x88U,
       XFER_TABLE},
      {0xe7902261U, XFER_TABLE, 0x80U, 0U, 0x03000208U, 0xddeeff00U,
       XFER_TABLE},
      {0xe7902061U, XFER_TABLE, 8U, 0U, 0x03000204U, 0x99aabbccU, XFER_TABLE},
      {0xe7102061U, 0x83000200U, 8U, 0x2U, 0x030001fcU, 0x55667788U,
       0x83000200U},
      /* Byte lanes, most significant first. */
      {0xe5d02000U, XFER_TABLE, 0U, 0U, 0x03000200U, 0x11U, XFER_TABLE},
      {0xe5d02001U, XFER_TABLE, 0U, 0U, 0x03000201U, 0x22U, XFER_TABLE},
      {0xe5d02002U, XFER_TABLE, 0U, 0U, 0x03000202U, 0x33U, XFER_TABLE},
      {0xe5d02003U, XFER_TABLE, 0U, 0U, 0x03000203U, 0x44U, XFER_TABLE},
      {0xe4d02001U, XFER_TABLE, 0U, 0U, XFER_TABLE, 0x11U, 0x03000201U},
      /* R15 base reads the instruction address plus eight. */
      {0xe51f2014U, 0U, 0U, 0U, 0x00000008U, 0xe59f2078U, 0U},
      {0xe79f2001U, 0U, 0x030001e4U, 0U, 0x03000200U, 0x11223344U, 0U},
  };
  machine_stop stop;
  event_log log;
  size_t index;
  for (index = 0U; index < sizeof(rows) / sizeof(rows[0]); index += 1U) {
    const machine_event *read;
    build_transfer_image(image, rows[index].word, rows[index].base,
                         rows[index].index, rows[index].flags);
    load_fixture(instance, image);
    (void)memset(&log, 0, sizeof(log));
    if (machine_advance(instance, 10U, observe, &log, &stop) !=
        MACHINE_STATUS_BUDGET) {
      (void)fprintf(stderr, "load %zu word %08x\n", index,
                    (unsigned)rows[index].word);
      REQUIRE(0, "load form executes");
      continue;
    }
    read = find_event(&log, MACHINE_EVENT_READ, 4U);
    if (read == NULL || read->address != rows[index].address ||
        reg(instance, 2U) != rows[index].value ||
        reg(instance, 0U) != rows[index].base_after ||
        flag_markers(instance) != rows[index].flags) {
      (void)fprintf(stderr, "load %zu word %08x\n", index,
                    (unsigned)rows[index].word);
      REQUIRE(0, "load address, value, base and flags");
    }
  }
}

static void test_stores(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word;
    uint32_t index;
    uint32_t address; /* Word holding the stored bytes. */
    uint32_t value;
    uint32_t base_after;
  } rows[] = {
      {0xe5802004U, 0U, 0x00200104U, XFER_DATA, XFER_SCRATCH},
      {0xe5002004U, 0U, 0x002000fcU, XFER_DATA, XFER_SCRATCH},
      {0xe5a02004U, 0U, 0x00200104U, XFER_DATA, 0x00200104U},
      {0xe5202004U, 0U, 0x002000fcU, XFER_DATA, 0x002000fcU},
      {0xe4802004U, 0U, XFER_SCRATCH, XFER_DATA, 0x00200104U},
      {0xe4002004U, 0U, XFER_SCRATCH, XFER_DATA, 0x002000fcU},
      {0xe7802101U, 2U, 0x00200108U, XFER_DATA, XFER_SCRATCH},
      {0xe6002001U, 8U, XFER_SCRATCH, XFER_DATA, 0x002000f8U},
      {0xe5c02001U, 0U, XFER_SCRATCH, 0x00dd0000U, XFER_SCRATCH},
      {0xe4c02001U, 0U, XFER_SCRATCH, 0xdd000000U, 0x00200101U},
      /* STR of R15 stores the instruction address plus twelve. */
      {0xe580f000U, 0U, XFER_SCRATCH, 0x20U, XFER_SCRATCH},
  };
  machine_stop stop;
  size_t index;
  for (index = 0U; index < sizeof(rows) / sizeof(rows[0]); index += 1U) {
    build_transfer_image(image, rows[index].word, XFER_SCRATCH,
                         rows[index].index, 0xbU);
    load_fixture(instance, image);
    if (machine_advance(instance, 10U, NULL, NULL, &stop) !=
            MACHINE_STATUS_BUDGET ||
        word_at(instance, rows[index].address) != rows[index].value ||
        reg(instance, 0U) != rows[index].base_after ||
        reg(instance, 2U) != XFER_DATA || flag_markers(instance) != 0xbU) {
      (void)fprintf(stderr, "store %zu word %08x\n", index,
                    (unsigned)rows[index].word);
      REQUIRE(0, "store bytes, base and flags");
    }
  }
}

static void test_transfer_control_and_remap(machine *instance,
                                            uint8_t *image) {
  static const uint32_t remapping[] = {
      0xe5a02004U, /* STR r2, [r0, #4]! */
      0xe4c02001U, /* STRB r2, [r0], #1 */
  };
  static const uint32_t after[] = {0x104U, 0x101U};
  machine_stop stop;
  event_log log;
  size_t index;

  build_transfer_image(image, UINT32_C(0xe590f000), 0x0300020cU, 0U, 0U);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 6U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == 0x40U,
          "LDR to R15 transfers control");
  build_transfer_image(image, UINT32_C(0xe490f004), 0x0300020cU, 0U, 0U);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 6U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == 0x40U && reg(instance, 0U) == 0x03000210U,
          "a post-indexed LDR to R15 also updates the base");

  for (index = 0U; index < 2U; index += 1U) {
    build_transfer_image(image, remapping[index], 0x100U, 0U, 0U);
    load_fixture(instance, image);
    (void)memset(&log, 0, sizeof(log));
    REQUIRE(machine_advance(instance, 6U, observe, &log, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                reg(instance, 0U) == after[index] &&
                count_kind(&log, MACHINE_EVENT_MAPPING) == 1U &&
                machine_current_mapping(instance) == MACHINE_MAPPING_LOW_DRAM,
            "a writeback store that remaps still updates the base");
  }
}

static void test_failed_and_skipped_transfers(machine *instance,
                                              uint8_t *image) {
  static const struct {
    uint32_t word;
    uint32_t base;
    machine_status status;
    machine_stage stage;
  } failed[] = {
      {0xe4902004U, 0x00700000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {0xe4d02001U, 0x00700000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {0xe490f004U, 0x00700000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {0xe5b02001U, XFER_TABLE, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_READ},
      {0xe4802004U, 0x00200102U, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_WRITE},
      {0xe5a02004U, XFER_TABLE, MACHINE_STATUS_READ_ONLY,
       MACHINE_STAGE_DATA_WRITE},
      {0xe4802004U, 0x00700000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {0xe4c02001U, 0x00700000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
  };
  static const uint32_t skipped[] = {0x14902004U, 0x14802004U, 0x15b02004U,
                                     0x14c02001U};
  machine_stop stop;
  event_log log;
  size_t index;
  for (index = 0U; index < sizeof(failed) / sizeof(failed[0]); index += 1U) {
    build_transfer_image(image, failed[index].word, failed[index].base, 0U, 0U);
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 6U, NULL, NULL, &stop) ==
                    failed[index].status &&
                stop.stage == failed[index].stage &&
                stop.cpu_address == XFER_WORD_ADDRESS,
            "a failed access has its typed stop");
    REQUIRE(reg(instance, 0U) == failed[index].base &&
                reg(instance, 2U) == XFER_DATA &&
                reg(instance, 15U) == XFER_WORD_ADDRESS,
            "a failed access changes no register");
  }
  for (index = 0U; index < sizeof(skipped) / sizeof(skipped[0]); index += 1U) {
    build_transfer_image(image, skipped[index], XFER_SCRATCH, 0U, 0x4U);
    load_fixture(instance, image);
    (void)memset(&log, 0, sizeof(log));
    REQUIRE(machine_advance(instance, 6U, observe, &log, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                count_kind(&log, MACHINE_EVENT_READ) == 4U &&
                count_kind(&log, MACHINE_EVENT_WRITE) == 0U &&
                reg(instance, 0U) == XFER_SCRATCH &&
                reg(instance, 2U) == XFER_DATA,
            "a skipped transfer touches no bus");
  }
}

static void test_refused_transfers(machine *instance, uint8_t *image) {
  static const uint32_t refused[] = {
      0xe7902011U,                           /* Register offset, bit 4. */
      0xe5bf2004U, 0xe49f2004U,              /* Writeback to R15. */
      0xe5b00004U, 0xe4900004U, 0xe5a00004U, /* Writeback with Rn as Rd. */
      0xe4800004U,
      0xe790200fU,                           /* Rm of R15. */
      0xe7b02000U, 0xe6902000U,              /* Rm as Rn with writeback. */
      0xe4b02004U, 0xe4a02004U,              /* Post-indexed with W. */
      0xe5d0f000U, 0xe5c0f000U,              /* Byte transfer of R15. */
  };
  machine_stop stop;
  event_log log;
  size_t index;
  for (index = 0U; index < sizeof(refused) / sizeof(refused[0]); index += 1U) {
    build_transfer_image(image, refused[index], XFER_SCRATCH, 4U, 0U);
    load_fixture(instance, image);
    (void)memset(&log, 0, sizeof(log));
    if (machine_advance(instance, 6U, observe, &log, &stop) !=
            MACHINE_STATUS_UNSUPPORTED ||
        stop.stage != MACHINE_STAGE_DECODE ||
        count_kind(&log, MACHINE_EVENT_WRITE) != 0U ||
        count_kind(&log, MACHINE_EVENT_READ) != 4U ||
        reg(instance, 0U) != XFER_SCRATCH || reg(instance, 2U) != XFER_DATA ||
        reg(instance, 15U) != XFER_WORD_ADDRESS) {
      (void)fprintf(stderr, "word %08x\n", (unsigned)refused[index]);
      REQUIRE(0, "a refused transfer stops at decode without effect");
    }
  }
}

static void test_single_transfer(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_loads(instance, image);
  test_stores(instance, image);
  test_transfer_control_and_remap(instance, image);
  test_failed_and_skipped_transfers(instance, image);
  test_refused_transfers(instance, image);
  free(image);
  machine_destroy(instance);
}

/* Authored copy guest: remap, block-copy four words from ROM to address zero
   and jump there. The DRAM program marks r6 and then stores to MCTL. */
typedef enum dram_variant {
  DRAM_ENTRY = 0,
  DRAM_STAY,
  DRAM_NO_COPY
} dram_variant;

static const uint32_t dram_program[4] = {
    UINT32_C(0xe3a0605a), /* MOV r6, #0x5a. */
    UINT32_C(0xe3a07633), /* MOV r7, #0x03300000. */
    UINT32_C(0xe5876008), /* STR r6, [r7, #8]. */
    UINT32_C(0xe1a00000), /* MOV r0, r0. */
};

static void build_dram_image(uint8_t *image, dram_variant variant) {
  static const uint32_t program[] = {
      UINT32_C(0xe3a00000), /* 0x10 MOV r0, #0. */
      UINT32_C(0xe5800000), /* 0x14 STR r0, [r0]. */
      UINT32_C(0xe3a01403), /* 0x18 MOV r1, #0x03000000. */
      UINT32_C(0xe2811080), /* 0x1c ADD r1, r1, #0x80. */
      UINT32_C(0xe8b1003c), /* 0x20 LDMIA r1!, {r2-r5}. */
      UINT32_C(0xe8a0003c), /* 0x24 STMIA r0!, {r2-r5}. */
      UINT32_C(0xe3a0f000), /* 0x28 MOV pc, #0. */
      UINT32_C(0x00000000), /* 0x2c unused. */
      UINT32_C(0xee000000), /* 0x30 Stop. */
  };
  size_t index;
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000010));
  for (index = 0U; index < sizeof(program) / sizeof(program[0]); index += 1U) {
    put_be32(image, 0x10U + index * 4U, program[index]);
  }
  if (variant == DRAM_STAY) {
    put_be32(image, 0x28U, UINT32_C(0xea000000)); /* B to the stop word. */
  }
  if (variant == DRAM_NO_COPY) {
    put_be32(image, 0x24U, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
  }
  for (index = 0U; index < 4U; index += 1U) {
    put_be32(image, 0x80U + index * 4U, dram_program[index]);
  }
}

static int export_dram_fixture(const char *path, dram_variant variant) {
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_dram_image(image, variant);
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

/* With both DRAM sets empty, address zero is VRAM after the remap. This guest
   stores a stop word there and jumps to it. */
static int export_vram_entry_fixture(const char *path) {
  static const uint32_t program[] = {
      UINT32_C(0xe3a08633), /* 0x10 MOV r8, #0x03300000. */
      UINT32_C(0xe3a01001), /* 0x14 MOV r1, #1. */
      UINT32_C(0xe5881004), /* 0x18 STR r1, [r8, #4]. */
      UINT32_C(0xe3a00000), /* 0x1c MOV r0, #0. */
      UINT32_C(0xe5800000), /* 0x20 STR r0, [r0]. */
      UINT32_C(0xe3a024ee), /* 0x24 MOV r2, #0xee000000. */
      UINT32_C(0xe5802000), /* 0x28 STR r2, [r0]. */
      UINT32_C(0xe3a0f000), /* 0x2c MOV pc, #0. */
  };
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  size_t index;
  int okay;
  if (image == NULL) {
    return 0;
  }
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000010));
  for (index = 0U; index < sizeof(program) / sizeof(program[0]); index += 1U) {
    put_be32(image, 0x10U + index * 4U, program[index]);
  }
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

static void test_dram_entry_guest(void) {
  machine *instance;
  uint8_t *image;
  machine_stop stop;
  event_log log;
  const machine_event *fault;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  build_dram_image(image, DRAM_ENTRY);
  load_fixture(instance, image);
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, 32U, observe, &log, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE && stop.tick == 10U &&
              stop.cpu_address == UINT32_C(0x00000008),
          "the copy guest runs in DRAM up to its device store");
  REQUIRE(reg(instance, 6U) == UINT32_C(0x5a) &&
              reg(instance, 0U) == UINT32_C(0x10) &&
              reg(instance, 1U) == UINT32_C(0x03000090),
          "the copy guest sets its marker and both bases are written back");
  REQUIRE(word_at(instance, 0U) == dram_program[0] &&
              word_at(instance, 4U) == dram_program[1] &&
              word_at(instance, 8U) == dram_program[2] &&
              word_at(instance, 12U) == dram_program[3],
          "the block copy places the program at address zero");
  fault = find_event(&log, MACHINE_EVENT_WRITE,
                     count_kind(&log, MACHINE_EVENT_WRITE) - 1U);
  REQUIRE(fault != NULL && fault->address == UINT32_C(0x03300008) &&
              fault->bus_status == MACHINE_BUS_UNMAPPED,
          "the final store reports the device address");
  fault = find_event(&log, MACHINE_EVENT_FETCH, 0U);
  REQUIRE(fault != NULL && !fault->fetch_from_dram,
          "a ROM fetch of address zero is not from DRAM");
  fault = find_event(&log, MACHINE_EVENT_FETCH,
                     count_kind(&log, MACHINE_EVENT_FETCH) - 1U);
  REQUIRE(fault != NULL && fault->address == UINT32_C(0x00000008) &&
              fault->fetch_from_dram,
          "a fetch of the copied program is from DRAM");

  build_dram_image(image, DRAM_STAY);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 32U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.tick == 8U && stop.cpu_address == UINT32_C(0x03000030) &&
              reg(instance, 6U) == 0U,
          "the negative guest stays in ROM and never runs the copy");

  build_dram_image(image, DRAM_NO_COPY);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 32U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              reg(instance, 6U) == 0U &&
              word_at(instance, 0U) !=
                  word_at(instance, UINT32_C(0x03000080)),
          "an omitted copy leaves no marker and no program in DRAM");
  free(image);
  machine_destroy(instance);
}

/* Loads r0 to r14 from the literal table at 0x100, then runs the words under
   test from 0x3c. ROM words at 0x1e0 to 0x21c hold a distinct pattern. */
#define BLOCK_CODE UINT32_C(0x3c)
#define BLOCK_SETUP 15U

static uint32_t block_pattern(uint32_t offset) {
  return UINT32_C(0x11110000) + offset;
}

static void build_block_image(uint8_t *image, const uint32_t init[15],
                              const uint32_t *code, size_t count) {
  uint32_t offset;
  size_t index;
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  for (index = 0U; index < 15U; index += 1U) {
    put_be32(image, index * 4U,
             UINT32_C(0xe59f00f8) | ((uint32_t)index << 12U));
    put_be32(image, 0x100U + index * 4U, init[index]);
  }
  for (index = 0U; index < count; index += 1U) {
    put_be32(image, BLOCK_CODE + index * 4U, code[index]);
  }
  for (offset = 0x1e0U; offset <= 0x21cU; offset += 4U) {
    put_be32(image, offset, block_pattern(offset));
  }
}

static machine_status run_block(machine *instance, uint8_t *image,
                                const uint32_t init[15], const uint32_t *code,
                                size_t count, event_log *log,
                                machine_stop *stop) {
  build_block_image(image, init, code, count);
  load_fixture(instance, image);
  if (log != NULL) {
    (void)memset(log, 0, sizeof(*log));
  }
  return machine_advance(instance, BLOCK_SETUP + count,
                         log != NULL ? observe : NULL, log, stop);
}

static void test_block_modes(machine *instance, uint8_t *image) {
  /* Lowest address and written-back base relative to the original base, for
     DA, IA, DB and IB in P:U order 00, 01, 10, 11 with three registers. */
  static const struct {
    int32_t lowest;
    int32_t after;
  } modes[4] = {{-8, -12}, {0, 12}, {-12, -12}, {4, 12}};
  static const unsigned listed[3] = {2U, 4U, 7U};
  uint32_t mode;
  uint32_t writeback;
  uint32_t load;
  for (mode = 0U; mode < 4U; mode += 1U) {
    for (writeback = 0U; writeback < 2U; writeback += 1U) {
      for (load = 0U; load < 2U; load += 1U) {
        uint32_t init[15] = {0};
        uint32_t word = UINT32_C(0xe8000094) | (mode << 23U) |
                        (writeback << 21U) | (load << 20U);
        uint32_t base =
            load != 0U ? UINT32_C(0x03000204) : UINT32_C(0x00200104);
        uint32_t lowest = base + (uint32_t)modes[mode].lowest;
        uint32_t after =
            writeback != 0U ? base + (uint32_t)modes[mode].after : base;
        machine_stop stop;
        int okay;
        size_t index;
        init[0] = base;
        init[2] = 0xa2U;
        init[4] = 0xa4U;
        init[7] = 0xa7U;
        okay = run_block(instance, image, init, &word, 1U, NULL, &stop) ==
                   MACHINE_STATUS_BUDGET &&
               reg(instance, 0U) == after &&
               reg(instance, 15U) == BLOCK_CODE + 4U;
        for (index = 0U; index < 3U; index += 1U) {
          uint32_t address = lowest + (uint32_t)index * 4U;
          if (load != 0U) {
            okay &= reg(instance, listed[index]) ==
                    block_pattern(address - MACHINE_ROM_BASE);
          } else {
            okay &= word_at(instance, address) == init[listed[index]];
          }
        }
        if (load == 0U) {
          okay &= word_at(instance, lowest - 4U) == 0U &&
                  word_at(instance, lowest + 12U) == 0U;
        }
        if (!okay) {
          (void)fprintf(stderr, "block word %08x\n", (unsigned)word);
          REQUIRE(0, "block addressing mode, order and writeback");
        }
      }
    }
  }
}

static void test_block_forms(machine *instance, uint8_t *image) {
  static const unsigned nine[9] = {1U, 2U, 3U, 4U, 5U, 9U, 10U, 11U, 12U};
  static const uint32_t round_trip[] = {
      0xe8a01e3eU, /* STMIA r0!, {r1-r5, r9-r12}. */
      0xe3a01000U, 0xe3a05000U, 0xe3a0a000U, 0xe3a0b000U, 0xe3a0c000U,
      0xe9301e3eU, /* LDMDB r0!, {r1-r5, r9-r12}. */
  };
  uint32_t init[15] = {0};
  uint32_t word;
  machine_stop stop;
  event_log log;
  size_t index;
  int okay;

  init[0] = 0x00200100U;
  for (index = 0U; index < 9U; index += 1U) {
    init[nine[index]] = 0xc0de0000U + nine[index];
  }
  okay = run_block(instance, image, init, round_trip, 7U, NULL, &stop) ==
             MACHINE_STATUS_BUDGET &&
         reg(instance, 0U) == 0x00200100U;
  for (index = 0U; index < 9U; index += 1U) {
    okay &= reg(instance, nine[index]) == init[nine[index]] &&
            word_at(instance, 0x00200100U + (uint32_t)index * 4U) ==
                init[nine[index]];
  }
  REQUIRE(okay, "a nine-register STMIA and LDMDB round trip restores r1-r12");

  (void)memset(init, 0, sizeof(init));
  init[0] = 0x03000200U;
  word = 0xe8900003U; /* LDMIA r0, {r0, r1}. */
  REQUIRE(run_block(instance, image, init, &word, 1U, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              reg(instance, 0U) == block_pattern(0x200U) &&
              reg(instance, 1U) == block_pattern(0x204U),
          "a loaded base without writeback takes the memory value");
  init[0] = 0x00200100U;
  init[1] = 0x55U;
  word = 0xe8800003U; /* STMIA r0, {r0, r1}. */
  REQUIRE(run_block(instance, image, init, &word, 1U, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x00200100U) == 0x00200100U &&
              word_at(instance, 0x00200104U) == 0x55U,
          "a stored base without writeback writes the original base");

  init[0] = 0x03000204U;
  word = 0xe8908002U; /* LDMIA r0, {r1, pc}. */
  REQUIRE(run_block(instance, image, init, &word, 1U, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              reg(instance, 1U) == block_pattern(0x204U) &&
              stop.cpu_address == block_pattern(0x208U),
          "R15 in a load list sets the program counter");
  init[0] = 0x00200100U;
  word = 0xe8808000U; /* STMIA r0, {pc}. */
  REQUIRE(run_block(instance, image, init, &word, 1U, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x00200100U) == BLOCK_CODE + 12U,
          "a stored R15 is the instruction address plus twelve");

  for (index = 0U; index < 2U; index += 1U) {
    word = index == 0U ? 0x08b00006U : 0x08a00006U; /* EQ, Z clear. */
    REQUIRE(run_block(instance, image, init, &word, 1U, &log, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                count_kind(&log, MACHINE_EVENT_READ) == BLOCK_SETUP &&
                count_kind(&log, MACHINE_EVENT_WRITE) == 0U &&
                reg(instance, 0U) == 0x00200100U && reg(instance, 1U) == 0x55U,
            "a failed block condition does no bus work");
  }
}

/* Where the user bank loads read their words. */
#define BANK_DATA UINT32_C(0x00000a00)

/* A value of its own for every register and every loading mode. */
static uint32_t bank_word(size_t slot, unsigned number) {
  return UINT32_C(0xa5000000) | ((uint32_t)(slot + 1U) << 8U) | number;
}

/* Every privileged mode still holds what emit_seed gave it. r8 to r12 are the
   loaded words wherever the loading mode shares them with user mode. */
static int privileged_kept(const machine *instance, size_t mode, size_t slot,
                           uint32_t link) {
  int okay =
      reg(instance, 13U) == 0x10U + (uint32_t)mode &&
      reg(instance, 14U) == (mode == slot ? link : 0x20U + (uint32_t)mode);
  unsigned number;
  for (number = 8U; number <= 12U; number += 1U) {
    okay &= reg(instance, number) ==
            (mode == FIQ_SLOT ? 0x40U + number : bank_word(slot, number));
  }
  return okay;
}

/* From each privileged mode: load r0 to r14 of the user bank, return into user
   mode and read them there. */
static void test_user_bank_load_modes(machine *instance, uint8_t *image) {
  size_t slot;
  for (slot = 0U; slot < PRIVILEGED_MODES; slot += 1U) {
    program code;
    uint32_t visits[PRIVILEGED_MODES];
    uint32_t link;
    uint32_t target;
    size_t mode;
    unsigned number;
    int okay;

    start_program(&code, image);
    emit_seed(&code);
    emit_mode(&code, privileged[slot]);
    emit_load(&code, 1U, 0xa0000010U);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    link = code.pool; /* The return target, filled in below. */
    emit_load(&code, 14U, 0U);
    emit_load(&code, 2U, BANK_DATA);
    (void)emit(&code, UINT32_C(0xe8d27fff)); /* LDMIA r2, {r0-r14}^. */
    (void)emit(&code, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
    for (mode = 0U; mode < PRIVILEGED_MODES; mode += 1U) {
      emit_mode(&code, privileged[mode]);
      visits[mode] = code.at;
    }
    emit_mode(&code, privileged[slot]);
    (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
    target = code.at;
    (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
    put_be32(image, link, target);
    for (number = 0U; number < 15U; number += 1U) {
      put_be32(image, BANK_DATA + number * 4U, bank_word(slot, number));
    }
    load_fixture(instance, image);

    for (mode = 0U; mode < PRIVILEGED_MODES; mode += 1U) {
      run_to(instance, visits[mode]);
      REQUIRE(privileged_kept(instance, mode, slot, target),
              "a user bank load leaves every privileged register");
    }
    run_to(instance, visits[PRIVILEGED_MODES - 1U] + 4U);
    {
      machine_stop stop;
      REQUIRE(machine_advance(instance, 1U, NULL, NULL, &stop) ==
                      MACHINE_STATUS_BUDGET &&
                  stop.cpu_address == target,
              "the return reaches its target");
    }
    okay = 1;
    for (number = 0U; number < 15U; number += 1U) {
      okay &= reg(instance, number) == bank_word(slot, number);
    }
    REQUIRE(okay, "user mode reads the loaded user registers");
    run_to(instance, target + 4U);
    REQUIRE(reg(instance, 0U) == 0xa0000010U,
            "user mode reads the returned status");
  }
}

/* The four addressing forms, with the base outside and inside the list. */
static void test_user_bank_load_forms(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word; /* With an empty list. */
    int32_t first; /* The lowest word of a two register and of a three */
    int32_t wide;  /* register transfer, from the base. */
  } forms[] = {
      {0xe8d20000U, 0, 0},    /* IA. */
      {0xe9d20000U, 4, 4},    /* IB. */
      {0xe8520000U, -4, -8},  /* DA. */
      {0xe9520000U, -8, -12}, /* DB. */
  };
  const uint32_t base = BANK_DATA + 0x20U;
  size_t index;
  unsigned listed;
  for (index = 0U; index < COUNT_OF(forms); index += 1U) {
    for (listed = 0U; listed < 2U; listed += 1U) {
      program code;
      uint32_t link;
      uint32_t target;
      uint32_t lowest =
          base + (uint32_t)(listed != 0U ? forms[index].wide
                                         : forms[index].first);
      uint32_t word;
      int okay;

      start_program(&code, image);
      emit_mov(&code, 13U, 0x55U);
      emit_load(&code, 1U, 0x10U);
      (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
      link = code.pool;
      emit_load(&code, 14U, 0U);
      emit_load(&code, 2U, base);
      /* {r3, r13} or {r2, r3, r13}. */
      (void)emit(&code, forms[index].word | (listed != 0U ? 0x200cU : 0x2008U));
      (void)emit(&code, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
      (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
      target = code.at;
      put_be32(image, link, target);
      for (word = 0U; word < 16U; word += 1U) {
        put_be32(image, BANK_DATA + word * 4U, 0xb0000000U + word * 4U);
      }
      load_fixture(instance, image);
      run_to(instance, target - 4U);
      okay = reg(instance, 13U) == 0x55U;
      {
        machine_stop stop;
        okay &= machine_advance(instance, 1U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                stop.cpu_address == target;
      }
      word = 0xb0000000U + (lowest - BANK_DATA);
      if (listed != 0U) {
        okay &= reg(instance, 2U) == word;
        word += 4U;
      } else {
        okay &= reg(instance, 2U) == base;
      }
      okay &= reg(instance, 3U) == word && reg(instance, 13U) == word + 4U;
      if (!okay) {
        (void)fprintf(stderr, "form %u listed %u\n", (unsigned)index, listed);
        REQUIRE(0, "each addressing form loads the user bank");
      }
    }
  }
}

/* User mode has no S-bit load, and a failed read commits nothing. */
static void test_user_bank_load_stops(machine *instance, uint8_t *image) {
  program code;
  uint32_t address;
  event_log log;
  machine_stop stop;
  uint32_t before[16];
  unsigned index;
  int okay;

  start_program(&code, image);
  emit_load(&code, 2U, BANK_DATA);
  emit_mode(&code, 0xd0U);
  address = emit(&code, UINT32_C(0xe8d20018)); /* LDMIA r2, {r3, r4}^. */
  put_be32(image, BANK_DATA, 1U);
  put_be32(image, BANK_DATA + 4U, 2U);
  load_fixture(instance, image);
  require_refused(instance, address, 0xe8d20018U);
  load_fixture(instance, image);
  run_to(instance, address);
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, 1U, observe, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              count_kind(&log, MACHINE_EVENT_READ) == 0U &&
              count_kind(&log, MACHINE_EVENT_WRITE) == 0U,
          "a refused user mode load reads nothing");

  /* The second word is the first unmapped one past VRAM. */
  start_program(&code, image);
  emit_mov(&code, 3U, 0x33U);
  emit_mov(&code, 4U, 0x44U);
  emit_load(&code, 2U, 0x002ffffcU);
  address = emit(&code, UINT32_C(0xe8d20018));
  load_fixture(instance, image);
  run_to(instance, address);
  for (index = 0U; index < 16U; index += 1U) {
    before[index] = reg(instance, index);
  }
  (void)memset(&log, 0, sizeof(log));
  okay = machine_advance(instance, 1U, observe, &log, &stop) ==
             MACHINE_STATUS_DATA_UNMAPPED &&
         stop.stage == MACHINE_STAGE_DATA_READ &&
         count_kind(&log, MACHINE_EVENT_READ) == 2U;
  for (index = 0U; index < 15U; index += 1U) {
    okay &= reg(instance, index) == before[index];
  }
  REQUIRE(okay, "a failed user bank load changes no register");
}

/* The base comes from the current mode, also where it is banked: r13 in every
   privileged mode and r8 in FIQ. The user bank's r8 and r13 point at a decoy. */
static void test_user_bank_load_base(machine *instance, uint8_t *image) {
  static const unsigned bases[2] = {8U, 13U};
  const uint32_t current = BANK_DATA + 0x20U;
  const uint32_t decoy = BANK_DATA + 0x40U;
  size_t slot;
  size_t index;
  for (slot = 0U; slot < PRIVILEGED_MODES; slot += 1U) {
    for (index = 0U; index < COUNT_OF(bases); index += 1U) {
      unsigned base = bases[index];
      program code;

      start_program(&code, image);
      emit_load(&code, 2U, BANK_DATA);
      emit_mode(&code, privileged[slot]);
      (void)emit(&code, UINT32_C(0xe8d22100)); /* LDMIA r2, {r8, r13}^. */
      (void)emit(&code, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
      emit_load(&code, base, current);
      /* LDMIA base, {r3}^. */
      (void)emit(&code, UINT32_C(0xe8d00008) | ((uint32_t)base << 16U));
      (void)emit(&code, UINT32_C(0xe1a00000));
      put_be32(image, BANK_DATA, decoy);
      put_be32(image, BANK_DATA + 4U, decoy);
      put_be32(image, current, UINT32_C(0x600d0001));
      put_be32(image, decoy, UINT32_C(0xbad00001));
      load_fixture(instance, image);
      run_to(instance, code.at);
      if (reg(instance, 3U) != UINT32_C(0x600d0001) ||
          reg(instance, base) != current) {
        (void)fprintf(stderr, "mode %u base r%u\n", (unsigned)slot, base);
        REQUIRE(0, "a user bank load takes its base from the current mode");
      }
    }
  }
}

static void test_user_bank_load(void) {
  machine *instance;
  uint8_t *image;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_user_bank_load_modes(instance, image);
  test_user_bank_load_forms(instance, image);
  test_user_bank_load_stops(instance, image);
  test_user_bank_load_base(instance, image);
  free(image);
  machine_destroy(instance);
}

#define SWI_STACK UINT32_C(0x00200100)
#define SWI_VECTOR UINT32_C(0x00000008)
#define SWI_WORD UINT32_C(0xef010000) /* SWI 0x10000. */

static void emit_branch(uint8_t *image, uint32_t at, uint32_t target) {
  put_be32(image, at,
           UINT32_C(0xea000000) |
               (((target - at - 8U) >> 2U) & UINT32_C(0x00ffffff)));
}

static void step(machine *instance, unsigned count) {
  machine_stop stop;
  REQUIRE(machine_advance(instance, count, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "a software interrupt guest keeps running");
}

/* A program with a branch to the handler at the vector. */
static void start_vectored(program *code, uint8_t *image, uint32_t handler) {
  start_program(code, image);
  emit_branch(image, 0U, 0x10U);
  emit_branch(image, SWI_VECTOR, handler);
  code->at = 0x10U;
}

#define SWI_HANDLER UINT32_C(0x100)

typedef struct swi_guest {
  uint32_t movs;
  uint32_t first;
  uint32_t second;
} swi_guest;

/* A supervisor enters user code, which interrupts twice. The handler records
   its entry state in r1 to r4, pushes, and returns with a block load, or
   records only r1 and returns with MOVS pc, lr. */
static swi_guest load_swi_guest(machine *instance, uint8_t *image,
                                uint32_t user_status, int movs_return) {
  swi_guest guest;
  program code;
  uint32_t link;

  start_vectored(&code, image, SWI_HANDLER);
  emit_load(&code, 13U, SWI_STACK);
  emit_load(&code, 1U, user_status);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  link = code.pool;
  emit_load(&code, 14U, 0U);
  guest.movs = emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  put_be32(image, link, code.at);
  emit_mov(&code, 13U, 0x71U);
  emit_mov(&code, 14U, 0x72U);
  guest.first = emit(&code, SWI_WORD);
  (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
  guest.second = emit(&code, SWI_WORD);
  code.at = SWI_HANDLER;
  (void)emit(&code, UINT32_C(0xe10f1000)); /* MRS r1, CPSR. */
  if (movs_return) {
    (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  } else {
    (void)emit(&code, UINT32_C(0xe14f2000)); /* MRS r2, SPSR. */
    (void)emit(&code, UINT32_C(0xe1a0300e)); /* MOV r3, lr. */
    (void)emit(&code, UINT32_C(0xe1a0400d)); /* MOV r4, sp. */
    (void)emit(&code, UINT32_C(0xe92d4f00)); /* STMDB sp!, {r8-fp, lr}. */
    (void)emit(&code, UINT32_C(0xe8fd8f00)); /* LDMIA sp!, {r8-fp, pc}^. */
  }

  load_fixture(instance, image);
  step(instance, 1U);
  run_to(instance, guest.movs);
  step(instance, 1U);
  run_to(instance, guest.first);
  return guest;
}

static void test_software_interrupt_round_trip(machine *instance,
                                               uint8_t *image,
                                               uint32_t user_status) {
  uint32_t handled = (user_status & UINT32_C(0xf0000040)) | 0x93U;
  swi_guest guest = load_swi_guest(instance, image, user_status, 0);
  unsigned visit;

  for (visit = 0U; visit < 2U; visit += 1U) {
    uint32_t swi = visit == 0U ? guest.first : guest.second;
    step(instance, 1U);
    REQUIRE(reg(instance, 15U) == SWI_VECTOR,
            "a software interrupt continues at vector 0x08");
    step(instance, 5U); /* The vector branch and four status reads. */
    REQUIRE(reg(instance, 1U) == handled,
            "entry selects supervisor mode with IRQ disabled");
    REQUIRE(reg(instance, 2U) == user_status, "entry saves the whole status");
    REQUIRE(reg(instance, 3U) == swi + 4U,
            "entry links the interrupt address plus four");
    REQUIRE(reg(instance, 4U) == SWI_STACK,
            "the supervisor stack is written back before the mode changes");
    step(instance, 2U); /* Push and return. */
    REQUIRE(reg(instance, 15U) == swi + 4U,
            "the return continues after the interrupt");
    REQUIRE(reg(instance, 13U) == 0x71U && reg(instance, 14U) == 0x72U,
            "the user stack and link registers survive");
    if (visit == 0U) {
      step(instance, 1U);
      REQUIRE(reg(instance, 0U) == user_status,
              "the return restores flags, masks and user mode");
    }
  }
}

/* A handler returns from a user interrupt with MOVS pc, lr, twice. */
static void test_movs_interrupt_return(machine *instance, uint8_t *image) {
  const uint32_t user_status = UINT32_C(0xa0000010);
  swi_guest guest = load_swi_guest(instance, image, user_status, 1);
  unsigned visit;

  for (visit = 0U; visit < 2U; visit += 1U) {
    uint32_t swi = visit == 0U ? guest.first : guest.second;
    step(instance, 1U);
    REQUIRE(reg(instance, 15U) == SWI_VECTOR,
            "the MOVS return guest reaches vector 0x08");
    step(instance, 2U); /* The vector branch and the status read. */
    REQUIRE(reg(instance, 1U) == UINT32_C(0xa0000093),
            "the MOVS return starts in supervisor mode with IRQ disabled");
    step(instance, 1U);
    REQUIRE(reg(instance, 15U) == swi + 4U,
            "the MOVS return continues after the interrupt");
    REQUIRE(reg(instance, 13U) == 0x71U && reg(instance, 14U) == 0x72U,
            "the MOVS return restores the user stack and link registers");
    if (visit == 0U) {
      step(instance, 1U);
      REQUIRE(reg(instance, 0U) == user_status,
              "the MOVS return restores flags, masks and user mode");
    }
  }
}

/* The interrupt and its fetches carry the old mode, the vector and the return
   loads the supervisor mode, and the fetch after the return the user mode. */
static void test_software_interrupt_events(machine *instance, uint8_t *image) {
  swi_guest guest = load_swi_guest(instance, image, 0x00000010U, 0);
  const machine_event *event;
  event_log log;
  machine_stop stop;
  size_t index;
  size_t fetches = 0U;
  size_t loads = 0U;
  int okay = 1;

  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, 9U, observe, &log, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              !log.overflow,
          "the interrupt event guest runs");
  for (index = 0U; index < log.count; index += 1U) {
    event = &log.events[index];
    if (event->kind == MACHINE_EVENT_FETCH) {
      if (fetches == 0U) {
        okay &= event->instruction_address == guest.first &&
                event->mode == 0x10U;
      } else if (fetches == 1U) {
        okay &= event->instruction_address == SWI_VECTOR &&
                event->mode == 0x13U;
      } else if (fetches == 8U) {
        okay &= event->instruction_address == guest.first + 4U &&
                event->mode == 0x10U;
      } else {
        okay &= event->mode == 0x13U;
      }
      fetches += 1U;
    } else if (event->kind == MACHINE_EVENT_READ &&
               event->instruction_address == SWI_HANDLER + 20U) {
      okay &= event->mode == 0x13U;
      loads += 1U;
    }
  }
  REQUIRE(okay && fetches == 9U && loads == 5U,
          "entry and return events carry the processor mode");
}

/* A return without writeback keeps the supervisor stack pointer. */
static void test_return_without_writeback(machine *instance, uint8_t *image) {
  program code;
  uint32_t target;

  start_program(&code, image);
  emit_load(&code, 13U, SWI_STACK);
  target = code.pool;
  emit_load(&code, 0U, 0U);
  (void)emit(&code, UINT32_C(0xe58d0000)); /* STR r0, [sp]. */
  emit_load(&code, 1U, 0x500000d3U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  (void)emit(&code, UINT32_C(0xe8dd8000)); /* LDMIA sp, {pc}^. */
  (void)emit(&code, UINT32_C(0xee000000));
  put_be32(image, target, code.at);
  (void)emit(&code, UINT32_C(0xe10f2000)); /* MRS r2, CPSR. */
  load_fixture(instance, image);
  step(instance, 7U);
  REQUIRE(reg(instance, 2U) == 0x500000d3U && reg(instance, 13U) == SWI_STACK,
          "a return without writeback keeps the stack pointer");
}

/* A return loads the bank of the mode it leaves, not the user bank. */
static void test_return_from_fiq(machine *instance, uint8_t *image) {
  program code;
  uint32_t target;

  start_program(&code, image);
  emit_mov(&code, 8U, 0x11U); /* Shared with user mode. */
  emit_mode(&code, 0xd1U);
  emit_load(&code, 13U, SWI_STACK);
  emit_mov(&code, 0U, 0x99U);
  (void)emit(&code, UINT32_C(0xe58d0000)); /* STR r0, [sp]. */
  target = code.pool;
  emit_load(&code, 0U, 0U);
  (void)emit(&code, UINT32_C(0xe58d0004)); /* STR r0, [sp, #4]. */
  emit_load(&code, 1U, 0x000000d3U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  (void)emit(&code, UINT32_C(0xe8dd8100)); /* LDMIA sp, {r8, pc}^. */
  (void)emit(&code, UINT32_C(0xee000000));
  put_be32(image, target, code.at);
  emit_mov(&code, 2U, 0U);
  emit_mode(&code, 0xd1U);
  load_fixture(instance, image);
  step(instance, 11U);
  REQUIRE(reg(instance, 8U) == 0x11U, "a return leaves the user bank alone");
  step(instance, 1U);
  REQUIRE(reg(instance, 8U) == 0x99U, "a return loads the current bank");
}

/* MSR CPSR_f, #flags, through r1. */
static void emit_flags(program *code, uint32_t flags) {
  emit_load(code, 1U, flags);
  (void)emit(code, UINT32_C(0xe128f001));
}

static void test_supervisor_software_interrupt(machine *instance,
                                               uint8_t *image) {
  program code;
  uint32_t swi;

  start_vectored(&code, image, SWI_HANDLER);
  emit_load(&code, 1U, 0x90000010U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  emit_mov(&code, 13U, 0x61U);
  emit_mov(&code, 14U, 0x62U);
  emit_flags(&code, 0x60000000U);
  swi = emit(&code, SWI_WORD);
  code.at = SWI_HANDLER;
  (void)emit(&code, UINT32_C(0xe10f1000)); /* MRS r1, CPSR. */
  (void)emit(&code, UINT32_C(0xe14f2000)); /* MRS r2, SPSR. */
  (void)emit(&code, UINT32_C(0xe1a0300e)); /* MOV r3, lr. */
  load_fixture(instance, image);
  step(instance, 1U);
  run_to(instance, swi);
  step(instance, 5U);
  REQUIRE(reg(instance, 1U) == 0x600000d3U &&
              reg(instance, 2U) == 0x600000d3U &&
              reg(instance, 3U) == swi + 4U && reg(instance, 13U) == 0x61U,
          "a supervisor interrupt overwrites its link and saved status");

  /* Z set, under NE. */
  start_vectored(&code, image, SWI_HANDLER);
  emit_load(&code, 1U, 0x90000010U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  emit_mov(&code, 14U, 0x62U);
  emit_flags(&code, 0x40000000U);
  swi = emit(&code, UINT32_C(0x1f000000));
  (void)emit(&code, UINT32_C(0xe14f2000)); /* MRS r2, SPSR. */
  (void)emit(&code, UINT32_C(0xe1a0300e)); /* MOV r3, lr. */
  (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
  load_fixture(instance, image);
  step(instance, 1U);
  run_to(instance, swi);
  step(instance, 1U);
  REQUIRE(reg(instance, 15U) == swi + 4U,
          "a failed condition interrupt only advances");
  step(instance, 3U);
  REQUIRE(reg(instance, 0U) == 0x400000d3U &&
              reg(instance, 2U) == 0x90000010U && reg(instance, 3U) == 0x62U,
          "a failed condition keeps the supervisor saved registers");

  start_vectored(&code, image, SWI_HANDLER);
  emit_load(&code, 1U, 0x40000010U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  emit_mov(&code, 14U, code.at + 8U);
  (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  swi = emit(&code, UINT32_C(0x1f000000));
  (void)emit(&code, UINT32_C(0xe10f0000)); /* MRS r0, CPSR. */
  load_fixture(instance, image);
  step(instance, 1U);
  run_to(instance, swi);
  step(instance, 2U);
  REQUIRE(reg(instance, 15U) == swi + 8U && reg(instance, 0U) == 0x40000010U,
          "a failed condition keeps user mode");
}

#define SWI_RETURN UINT32_C(0xe8fd8f00) /* LDMIA sp!, {r8-fp, pc}^. */

static void test_refused_returns(machine *instance, uint8_t *image) {
  static const uint32_t forms[] = {
      0xe8cd8000U, /* STMIA sp, {pc}^. */
      0xe8fd0100U, /* A user bank load with writeback. */
      0xe8fda000U, /* A return with the base in the list. */
      0xe8ff8000U, /* A return with R15 as base. */
  };
  program code;
  event_log log;
  machine_stop stop;
  uint32_t address;
  size_t mode;
  size_t index;

  /* User mode, while supervisor mode has a written saved status. */
  start_program(&code, image);
  emit_load(&code, 1U, 0x00000010U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  emit_mov(&code, 14U, code.at + 8U);
  (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  emit_load(&code, 13U, SWI_STACK);
  emit_mov(&code, 14U, 0x72U);
  address = emit(&code, SWI_RETURN);
  load_fixture(instance, image);
  require_refused(instance, address, SWI_RETURN);
  load_fixture(instance, image);
  run_to(instance, address);
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, 1U, observe, &log, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              count_kind(&log, MACHINE_EVENT_FETCH) == 1U &&
              count_kind(&log, MACHINE_EVENT_READ) == 0U,
          "a refused return reads no data");

  for (mode = 0U; mode < PRIVILEGED_MODES; mode += 1U) {
    start_program(&code, image);
    /* Another mode's saved status is written, and its bank differs. */
    emit_mode(&code, privileged[(mode + 1U) % PRIVILEGED_MODES]);
    emit_mov(&code, 13U, 0x51U);
    emit_mov(&code, 14U, 0x52U);
    emit_load(&code, 1U, 0x000000d3U);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    emit_mode(&code, privileged[mode]);
    emit_load(&code, 13U, SWI_STACK);
    emit_mov(&code, 14U, 0x62U);
    address = emit(&code, SWI_RETURN);
    load_fixture(instance, image);
    require_refused(instance, address, SWI_RETURN);
  }

  for (index = 0U; index < COUNT_OF(forms); index += 1U) {
    refuse_word(instance, image, forms[index], 0x10U);
  }
}

/* A return whose load fails changes no register, the base included. */
static void test_failed_returns(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t base;
    machine_status status;
  } rows[] = {
      /* The third word is unmapped. */
      {0x002ffff8U, MACHINE_STATUS_DATA_UNMAPPED},
      {0x00200102U, MACHINE_STATUS_DATA_UNALIGNED},
  };
  size_t row;
  for (row = 0U; row < COUNT_OF(rows); row += 1U) {
    program code;
    uint32_t before[16];
    uint32_t address;
    machine_stop stop;
    unsigned index;
    int okay;

    start_program(&code, image);
    put_be32(image, 0x900U, 0x71U);
    put_be32(image, 0x904U, 0x72U);
    emit_load(&code, 2U, 0x03000900U);
    (void)emit(&code, UINT32_C(0xe8d26000)); /* LDMIA r2, {sp, lr}^. */
    emit_mov(&code, 13U, 0x61U);
    emit_mov(&code, 14U, 0x62U);
    emit_load(&code, 1U, 0x00000010U);
    (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
    emit_load(&code, 0U, rows[row].base);
    address = emit(&code, UINT32_C(0xe8f0e000)); /* LDMIA r0!,{sp,lr,pc}^. */
    load_fixture(instance, image);
    run_to(instance, address);
    for (index = 0U; index < 16U; index += 1U) {
      before[index] = reg(instance, index);
    }
    okay = machine_advance(instance, 1U, NULL, NULL, &stop) ==
               rows[row].status &&
           stop.stage == MACHINE_STAGE_DATA_READ &&
           stop.cpu_address == address;
    for (index = 0U; index < 16U; index += 1U) {
      okay &= reg(instance, index) == before[index];
    }
    REQUIRE(okay, "a failed return changes no register");
  }
}

static void test_software_interrupt(void) {
  machine *instance;
  uint8_t *image;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_software_interrupt_round_trip(instance, image, 0xa0000010U);
  test_software_interrupt_round_trip(instance, image, 0x60000050U);
  test_movs_interrupt_return(instance, image);
  test_software_interrupt_events(instance, image);
  test_return_without_writeback(instance, image);
  test_return_from_fiq(instance, image);
  test_supervisor_software_interrupt(instance, image);
  test_refused_returns(instance, image);
  test_failed_returns(instance, image);
  free(image);
  machine_destroy(instance);
}

/* Every fetch and data event carries the mode its instruction ran in. */
static void test_event_mode(void) {
  machine *instance;
  uint8_t *image;
  program code;
  event_log log;
  machine_stop stop;
  uint32_t link;
  uint32_t irq;
  uint32_t user;
  uint32_t end;
  size_t index;
  size_t reads = 0U;
  size_t irq_writes = 0U;
  size_t user_writes = 0U;
  int okay = 1;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  start_program(&code, image);
  emit_load(&code, 3U, 0U); /* A supervisor data read. */
  emit_mode(&code, 0xd2U);
  irq = code.at;
  emit_load(&code, 3U, 0U);
  emit_load(&code, 2U, 0x00200000U);
  (void)emit(&code, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  (void)emit(&code, UINT32_C(0xe8820018)); /* STMIA r2, {r3, r4}. */
  emit_load(&code, 1U, 0x10U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  link = code.pool;
  emit_load(&code, 14U, 0U);
  (void)emit(&code, UINT32_C(0xe1b0f00e)); /* MOVS pc, lr. */
  user = code.at;
  put_be32(image, link, user);
  emit_load(&code, 3U, 0U);
  (void)emit(&code, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  (void)emit(&code, UINT32_C(0xe8820018)); /* STMIA r2, {r3, r4}. */
  emit_mov(&code, 0U, 0U);
  (void)emit(&code, UINT32_C(0xe5800000)); /* STR r0, [r0]: remap, last. */
  end = code.at;
  load_fixture(instance, image);
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, end / 4U, observe, &log, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              !log.overflow,
          "the event mode program runs");
  for (index = 0U; index < log.count; index += 1U) {
    const machine_event *event = &log.events[index];
    uint32_t at = event->instruction_address;
    okay &= event->mode == (at < irq ? 0x13U : at < user ? 0x12U : 0x10U);
    reads += event->kind == MACHINE_EVENT_READ ? 1U : 0U;
    if (event->kind == MACHINE_EVENT_WRITE) {
      irq_writes += event->mode == 0x12U ? 1U : 0U;
      user_writes += event->mode == 0x10U ? 1U : 0U;
    }
  }
  REQUIRE(okay && reads == 6U &&
              count_kind(&log, MACHINE_EVENT_FETCH) == end / 4U,
          "fetch and data events carry the processor mode");
  /* A single store and a two-word block store in each mode, and in user mode
     the remapping store. */
  REQUIRE(irq_writes == 3U && user_writes == 4U &&
              count_kind(&log, MACHINE_EVENT_MAPPING) == 1U &&
              find_event(&log, MACHINE_EVENT_MAPPING, 0U)->mode == 0x10U,
          "write and mapping events carry the processor mode");
  free(image);
  machine_destroy(instance);
}

static void test_refused_block_transfers(machine *instance, uint8_t *image) {
  static const uint32_t refused[] = {
      0xe8c00006U, /* STM with the S bit. */
      0xe8f00006U, /* LDM with the S bit and writeback. */
      0xe8d08006U, /* LDM with the S bit and R15 listed. */
      0xe88f0006U, /* STM with R15 as base. */
      0xe89f0006U, /* LDM with R15 as base. */
      0xe8800000U, /* STM of an empty list. */
      0xe8900000U, /* LDM of an empty list. */
      0xe8df0006U, /* LDM with the S bit and R15 as base. */
      0xe8d00000U, /* LDM with the S bit of an empty list. */
      0xe8a00003U, /* STM writeback with the base in the list. */
      0xe8b00003U, /* LDM writeback with the base in the list. */
  };
  machine_stop stop;
  event_log log;
  uint32_t address;
  size_t index;
  for (index = 0U; index < sizeof(refused) / sizeof(refused[0]); index += 1U) {
    int okay;
    build_transfer_image(image, refused[index], XFER_SCRATCH, 4U, 0xbU);
    load_fixture(instance, image);
    (void)memset(&log, 0, sizeof(log));
    okay = machine_advance(instance, 6U, observe, &log, &stop) ==
               MACHINE_STATUS_UNSUPPORTED &&
           stop.stage == MACHINE_STAGE_DECODE &&
           count_kind(&log, MACHINE_EVENT_WRITE) == 0U &&
           count_kind(&log, MACHINE_EVENT_READ) == 4U &&
           reg(instance, 0U) == XFER_SCRATCH && reg(instance, 1U) == 4U &&
           reg(instance, 2U) == XFER_DATA && flag_markers(instance) == 0U &&
           reg(instance, 15U) == XFER_WORD_ADDRESS;
    for (address = XFER_SCRATCH - 8U; address <= XFER_SCRATCH + 8U;
         address += 4U) {
      okay &= word_at(instance, address) == 0U;
    }
    if (!okay) {
      (void)fprintf(stderr, "word %08x\n", (unsigned)refused[index]);
      REQUIRE(0, "a refused block form stops at decode without effect");
    }
  }
}

static void test_failed_block_transfers(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t word;
    uint32_t base;
    machine_status status;
    machine_stage stage;
    uint32_t fault;
    machine_bus_status bus;
    size_t good_reads;
  } rows[] = {
      /* Unaligned base. */
      {0xe8a0000eU, 0x00200102U, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_WRITE, 0x00200102U, MACHINE_BUS_UNALIGNED, 0U},
      {0xe8b0000eU, 0x00200102U, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_READ, 0x00200102U, MACHINE_BUS_UNALIGNED, 0U},
      /* The third word is unmapped. */
      {0xe8a0000eU, 0x002ffff8U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0x00300000U, MACHINE_BUS_UNMAPPED, 0U},
      {0xe8b0000eU, 0x002ffff8U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ, 0x00300000U, MACHINE_BUS_UNMAPPED, 2U},
      /* ROM and device targets. */
      {0xe8a0000eU, 0x03000200U, MACHINE_STATUS_READ_ONLY,
       MACHINE_STAGE_DATA_WRITE, 0x03000200U, MACHINE_BUS_READ_ONLY, 0U},
      {0xe8a0000eU, 0x03300004U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0x03300004U, MACHINE_BUS_UNMAPPED, 0U},
      {0xe8a0000eU, 0x03300580U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0x03300580U, MACHINE_BUS_UNMAPPED, 0U},
      {0xe8a0000eU, 0x03400100U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0x03400100U, MACHINE_BUS_UNMAPPED, 0U},
      {0xe8a0000eU, 0x03400048U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0x03400048U, MACHINE_BUS_UNMAPPED, 0U},
      /* STMDB, LDMDB and STMDA that wrap below address zero. */
      {0xe9200006U, 0x00000004U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0xfffffffcU, MACHINE_BUS_UNMAPPED, 0U},
      {0xe9300006U, 0x00000004U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ, 0xfffffffcU, MACHINE_BUS_UNMAPPED, 0U},
      {0xe8200006U, 0x00000000U, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE, 0xfffffffcU, MACHINE_BUS_UNMAPPED, 0U},
  };
  machine_stop stop;
  event_log log;
  size_t index;
  for (index = 0U; index < sizeof(rows) / sizeof(rows[0]); index += 1U) {
    uint32_t init[15] = {0};
    int load = (rows[index].word & 0x00100000U) != 0U;
    const machine_event *fault;
    int okay;
    init[0] = rows[index].base;
    init[1] = 0xb1U;
    init[2] = 0xb2U;
    init[3] = 0xb3U;
    okay = run_block(instance, image, init, &rows[index].word, 1U, &log,
                     &stop) == rows[index].status &&
           stop.stage == rows[index].stage && stop.cpu_address == BLOCK_CODE &&
           reg(instance, 0U) == rows[index].base &&
           reg(instance, 1U) == 0xb1U && reg(instance, 2U) == 0xb2U &&
           reg(instance, 3U) == 0xb3U && reg(instance, 15U) == BLOCK_CODE &&
           machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM &&
           count_kind(&log, MACHINE_EVENT_MAPPING) == 0U &&
           word_at(instance, 0x002ffff8U) == 0U &&
           word_at(instance, 0x002ffffcU) == 0U &&
           word_at(instance, 0x00200100U) == 0U &&
           word_at(instance, 0x00200104U) == 0U &&
           word_at(instance, 0x03300004U) == 0x29U;
    if (load) {
      okay &= count_kind(&log, MACHINE_EVENT_WRITE) == 0U &&
              count_kind(&log, MACHINE_EVENT_READ) ==
                  BLOCK_SETUP + rows[index].good_reads + 1U;
      fault = find_event(&log, MACHINE_EVENT_READ,
                         BLOCK_SETUP + rows[index].good_reads);
    } else {
      okay &= count_kind(&log, MACHINE_EVENT_WRITE) == 1U &&
              count_kind(&log, MACHINE_EVENT_READ) == BLOCK_SETUP;
      fault = find_event(&log, MACHINE_EVENT_WRITE, 0U);
    }
    okay &= fault != NULL && fault->address == rows[index].fault &&
            fault->bus_status == rows[index].bus;
    if (!okay) {
      (void)fprintf(stderr, "block row %zu word %08x\n", index,
                    (unsigned)rows[index].word);
      REQUIRE(0, "a failed block transfer changes nothing and reports once");
    }
  }
}

static void test_block_remap_store(machine *instance, uint8_t *image) {
  uint32_t init[15] = {0};
  uint32_t word = 0xe8a0000eU; /* STMIA r0!, {r1-r3}. */
  machine_stop stop;
  event_log log;
  const machine_event *mapping;

  init[0] = 0x100U;
  init[1] = 0xb1U;
  init[2] = 0xb2U;
  init[3] = 0xb3U;
  REQUIRE(run_block(instance, image, init, &word, 1U, &log, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              reg(instance, 0U) == 0x10cU &&
              count_kind(&log, MACHINE_EVENT_MAPPING) == 1U &&
              count_kind(&log, MACHINE_EVENT_WRITE) == 3U,
          "a low block store remaps once on its first word");
  mapping = find_event(&log, MACHINE_EVENT_MAPPING, 0U);
  REQUIRE(mapping != NULL && mapping->address == 0x100U,
          "the first block word triggers the remap");
  REQUIRE(word_at(instance, 0x100U) == 0U && word_at(instance, 0x104U) == 0xb2U &&
              word_at(instance, 0x108U) == 0xb3U,
          "the triggering word is discarded and the rest reach DRAM");
}

/* Under MSYSBits 0x01, VRAM ends at 1 MiB. A store that starts on the last
   low-window word would remap and then fail on the next one. */
static void test_refused_remap_store(machine *instance, uint8_t *image) {
  static const uint32_t code[2] = {
      0xe5845000U, /* STR r5, [r4]. */
      0xe8a00006U, /* STMIA r0!, {r1, r2}. */
  };
  uint32_t init[15] = {0};
  machine_stop stop;
  event_log log;
  const machine_event *fault;

  init[0] = 0x000ffffcU;
  init[1] = 0xb1U;
  init[2] = 0xb2U;
  init[4] = 0x03300004U;
  init[5] = 1U;
  REQUIRE(run_block(instance, image, init, code, 2U, &log, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_WRITE &&
              stop.cpu_address == BLOCK_CODE + 4U,
          "a block store past the end of VRAM stops at data-write");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM &&
              count_kind(&log, MACHINE_EVENT_MAPPING) == 0U,
          "a refused block store does not remap");
  fault = find_event(&log, MACHINE_EVENT_WRITE, 1U);
  REQUIRE(count_kind(&log, MACHINE_EVENT_WRITE) == 2U && fault != NULL &&
              fault->address == 0x00100000U &&
              fault->bus_status == MACHINE_BUS_UNMAPPED,
          "a refused block store reports its failing word once");
  REQUIRE(reg(instance, 0U) == 0x000ffffcU && reg(instance, 1U) == 0xb1U &&
              reg(instance, 2U) == 0xb2U &&
              reg(instance, 15U) == BLOCK_CODE + 4U,
          "a refused block store changes no register");
}

static void test_block_transfer(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_block_modes(instance, image);
  test_block_forms(instance, image);
  test_refused_block_transfers(instance, image);
  test_failed_block_transfers(instance, image);
  test_block_remap_store(instance, image);
  test_refused_remap_store(instance, image);
  free(image);
  machine_destroy(instance);
}

/* Access guest: each operation loads r2 with an address and r3 with a value
   from ROM literals and then runs one transfer word. It runs from the
   permanent ROM window so a remap does not move the code, then spins. */
typedef struct guest_op {
  uint32_t word;
  uint32_t address;
  uint32_t value;
} guest_op;

#define OP_STR UINT32_C(0xe5823000)
#define OP_STRB UINT32_C(0xe5c23000)
#define OP_LDR(rd) (UINT32_C(0xe5920000) | ((uint32_t)(rd) << 12U))
#define OP_LDRB(rd) (UINT32_C(0xe5d20000) | ((uint32_t)(rd) << 12U))
#define SET_MSYSBITS(value) {OP_STR, UINT32_C(0x03300004), (value)}
#define REMAP {OP_STR, UINT32_C(0), UINT32_C(0)}
static void build_access_image(uint8_t *image, const guest_op *ops,
                               size_t count) {
  size_t index;
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000040));
  for (index = 0U; index < count; index += 1U) {
    size_t code = 0x40U + index * 12U;
    uint32_t offset = UINT32_C(0xfb8) - (uint32_t)index * 4U;
    put_be32(image, code, UINT32_C(0xe59f2000) | offset);
    put_be32(image, code + 4U, UINT32_C(0xe59f3000) | offset);
    put_be32(image, code + 8U, ops[index].word);
    put_be32(image, 0x1000U + index * 8U, ops[index].address);
    put_be32(image, 0x1004U + index * 8U, ops[index].value);
  }
  put_be32(image, 0x40U + count * 12U, UINT32_C(0xeafffffe)); /* B . */
}

static void run_ops(machine *instance, uint8_t *image, const guest_op *ops,
                    size_t count) {
  machine_stop stop;
  build_access_image(image, ops, count);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 1U + 3U * count, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "every access guest operation succeeds");
}

static int unmapped(const machine *instance, uint32_t address) {
  uint32_t value = 0U;
  return machine_inspect_word(instance, address, &value) ==
         MACHINE_STATUS_DATA_UNMAPPED;
}

static void test_memory_layout(machine *instance, uint8_t *image) {
  static const guest_op standard[] = {
      REMAP,
      {OP_STR, 0x000000U, 0xa0a0a0a0U},
      {OP_STR, 0x100000U, 0xa1a1a1a1U},
      {OP_STR, 0x200000U, 0xa2a2a2a2U},
  };
  static const guest_op wide[] = {
      SET_MSYSBITS(0x52U),
      REMAP,
      {OP_STR, 0x000000U, 0x01020304U},
      {OP_STR, 0x400000U, 0x11121314U},
      {OP_STR, 0x800000U, 0x21222324U},
      {OP_STR, 0x900000U, 0x31323334U},
      {OP_STRB, 0x100003U, 0x0000007eU},
      {OP_STRB, 0x900001U, 0x000000eeU},
      {OP_LDRB(4), 0x300003U, 0U},
      {OP_LDRB(5), 0x900001U, 0U},
      {OP_LDR(6), 0x900000U, 0U},
      {OP_LDRB(7), 0x800001U, 0U},
  };
  static const guest_op half[] = {
      SET_MSYSBITS(0x22U),
      REMAP,
      {OP_STR, 0x100000U, 0x22000001U},
  };
  static const guest_op half_back[] = {
      SET_MSYSBITS(0x22U),
      REMAP,
      {OP_STR, 0x100000U, 0x22000001U},
      SET_MSYSBITS(0x29U),
  };
  static const guest_op second_set[] = {
      SET_MSYSBITS(0x0aU),
      REMAP,
      {OP_STR, 0x000000U, 0x0a000001U},
      SET_MSYSBITS(0x29U),
  };
  static const guest_op clipped[] = {
      SET_MSYSBITS(0x1aU),
      REMAP,
      {OP_STR, 0xe00000U, 0x1a000001U},
      {OP_STR, 0xf00000U, 0x1a000002U},
  };
  static const guest_op clipped_back[] = {
      SET_MSYSBITS(0x1aU),
      REMAP,
      {OP_STR, 0xe00000U, 0x1a000001U},
      SET_MSYSBITS(0x29U),
  };
  static const guest_op single_vram[] = {
      SET_MSYSBITS(0x19U),
      REMAP,
      {OP_STR, 0xf00000U, 0x19000001U},
      SET_MSYSBITS(0x29U),
  };

  run_ops(instance, image, standard, COUNT_OF(standard));
  REQUIRE(word_at(instance, 0x000000U) == 0xa0a0a0a0U &&
              word_at(instance, 0x100000U) == 0xa1a1a1a1U &&
              word_at(instance, 0x200000U) == 0xa2a2a2a2U &&
              unmapped(instance, 0x300000U),
          "0x29 keeps two distinct DRAM MiBs and VRAM at 0x200000");

  run_ops(instance, image, wide, COUNT_OF(wide));
  REQUIRE(word_at(instance, 0x100000U) == 0x0102037eU &&
              word_at(instance, 0x500000U) == 0x11121314U &&
              word_at(instance, 0x000000U) != word_at(instance, 0x400000U),
          "0x52 repeats each DRAM set every MiB and keeps the sets apart");
  REQUIRE(word_at(instance, 0x800000U) == 0x21222324U &&
              word_at(instance, 0x900000U) == 0U &&
              unmapped(instance, 0xa00000U),
          "0x52 puts VRAM at 0x800000 with an unfitted second MiB");
  REQUIRE(reg(instance, 4U) == 0x7eU && reg(instance, 5U) == 0U &&
              reg(instance, 6U) == 0U && reg(instance, 7U) == 0x22U,
          "0x52 byte access agrees with word access");

  run_ops(instance, image, half, COUNT_OF(half));
  REQUIRE(word_at(instance, 0x100000U) == 0x22000001U &&
              word_at(instance, 0x200000U) == 0U &&
              unmapped(instance, 0x300000U),
          "0x22 starts VRAM at 0x100000 and leaves 0x200000 unfitted");
  run_ops(instance, image, half_back, COUNT_OF(half_back));
  REQUIRE(word_at(instance, 0x200000U) == 0x22000001U &&
              word_at(instance, 0x100000U) == 0U,
          "the word written at 0x100000 under 0x22 is in VRAM");

  run_ops(instance, image, second_set, COUNT_OF(second_set));
  REQUIRE(word_at(instance, 0x100000U) == 0x0a000001U &&
              word_at(instance, 0x000000U) == 0U,
          "an empty first set takes no address space");

  run_ops(instance, image, clipped, COUNT_OF(clipped));
  REQUIRE(word_at(instance, 0xe00000U) == 0x1a000001U &&
              word_at(instance, 0xf00000U) == 0U &&
              unmapped(instance, 0x1000000U),
          "0x1a clips DRAM so VRAM sits at 0xe00000 below 16 MiB");
  run_ops(instance, image, clipped_back, COUNT_OF(clipped_back));
  REQUIRE(word_at(instance, 0x200000U) == 0x1a000001U,
          "the word written at 0xe00000 under 0x1a is in VRAM");
  run_ops(instance, image, single_vram, COUNT_OF(single_vram));
  REQUIRE(word_at(instance, 0x200000U) == 0x19000001U,
          "0x19 puts VRAM at 0xf00000");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              word_at(instance, 0x03300004U) == 0x29U,
          "a cold reset restores the fitted configuration");
}

/* Mapped bytes, from the field sizes and the 16 MiB clip. */
static void test_layout_sweep(machine *instance, uint8_t *image) {
  static const uint32_t first_mib[4] = {0U, 1U, 4U, 0U};
  static const uint32_t second_mib[4] = {0U, 1U, 4U, 16U};
  uint32_t value;
  unsigned accepted = 0U;
  for (value = 0U; value < 128U; value += 1U) {
    guest_op ops[] = {SET_MSYSBITS(0U), REMAP};
    uint32_t first = first_mib[value >> 5U] << 20U;
    uint32_t second = second_mib[(value >> 3U) & 3U] << 20U;
    uint32_t vram = (value & 7U) << 20U;
    uint32_t window = first + second;
    uint32_t address;
    uint32_t mib;
    int okay = 1;
    if (((value & 7U) != 1U && (value & 7U) != 2U) || (value >> 5U) == 3U) {
      continue;
    }
    accepted += 1U;
    if (window > 0x1000000U - vram) {
      window = 0x1000000U - vram;
    }
    ops[0].value = value;
    run_ops(instance, image, ops, COUNT_OF(ops));
    okay &= word_at(instance, 0x03300004U) == value;
    for (address = 0U; address <= 0x1100000U; address += 0x40000U) {
      okay &= unmapped(instance, address) == (address >= window + vram);
    }
    for (mib = 1U; mib <= 17U; mib += 1U) {
      address = (mib << 20U) - 4U;
      okay &= unmapped(instance, address) == (address >= window + vram);
    }
    /* Mark each region's first word, then read the marks through the fitted
       map, which shows the two DRAM MiBs and VRAM at fixed addresses. */
    {
      guest_op marks[7] = {SET_MSYSBITS(0U), REMAP};
      size_t count = 2U;
      marks[0].value = value;
      if (first != 0U) {
        marks[count++] = (guest_op){OP_STR, 0U, 0xd0000001U};
      }
      if (second != 0U && first < window) {
        marks[count++] = (guest_op){OP_STR, first, 0xd0000002U};
      }
      marks[count++] = (guest_op){OP_STR, window, 0xd0000003U};
      marks[count++] = (guest_op)SET_MSYSBITS(0x29U);
      run_ops(instance, image, marks, count);
      okay &= word_at(instance, 0x000000U) == (first != 0U ? 0xd0000001U : 0U);
      okay &=
          word_at(instance, 0x100000U) == (second != 0U ? 0xd0000002U : 0U);
      okay &= word_at(instance, 0x200000U) == 0xd0000003U;
    }
    if (!okay) {
      (void)fprintf(stderr, "msysbits %02x\n", (unsigned)value);
      REQUIRE(0, "every accepted configuration decodes its sizes and regions");
    }
  }
  REQUIRE(accepted == 24U, "the sweep covers all accepted configurations");
}

typedef struct block_provider {
  unsigned calls;
} block_provider;

static int provide_block(void *context, uint32_t lba, uint8_t *scratch,
                         size_t capacity, size_t *out_actual) {
  block_provider *provider = (block_provider *)context;
  size_t index;
  provider->calls += 1U;
  for (index = 0U; index < capacity; index += 1U) {
    scratch[index] = (uint8_t)(index + 3U + (size_t)lba);
  }
  *out_actual = capacity;
  return 1;
}

/* Selects the drive, sends a one-sector READ of LBA 0 and programs DMA. An
   optional last operation changes MSYSBits while the transfer is in flight. */
static void run_sector_dma(machine *instance, uint8_t *image, uint32_t msys,
                           uint32_t destination, uint32_t later) {
  static const uint8_t command[7] = {0x10U, 0U, 0U, 0U, 1U, 0U, 1U};
  guest_op ops[14] = {SET_MSYSBITS(0U), REMAP,
                      {OP_STRB, 0x03400500U, 0U}};
  size_t count = 3U;
  size_t index;
  machine_stop stop;
  ops[0].value = msys;
  for (index = 0U; index < 7U; index += 1U) {
    ops[count].word = OP_STRB;
    ops[count].address = 0x03400580U;
    ops[count].value = command[index];
    count += 1U;
  }
  ops[count].word = OP_STR;
  ops[count].address = 0x03300540U;
  ops[count].value = destination;
  count += 1U;
  ops[count].word = OP_STR;
  ops[count].address = 0x03300544U;
  ops[count].value = 2048U;
  count += 1U;
  if (later != 0U) {
    ops[count].word = OP_STR;
    ops[count].address = 0x03300004U;
    ops[count].value = later;
    count += 1U;
  }
  build_access_image(image, ops, count);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 1U + 3U * count + 32U, NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "sector guest runs past the completion deadline");
}

static void test_dma_layout(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t msys;
    uint32_t destination;
    uint32_t later;
  } refused[] = {
      {0x52U, 0x800000U, 0U},    /* VRAM. */
      {0x52U, 0x0ffc00U, 0U},    /* Crosses a first-set alias. */
      {0x52U, 0x400000U, 0x22U}, /* Unmapped by completion time. */
  };
  block_provider provider = {0U};
  size_t index;
  REQUIRE(machine_attach_media(instance, 2048U, provide_block, &provider) ==
              MACHINE_STATUS_OK,
          "layout media attachment");
  run_sector_dma(instance, image, 0x52U, 0x400000U, 0U);
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE &&
              provider.calls == 1U &&
              word_at(instance, 0x400000U) == 0x03040506U &&
              word_at(instance, 0x4007fcU) == 0xff000102U &&
              word_at(instance, 0x000000U) == 0U,
          "sector DMA under 0x52 lands in the second set and not at zero");
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    provider.calls = 0U;
    run_sector_dma(instance, image, refused[index].msys,
                   refused[index].destination, refused[index].later);
    if (machine_sector_status(instance) != MACHINE_SECTOR_DMA_REJECTED ||
        provider.calls != 0U) {
      (void)fprintf(stderr, "dma row %zu\n", index);
      REQUIRE(0, "an unbacked DMA span is rejected without a provider call");
    }
  }
}

#define FIELD_BUDGET UINT64_C(230000)

static void test_player_bus_layout(machine *instance, uint8_t *image) {
  static const guest_op wide[] = {
      SET_MSYSBITS(0x52U),
      REMAP,
      {OP_STR, 0x03300570U, 0x400000U},
      {OP_STR, 0x03300574U, 4U},
  };
  static const guest_op vram[] = {
      SET_MSYSBITS(0x22U),
      REMAP,
      {OP_STR, 0x100000U, 0x5a5a5a5aU},
      {OP_STR, 0x03300570U, 0x100000U},
      {OP_STR, 0x03300574U, 4U},
  };
  static const guest_op moved[] = {
      REMAP,
      {OP_STR, 0x03300570U, 0x100000U},
      {OP_STR, 0x03300574U, 4U},
      SET_MSYSBITS(0x22U),
      {OP_STR, 0x100000U, 0x5a5a5a5aU},
  };
  /* 0x100000 is DRAM under both maps, at different host offsets: the second
     set under 0x29 and the first set under 0x52, where the old offset shows
     at 0x400000. */
  static const guest_op remapped[] = {
      REMAP,
      {OP_STR, 0x03300570U, 0x100000U},
      {OP_STR, 0x03300574U, 4U},
      SET_MSYSBITS(0x52U),
  };
  machine_stop stop;

  build_access_image(image, wide, COUNT_OF(wide));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, FIELD_BUDGET, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x400000U) == 0x80000000U &&
              word_at(instance, 0x000000U) == 0U,
          "the player bus latches into 0x400000 under 0x52");
  build_access_image(image, vram, COUNT_OF(vram));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, FIELD_BUDGET, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x100000U) == 0x5a5a5a5aU,
          "a VRAM player bus destination is left unchanged");
  build_access_image(image, moved, COUNT_OF(moved));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, FIELD_BUDGET, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x100000U) == 0x5a5a5a5aU,
          "the player bus region is checked again at the latch");
  build_access_image(image, remapped, COUNT_OF(remapped));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, FIELD_BUDGET, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, 0x100000U) == 0x80000000U &&
              word_at(instance, 0x400000U) == 0U,
          "the player bus destination is translated again at the latch");
}

typedef struct frame_record {
  unsigned frames;
  uint32_t first_pixel;
} frame_record;

static void record_frame(void *context, uint64_t tick, const uint32_t *pixels,
                         uint32_t width, uint32_t height,
                         size_t stride_pixels) {
  frame_record *record = (frame_record *)context;
  (void)tick;
  (void)width;
  (void)height;
  (void)stride_pixels;
  record->frames += 1U;
  record->first_pixel = pixels[0];
}

static void test_scanout_layout(machine *instance, uint8_t *image) {
  static const struct {
    uint32_t list;
    uint32_t bitmap;
    unsigned frames;
  } rows[] = {
      {0x800000U, 0x801000U, 1U},
      {0x200000U, 0x801000U, 0U}, /* DRAM under 0x52. */
      {0x900000U, 0x801000U, 0U}, /* Unfitted VRAM. */
      {0x800000U, 0x201000U, 0U}, /* Bitmap in DRAM. */
      {0x800000U, 0x8fff00U, 0U}, /* Bitmap runs into the unfitted MiB. */
  };
  size_t index;
  for (index = 0U; index < COUNT_OF(rows); index += 1U) {
    /* The list is written at its row address and again at VRAM offset 0,
       which a translation that skips the region check would read. Both copies
       name the row address, so only that check keeps a refused list dark. */
    guest_op ops[] = {
        SET_MSYSBITS(0x52U),
        REMAP,
        {OP_STR, 0U, 0x002182f0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0xc0000000U},
        {OP_STR, 0U, 0x002182f0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0U},
        {OP_STR, 0U, 0xc0000000U},
        {OP_STR, 0U, 0x7c000000U},
        {OP_STR, 0x03300580U, 0U},
    };
    frame_record record = {0U, 0U};
    machine_sinks sinks = {record_frame, NULL, NULL};
    machine_stop stop;
    uint32_t word;
    sinks.context = &record;
    for (word = 0U; word < 5U; word += 1U) {
      ops[2U + word].address = rows[index].list + word * 4U;
      ops[7U + word].address = 0x800000U + word * 4U;
    }
    for (word = 0U; word < 2U; word += 1U) {
      uint32_t copy = 2U + word * 5U;
      ops[copy + 1U].value = rows[index].bitmap;
      ops[copy + 2U].value = rows[index].bitmap;
      ops[copy + 3U].value = rows[index].list;
    }
    ops[12].address = rows[index].bitmap;
    ops[13].value = rows[index].list;
    build_access_image(image, ops, COUNT_OF(ops));
    load_fixture(instance, image);
    if (machine_advance_observed(instance, FIELD_BUDGET, NULL, NULL, &sinks,
                                 &stop) != MACHINE_STATUS_BUDGET ||
        record.frames != rows[index].frames ||
        (rows[index].frames != 0U && record.first_pixel != 0xffff0000U)) {
      (void)fprintf(stderr, "scanout row %zu\n", index);
      REQUIRE(0, "scanout follows the programmed VRAM window");
    }
  }
}

static void test_refresh_reads(machine *instance, uint8_t *image) {
  static const guest_op accepted[] = {
      {OP_LDR(4), 0x03000000U, 0U},
      {OP_LDR(5), 0x03000000U, 0U},
      {OP_LDR(4), 0x03206100U, 0U},
      {OP_LDR(5), 0x03206900U, 0U},
  };
  static const guest_op refused[] = {
      {OP_LDRB(4), 0x03206100U, 0U}, {OP_LDRB(4), 0x03206900U, 0U},
      {OP_STR, 0x03206100U, 1U},     {OP_STR, 0x03206900U, 1U},
      {OP_STRB, 0x03206100U, 1U},    {OP_STRB, 0x03206900U, 1U},
      {OP_LDR(4), 0x032060fcU, 0U},  {OP_LDR(4), 0x03206104U, 0U},
      {OP_LDR(4), 0x032068fcU, 0U},  {OP_LDR(4), 0x03206904U, 0U},
  };
  size_t index;
  run_ops(instance, image, accepted, COUNT_OF(accepted));
  REQUIRE(reg(instance, 4U) == 0U && reg(instance, 5U) == 0U &&
              word_at(instance, 0x03206100U) == 0U &&
              word_at(instance, 0x03206900U) == 0U &&
              word_at(instance, 0x03300004U) == 0x29U &&
              machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "word reads of both refresh addresses return zero with no effect");
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    machine_stop stop;
    build_access_image(image, &refused[index], 1U);
    load_fixture(instance, image);
    if (machine_advance(instance, 4U, NULL, NULL, &stop) !=
            MACHINE_STATUS_DATA_UNMAPPED ||
        reg(instance, 4U) != 0U) {
      (void)fprintf(stderr, "refresh row %zu\n", index);
      REQUIRE(0, "other widths, writes and neighbours are refused");
    }
  }
}

/* Authored sizing guest: program 0x52, remap, then try candidate
   configurations until every MiB of one holds its own value and complement.
   It then copies a program to address zero and enters it. */
typedef struct sizing_candidate {
  uint32_t msys;
  uint32_t mib;
} sizing_candidate;

static const sizing_candidate sizing_all[] = {
    {0x1aU, 16U}, {0x49U, 6U}, {0x22U, 3U}, {0x29U, 3U}, {0x09U, 2U}};
static const sizing_candidate sizing_wrong[] = {{0x22U, 3U}, {0x49U, 6U}};

static void build_sizing_image(uint8_t *image,
                               const sizing_candidate *candidates,
                               size_t count) {
  static const uint32_t program[] = {
      0xe3a08633U, /* 0x10 MOV r8, #0x03300000. */
      0xe3a01052U, /* 0x14 MOV r1, #0x52. */
      0xe5881004U, /* 0x18 STR r1, [r8, #4]. */
      0xe3a00000U, /* 0x1c MOV r0, #0. */
      0xe5800000U, /* 0x20 STR r0, [r0]. */
      0xe59f90d4U, /* 0x24 LDR r9, =table. */
      0xe59f70d4U, /* 0x28 LDR r7, =first value. */
      0xe3a0a000U, /* 0x2c MOV r10, #candidates. */
      0xe4991004U, /* 0x30 next candidate: LDR r1, [r9], #4. */
      0xe4992004U, /* 0x34 LDR r2, [r9], #4. */
      0xe5881004U, /* 0x38 STR r1, [r8, #4]. */
      0xe3a03000U, /* 0x3c MOV r3, #0. */
      0xe0874003U, /* 0x40 write: ADD r4, r7, r3. */
      0xe1e05004U, /* 0x44 MVN r5, r4. */
      0xe1a06a03U, /* 0x48 MOV r6, r3, LSL #20. */
      0xe8860030U, /* 0x4c STMIA r6, {r4, r5}. */
      0xe2833001U, /* 0x50 ADD r3, r3, #1. */
      0xe1530002U, /* 0x54 CMP r3, r2. */
      0x1afffff8U, /* 0x58 BNE write. */
      0xe3a03000U, /* 0x5c MOV r3, #0. */
      0xe0874003U, /* 0x60 check: ADD r4, r7, r3. */
      0xe1e05004U, /* 0x64 MVN r5, r4. */
      0xe1a06a03U, /* 0x68 MOV r6, r3, LSL #20. */
      0xe8961800U, /* 0x6c LDMIA r6, {r11, r12}. */
      0xe15b0004U, /* 0x70 CMP r11, r4. */
      0x015c0005U, /* 0x74 CMPEQ r12, r5. */
      0x1a000003U, /* 0x78 BNE failed. */
      0xe2833001U, /* 0x7c ADD r3, r3, #1. */
      0xe1530002U, /* 0x80 CMP r3, r2. */
      0x1afffff5U, /* 0x84 BNE check. */
      0xea000001U, /* 0x88 B found. */
      0xe25aa001U, /* 0x8c failed: SUBS r10, r10, #1. */
      0x1affffe6U, /* 0x90 BNE next candidate. */
      0xe3a01403U, /* 0x94 found: MOV r1, #0x03000000. */
      0xe2811f60U, /* 0x98 ADD r1, r1, #0x180. */
      0xe8b1003cU, /* 0x9c LDMIA r1!, {r2-r5}. */
      0xe8a0003cU, /* 0xa0 STMIA r0!, {r2-r5}. */
      0xe3a0f000U, /* 0xa4 MOV pc, #0. */
  };
  size_t index;
  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0x00U, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, 0x08U, UINT32_C(0x03000010));
  for (index = 0U; index < COUNT_OF(program); index += 1U) {
    put_be32(image, 0x10U + index * 4U, program[index]);
  }
  put_be32(image, 0x2cU, UINT32_C(0xe3a0a000) | (uint32_t)count);
  put_be32(image, 0x100U, UINT32_C(0x03000200));
  put_be32(image, 0x104U, UINT32_C(0x5a000001));
  for (index = 0U; index < 4U; index += 1U) {
    put_be32(image, 0x180U + index * 4U, dram_program[index]);
  }
  for (index = 0U; index < count; index += 1U) {
    put_be32(image, 0x200U + index * 8U, candidates[index].msys);
    put_be32(image, 0x204U + index * 8U, candidates[index].mib);
  }
}

static int export_sizing_fixture(const char *path) {
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_sizing_image(image, sizing_all, COUNT_OF(sizing_all));
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

/* Reaches DRAM with a wrong configuration, for the tracer's negative control. */
static int export_sizing_wrong_fixture(const char *path) {
  uint8_t *image = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_sizing_image(image, sizing_wrong, COUNT_OF(sizing_wrong));
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

static void check_sizing(machine *instance, uint8_t *image,
                         const sizing_candidate *candidates, size_t count,
                         uint32_t msys, uint64_t fault_tick,
                         const char *label) {
  machine_stop stop;
  build_sizing_image(image, candidates, count);
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 1000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED &&
              stop.tick == fault_tick && stop.cpu_address == 8U &&
              reg(instance, 6U) == 0x5aU &&
              word_at(instance, 0U) == dram_program[0] &&
              word_at(instance, 0x03300004U) == msys,
          label);
}

static void test_memory_configuration(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_memory_layout(instance, image);
  test_layout_sweep(instance, image);
  test_dma_layout(instance, image);
  test_player_bus_layout(instance, image);
  test_scanout_layout(instance, image);
  test_refresh_reads(instance, image);
  check_sizing(instance, image, sizing_all, COUNT_OF(sizing_all), 0x29U, 310U,
               "the sizing guest enters DRAM with MSYSBits 0x29");
  check_sizing(instance, image, sizing_wrong, COUNT_OF(sizing_wrong), 0x49U,
               127U, "a failed sizing still enters DRAM and ends with 0x49");
  free(image);
  machine_destroy(instance);
}

/* HDelay, byte-wide NVRAM and the SPORT page operations. A session is an
   access guest that may also call a fill routine, which writes 512 counting
   words from the operation's address. */
#define OP_FILL UINT32_C(0xffffffff)
#define OP_STM3 UINT32_C(0xe8820038) /* STMIA r2, {r3-r5}. */
#define OP_LDM3 UINT32_C(0xe8920038) /* LDMIA r2, {r3-r5}. */
#define OP_LDM2 UINT32_C(0xe8920018) /* LDMIA r2, {r3, r4}. */
#define OP_JUMP UINT32_C(0xe1a0f002) /* MOV pc, r2. */
#define SESSION_BUDGET UINT64_C(100000)
#define HDELAY UINT32_C(0x03400080)
#define NVRAM_BASE UINT32_C(0x03140000)
#define NVRAM_LAST UINT32_C(0x0315fffc)
#define NVRAM_WORDS 32768U
#define SPORT_LATCH(page) (UINT32_C(0x03200000) + (uint32_t)(page) * 4U)
#define SPORT_COLOR UINT32_C(0x03202000)
#define SPORT_FLASH(page) (UINT32_C(0x03204000) + (uint32_t)(page) * 4U)
#define SPORT_ALL UINT32_C(0xffffffff)
#define PAGE(number) (UINT32_C(0x00200000) + (uint32_t)(number) * 2048U)
#define LATCH(page) {OP_LDR(4), SPORT_LATCH(page), 0U}
#define COPY(page) {OP_STR, SPORT_LATCH(page), SPORT_ALL}
#define COLOR(value) {OP_STR, SPORT_COLOR, (value)}
#define FLASH(page) {OP_STR, SPORT_FLASH(page), SPORT_ALL}

static void build_session_image(uint8_t *image, const guest_op *ops,
                                size_t count) {
  static const uint32_t fill[] = {
      0xe3a05c02U, /* 0x800 MOV r5, #512. */
      0xe4823004U, /* STR r3, [r2], #4. */
      0xe2833001U, /* ADD r3, r3, #1. */
      0xe2555001U, /* SUBS r5, r5, #1. */
      0x1afffffbU, /* BNE 0x804. */
      0xe1a0f00eU, /* MOV pc, lr. */
  };
  size_t index;
  build_access_image(image, ops, count);
  for (index = 0U; index < COUNT_OF(fill); index += 1U) {
    put_be32(image, 0x800U + index * 4U, fill[index]);
  }
  for (index = 0U; index < count; index += 1U) {
    uint32_t at = 0x48U + (uint32_t)index * 12U;
    if (ops[index].word == OP_FILL) {
      put_be32(image, at, UINT32_C(0xeb000000) | ((0x800U - (at + 8U)) / 4U));
    }
  }
}

/* Loads and runs a session. A session that completes spins at its end. */
static machine_status run_session(machine *instance, uint8_t *image,
                                  const guest_op *ops, size_t count,
                                  machine_stop *stop) {
  build_session_image(image, ops, count);
  load_fixture(instance, image);
  return machine_advance(instance, SESSION_BUDGET, NULL, NULL, stop);
}

static int session_done(const machine_stop *stop, size_t count) {
  return stop->reason == MACHINE_STATUS_BUDGET &&
         stop->cpu_address == UINT32_C(0x03000040) + (uint32_t)count * 12U;
}

static void run_to_end(machine *instance, uint8_t *image, const guest_op *ops,
                       size_t count, const char *label) {
  machine_stop stop;
  (void)run_session(instance, image, ops, count, &stop);
  REQUIRE(session_done(&stop, count), label);
}

static int page_holds(const machine *instance, uint32_t base, uint32_t first,
                      uint32_t step) {
  uint32_t index;
  for (index = 0U; index < 512U; index += 1U) {
    if (word_at(instance, base + index * 4U) != first + index * step) {
      return 0;
    }
  }
  return 1;
}

/* Seeds the state a refused access could damage, attempts it in the same
   session, and checks the stop, the registers and every inspectable seed. */
static void expect_refused(machine *instance, uint8_t *image,
                           const guest_op *seeds, size_t count,
                           guest_op attempt, machine_status status,
                           machine_stage stage, const char *label) {
  guest_op ops[16];
  machine_stop stop;
  uint32_t at = UINT32_C(0x03000048) + (uint32_t)count * 12U;
  size_t index;
  int okay;
  /* memcpy rejects a null source even for no bytes. */
  if (count != 0U) {
    (void)memcpy(ops, seeds, count * sizeof(seeds[0]));
  }
  ops[count] = attempt;
  okay = run_session(instance, image, ops, count + 1U, &stop) == status &&
         stop.stage == stage && stop.cpu_address == at &&
         reg(instance, 2U) == attempt.address &&
         reg(instance, 3U) == attempt.value && reg(instance, 4U) == 0U &&
         reg(instance, 5U) == 0U;
  for (index = 0U; index < count; index += 1U) {
    uint32_t address = seeds[index].address;
    int nvram = address >= NVRAM_BASE && address <= NVRAM_LAST;
    if (seeds[index].word == OP_FILL) {
      okay &= page_holds(instance, address, seeds[index].value, 1U);
    } else if (seeds[index].word == OP_STR &&
               (nvram || (address >= PAGE(0) && address < PAGE(512)))) {
      okay &= word_at(instance, address) ==
              (nvram ? seeds[index].value & 0xffU : seeds[index].value);
    }
  }
  if (!okay) {
    (void)fprintf(stderr, "attempt %08x at %08x\n", (unsigned)attempt.word,
                  (unsigned)attempt.address);
    REQUIRE(0, label);
  }
}

static void test_hdelay(machine *instance, uint8_t *image) {
  static const guest_op accepted[] = {
      {OP_STR, HDELAY, 0x00U}, {OP_STR, HDELAY, 0xc6U},
      {OP_STR, HDELAY, 0xffU}, REMAP,
      {OP_STR, HDELAY, 0x00U}, {OP_STR, HDELAY, 0xffU},
  };
  static const guest_op refused[] = {
      {OP_STR, HDELAY, 0x100U},
      {OP_STR, HDELAY, 0x800000c6U},
      {OP_LDR(4), HDELAY, 0U},
      {OP_LDRB(4), HDELAY, 0U},
      {OP_STRB, HDELAY, 0U},
  };
  size_t index;
  run_to_end(instance, image, accepted, COUNT_OF(accepted),
             "HDelay accepts a byte value before and after the remap");
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    int load = refused[index].word != OP_STR && refused[index].word != OP_STRB;
    expect_refused(instance, image, NULL, 0U, refused[index],
                   MACHINE_STATUS_DATA_UNMAPPED,
                   load ? MACHINE_STAGE_DATA_READ : MACHINE_STAGE_DATA_WRITE,
                   "HDelay refuses wide values, loads and byte access");
  }
}

static void test_nvram_access(machine *instance, uint8_t *image) {
  static const guest_op words[] = {
      {OP_STR, NVRAM_BASE, 0x12345678U},
      {OP_STR, NVRAM_BASE + 4U, 0x000000abU},
      {OP_STR, NVRAM_LAST, 0xffffff9cU},
      {OP_LDR(4), NVRAM_BASE, 0U},
      {OP_LDR(6), NVRAM_BASE + 4U, 0U},
      {OP_LDR(7), NVRAM_LAST, 0U},
      REMAP,
      {OP_STR, NVRAM_BASE + 8U, 0xaabbccddU},
      {OP_LDR(8), NVRAM_BASE + 8U, 0U},
      {OP_LDR(9), NVRAM_BASE, 0U},
      {0xe8820004U, NVRAM_BASE + 12U, 0U}, /* STMIA r2, {r2}. */
      {0xe8920400U, NVRAM_BASE + 8U, 0U},  /* LDMIA r2, {r10}. */
  };
  /* STMIA r0, {r1-r8} then LDMIA r0, {r7-r14}. */
  static const uint32_t blocks[2] = {0xe88001feU, 0xe8907f80U};
  static const guest_op seeds[] = {
      {OP_STR, NVRAM_BASE, 0x11U},
      {OP_STR, NVRAM_BASE + 4U, 0x22U},
      {OP_STR, NVRAM_LAST - 4U, 0x33U},
      {OP_STR, NVRAM_LAST, 0x44U},
  };
  static const struct {
    guest_op attempt;
    machine_status status;
    machine_stage stage;
  } refused[] = {
      {{OP_LDR(4), NVRAM_BASE - 4U, 0U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {{OP_STR, NVRAM_BASE - 4U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
      {{OP_LDR(4), NVRAM_LAST + 4U, 0U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {{OP_STR, NVRAM_LAST + 4U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
      {{OP_LDRB(4), NVRAM_BASE, 0U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {{OP_LDRB(4), NVRAM_BASE + 3U, 0U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {{OP_STRB, NVRAM_BASE, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
      {{OP_STRB, NVRAM_BASE + 3U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
      {{OP_LDR(4), NVRAM_BASE + 2U, 0U},
       MACHINE_STATUS_DATA_UNALIGNED, MACHINE_STAGE_DATA_READ},
      {{OP_STR, NVRAM_BASE + 1U, 0x55U},
       MACHINE_STATUS_DATA_UNALIGNED, MACHINE_STAGE_DATA_WRITE},
      /* Three registers that run past the end, or start before it. */
      {{OP_STM3, NVRAM_LAST - 4U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
      {{OP_LDM3, NVRAM_LAST - 4U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_READ},
      {{OP_STM3, NVRAM_BASE - 4U, 0x55U},
       MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE},
  };
  uint32_t init[15] = {0};
  machine_stop stop;
  uint32_t number;
  size_t index;

  run_to_end(instance, image, words, COUNT_OF(words),
             "NVRAM word access succeeds before and after the remap");
  REQUIRE(reg(instance, 4U) == 0x78U && reg(instance, 6U) == 0xabU &&
              reg(instance, 7U) == 0x9cU && reg(instance, 8U) == 0xddU &&
              reg(instance, 9U) == 0x78U && reg(instance, 10U) == 0xddU,
          "an NVRAM word load returns the stored low byte");
  REQUIRE(word_at(instance, NVRAM_BASE) == 0x78U &&
              word_at(instance, NVRAM_BASE + 4U) == 0xabU &&
              word_at(instance, NVRAM_BASE + 12U) == 0x0cU &&
              word_at(instance, NVRAM_LAST) == 0x9cU,
          "adjacent, first and last NVRAM words hold their own bytes");

  init[0] = NVRAM_BASE + 0x100U;
  for (number = 1U; number <= 8U; number += 1U) {
    init[number] = 0x1000U * number + 0xc0U + number;
  }
  REQUIRE(run_block(instance, image, init, blocks, 2U, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "eight-register NVRAM block transfers succeed");
  for (number = 0U; number < 8U; number += 1U) {
    REQUIRE(reg(instance, 7U + number) == 0xc1U + number &&
                word_at(instance, NVRAM_BASE + 0x100U + number * 4U) ==
                    0xc1U + number,
            "an NVRAM block round trip keeps the low bytes");
  }

  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    expect_refused(instance, image, seeds, COUNT_OF(seeds),
                   refused[index].attempt, refused[index].status,
                   refused[index].stage,
                   "a refused NVRAM access changes nothing");
  }
}

/* The expected byte after the fill loop stores a mix of the word number. */
static uint32_t nvram_pattern(uint32_t index) {
  uint32_t number = (NVRAM_BASE >> 2U) + index;
  return (number ^ (number >> 8U)) & 0xffU;
}

static void test_nvram_lifetime(machine *instance, uint8_t *image) {
  machine *other = NULL;
  machine_stop stop;
  uint32_t index;
  int written = 1;
  int cleared = 1;
  int apart = 1;

  (void)memset(image, 0, BOOT_IMAGE_SIZE);
  put_be32(image, 0x00U, UINT32_C(0xe59f0038)); /* LDR r0, =first word. */
  put_be32(image, 0x04U, UINT32_C(0xe59f2038)); /* LDR r2, =end. */
  put_be32(image, 0x08U, UINT32_C(0xe1a01120)); /* MOV r1, r0, LSR #2. */
  put_be32(image, 0x0cU, UINT32_C(0xe0211421)); /* EOR r1, r1, r1, LSR #8. */
  put_be32(image, 0x10U, UINT32_C(0xe4801004)); /* STR r1, [r0], #4. */
  put_be32(image, 0x14U, UINT32_C(0xe1500002)); /* CMP r0, r2. */
  put_be32(image, 0x18U, UINT32_C(0x1afffffa)); /* BNE 0x08. */
  put_be32(image, 0x1cU, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, 0x40U, NVRAM_BASE);
  put_be32(image, 0x44U, NVRAM_LAST + 4U);

  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK, "second NVRAM machine");
  if (other == NULL) {
    return;
  }
  load_fixture(instance, image);
  load_fixture(other, image);
  REQUIRE(machine_advance(instance, 2U + 5U * NVRAM_WORDS, NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x1c),
          "the guest writes every NVRAM word");
  for (index = 0U; index < NVRAM_WORDS; index += 1U) {
    written &= word_at(instance, NVRAM_BASE + index * 4U) ==
               nvram_pattern(index);
    apart &= word_at(other, NVRAM_BASE + index * 4U) == 0U;
  }
  REQUIRE(written, "every NVRAM word holds its own byte");
  REQUIRE(apart, "NVRAM is not shared between instances");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK, "NVRAM reset");
  for (index = 0U; index < NVRAM_WORDS; index += 1U) {
    cleared &= word_at(instance, NVRAM_BASE + index * 4U) == 0U;
  }
  REQUIRE(cleared, "a reset clears every NVRAM word");
  machine_destroy(other);
}

static void test_sport_copy(machine *instance, uint8_t *image) {
  /* Latch page 3, change it, then copy the latch to pages 9 and 20. */
  static const guest_op latch[] = {
      {OP_FILL, PAGE(3), 0xa1000000U},
      {OP_STR, PAGE(9) - 4U, 0x11111111U},
      {OP_STR, PAGE(10), 0x22222222U},
      {OP_LDR(4), PAGE(3), 0U},
      LATCH(3),
      {OP_FILL, PAGE(3), 0x55000000U},
      COPY(9),
      COPY(20),
  };
  static const guest_op edges[] = {
      {OP_FILL, PAGE(0), 0xc2000000U},
      LATCH(0),
      COPY(511),
      {OP_FILL, PAGE(511) - 2048U, 0x77000000U},
      LATCH(510),
      COPY(0),
      REMAP,
      LATCH(511),
      COPY(1),
  };
  static const guest_op flash[] = {
      {OP_STR, PAGE(5) - 4U, 0x33333333U},
      {OP_STR, PAGE(6), 0x44444444U},
      COLOR(0x12345678U),
      FLASH(5),
      FLASH(0),
      REMAP,
      FLASH(511),
  };
  /* VRAM moves to 0x00800000; page numbers still count from its start. */
  static const guest_op moved[] = {
      SET_MSYSBITS(0x52U),
      REMAP,
      {OP_FILL, 0x00800000U + 3U * 2048U, 0xd3000000U},
      LATCH(3),
      COPY(9),
      COLOR(0xfedcba98U),
      FLASH(11),
  };

  run_to_end(instance, image, latch, COUNT_OF(latch), "SPORT latch and copy");
  REQUIRE(reg(instance, 4U) == 0U, "a SPORT page load returns zero");
  REQUIRE(page_holds(instance, PAGE(9), 0xa1000000U, 1U) &&
              page_holds(instance, PAGE(20), 0xa1000000U, 1U),
          "copies hold the page as it was when latched");
  REQUIRE(page_holds(instance, PAGE(3), 0x55000000U, 1U) &&
              word_at(instance, PAGE(9) - 4U) == 0x11111111U &&
              word_at(instance, PAGE(10)) == 0x22222222U,
          "a page copy stays inside its destination");

  run_to_end(instance, image, edges, COUNT_OF(edges), "SPORT edge pages");
  REQUIRE(page_holds(instance, PAGE(0), 0x77000000U, 1U) &&
              page_holds(instance, PAGE(511), 0xc2000000U, 1U) &&
              page_holds(instance, PAGE(1), 0xc2000000U, 1U),
          "pages 0 and 511 work as source and destination");

  run_to_end(instance, image, flash, COUNT_OF(flash), "SPORT color flash");
  REQUIRE(page_holds(instance, PAGE(5), 0x12345678U, 0U) &&
              page_holds(instance, PAGE(0), 0x12345678U, 0U) &&
              page_holds(instance, PAGE(511), 0x12345678U, 0U),
          "a flash fills its page with the color");
  REQUIRE(word_at(instance, PAGE(5) - 4U) == 0x33333333U &&
              word_at(instance, PAGE(6)) == 0x44444444U &&
              word_at(instance, PAGE(1)) == 0U &&
              word_at(instance, PAGE(511) - 4U) == 0U,
          "a flash fills exactly one page");

  run_to_end(instance, image, moved, COUNT_OF(moved), "SPORT under 0x52");
  REQUIRE(page_holds(instance, 0x00800000U + 9U * 2048U, 0xd3000000U, 1U) &&
              page_holds(instance, 0x00800000U + 11U * 2048U, 0xfedcba98U, 0U),
          "SPORT pages do not depend on MSYSBits");
}

static void test_sport_refusals(machine *instance, uint8_t *image) {
  static const guest_op bare[] = {
      {OP_FILL, PAGE(2), 0x0a000000U},
      {OP_FILL, PAGE(7), 0x0b000000U},
  };
  static const guest_op ready[] = {
      {OP_FILL, PAGE(2), 0x0a000000U},
      {OP_FILL, PAGE(7), 0x0b000000U},
      {OP_STR, PAGE(0), 0x0c000000U},
      {OP_LDR(6), SPORT_LATCH(2), 0U},
      COLOR(0x5a5a5a5aU),
  };
  static const struct {
    guest_op attempt;
    machine_status status;
    machine_stage stage;
  } refused[] = {
#define REFUSED_LOAD(word, address)                                           \
  {{(word), (address), 0U}, MACHINE_STATUS_DATA_UNMAPPED,                     \
   MACHINE_STAGE_DATA_READ}
#define REFUSED_STORE(word, address, value)                                   \
  {{(word), (address), (value)}, MACHINE_STATUS_DATA_UNMAPPED,                \
   MACHINE_STAGE_DATA_WRITE}
      REFUSED_STORE(OP_STR, SPORT_LATCH(7), 0U),
      REFUSED_STORE(OP_STR, SPORT_LATCH(7), 0xffff0000U),
      REFUSED_STORE(OP_STR, SPORT_FLASH(7), 0U),
      REFUSED_STORE(OP_STR, SPORT_FLASH(7), 0x0000ffffU),
      REFUSED_LOAD(OP_LDR(4), SPORT_LATCH(512)),
      REFUSED_STORE(OP_STR, SPORT_LATCH(512), SPORT_ALL),
      REFUSED_STORE(OP_STR, SPORT_COLOR + 4U, SPORT_ALL),
      REFUSED_STORE(OP_STR, SPORT_FLASH(512), SPORT_ALL),
      REFUSED_LOAD(OP_LDR(4), SPORT_COLOR),
      REFUSED_LOAD(OP_LDR(4), SPORT_FLASH(7)),
      REFUSED_LOAD(OP_LDRB(4), SPORT_LATCH(7)),
      REFUSED_STORE(OP_STRB, SPORT_LATCH(7), 0xffU),
      REFUSED_STORE(OP_STRB, SPORT_COLOR, 0xffU),
      REFUSED_STORE(OP_STRB, SPORT_FLASH(7), 0xffU),
      REFUSED_LOAD(OP_LDM3, SPORT_LATCH(7)),
      REFUSED_STORE(OP_STM3, SPORT_LATCH(7), SPORT_ALL),
      REFUSED_STORE(OP_STM3, SPORT_COLOR, SPORT_ALL),
      REFUSED_STORE(OP_STM3, SPORT_FLASH(7), SPORT_ALL),
      {{OP_LDR(4), SPORT_LATCH(7) + 2U, 0U}, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_READ},
      {{OP_JUMP, SPORT_LATCH(7), 0U}, MACHINE_STATUS_FETCH_UNMAPPED,
       MACHINE_STAGE_FETCH},
  };
  static const guest_op copy = COPY(7);
  static const guest_op flash = FLASH(7);
  size_t index;

  expect_refused(instance, image, bare, COUNT_OF(bare), copy,
                 MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE,
                 "a copy before any latch is refused");
  expect_refused(instance, image, bare, COUNT_OF(bare), flash,
                 MACHINE_STATUS_DATA_UNMAPPED, MACHINE_STAGE_DATA_WRITE,
                 "a flash before any color is refused");
  for (index = 0U; index < COUNT_OF(refused); index += 1U) {
    guest_op attempt = refused[index].attempt;
    machine_stop stop;
    if (refused[index].stage == MACHINE_STAGE_FETCH) {
      guest_op ops[6];
      (void)memcpy(ops, ready, sizeof(ready));
      ops[5] = attempt;
      REQUIRE(run_session(instance, image, ops, 6U, &stop) ==
                      MACHINE_STATUS_FETCH_UNMAPPED &&
                  stop.stage == MACHINE_STAGE_FETCH &&
                  stop.cpu_address == attempt.address &&
                  page_holds(instance, PAGE(7), 0x0b000000U, 1U),
              "a fetch from the latch range is unmapped");
      continue;
    }
    expect_refused(instance, image, ready, COUNT_OF(ready), attempt,
                   refused[index].status, refused[index].stage,
                   "a refused SPORT access changes nothing");
  }
}

/* The latch and color belong to one instance and are lost on reset. */
static void test_sport_lifetime(machine *instance, uint8_t *image) {
  static const guest_op mine[] = {
      {OP_STR, PAGE(2), 0x0a0a0a0aU},
      LATCH(2),
      COLOR(0x0c0c0c0cU),
      COPY(9),
      FLASH(11),
  };
  static const guest_op theirs[] = {
      {OP_STR, PAGE(2), 0x0b0b0b0bU},
      LATCH(2),
      COLOR(0x0d0d0d0dU),
  };
  static const guest_op copy[] = {COPY(9)};
  static const guest_op flash[] = {FLASH(9)};
  static const guest_op peek[] = {
      {OP_STR, PAGE(2), 0xaaaa0002U},
      {OP_STR, PAGE(3), 0xbbbb0003U},
      LATCH(2),
      COPY(9),
  };
  machine *other = NULL;
  uint8_t *second = (uint8_t *)calloc(BOOT_IMAGE_SIZE, (size_t)1);
  machine_stop stop;
  uint32_t value;

  REQUIRE(second != NULL && machine_create(&other) == MACHINE_STATUS_OK,
          "second SPORT machine");
  if (second == NULL || other == NULL) {
    free(second);
    machine_destroy(other);
    return;
  }

  /* Both load before either runs, so a shared latch or color would show. */
  build_session_image(image, mine, COUNT_OF(mine));
  build_session_image(second, theirs, COUNT_OF(theirs));
  load_fixture(instance, image);
  load_fixture(other, second);
  REQUIRE(machine_advance(instance, 10U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              machine_advance(other, 10U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              machine_advance(instance, 6U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, PAGE(9)) == 0x0a0a0a0aU &&
              word_at(instance, PAGE(11)) == 0x0c0c0c0cU,
          "the latch and color are not shared between instances");

  /* The other machine is loaded before this one latches anything. */
  build_session_image(image, theirs, COUNT_OF(theirs));
  load_fixture(instance, image);
  build_session_image(second, copy, COUNT_OF(copy));
  load_fixture(other, second);
  REQUIRE(machine_advance(instance, 10U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              machine_advance(other, 4U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED,
          "another instance's latch does not permit a copy");
  build_session_image(image, theirs, COUNT_OF(theirs));
  load_fixture(instance, image);
  build_session_image(second, flash, COUNT_OF(flash));
  load_fixture(other, second);
  REQUIRE(machine_advance(instance, 10U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              machine_advance(other, 4U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_DATA_UNMAPPED,
          "another instance's color does not permit a flash");

  run_to_end(instance, image, theirs, COUNT_OF(theirs), "latch and color set");
  REQUIRE(run_session(instance, image, copy, 1U, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "a reset forgets the latch");
  run_to_end(instance, image, theirs, COUNT_OF(theirs), "latch and color set");
  REQUIRE(run_session(instance, image, flash, 1U, &stop) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "a reset forgets the color");

  /* Inspection is pure: it neither reads nor reloads the latch. */
  build_session_image(image, peek, COUNT_OF(peek));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 10U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "latch page 2");
  REQUIRE(machine_inspect_word(instance, SPORT_LATCH(3), &value) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "inspecting the latch range is unmapped");
  REQUIRE(machine_advance(instance, 3U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              word_at(instance, PAGE(9)) == 0xaaaa0002U,
          "inspection leaves the latch as it was");
  free(second);
  machine_destroy(other);
}

enum { TIMER_WORDS = 32, STORED_OPS = TIMER_WORDS + 3 };

/* The words the stored register guest writes: every timer word, then CSysBits,
   VInt1 and slack, each with its own value. */
static void stored_register_ops(guest_op ops[STORED_OPS]) {
  uint32_t index;
  for (index = 0U; index < (uint32_t)TIMER_WORDS; index += 1U) {
    ops[index] = (guest_op){OP_STR, 0x03400100U + index * 4U,
                            0x8001U + index * 0x101U};
  }
  ops[TIMER_WORDS] = (guest_op){OP_STR, 0x03400004U, 0x00abcdefU};
  ops[TIMER_WORDS + 1] = (guest_op){OP_STR, 0x0340000cU, 0x5a5U};
  ops[TIMER_WORDS + 2] = (guest_op){OP_STR, 0x03400220U, 0x2a5U};
}

static int stored_words_read(const machine *instance,
                             const guest_op ops[STORED_OPS], int written) {
  size_t index;
  int okay = 1;
  for (index = 0U; index < (size_t)STORED_OPS; index += 1U) {
    uint32_t value = 0xffffffffU;
    okay &= machine_inspect_word(instance, ops[index].address, &value) ==
                MACHINE_STATUS_OK &&
            value == (written ? ops[index].value : 0U);
  }
  return okay;
}

static void test_stored_lifetime(machine *instance, uint8_t *image) {
  machine *other = NULL;
  guest_op ops[STORED_OPS];
  stored_register_ops(ops);
  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK,
          "second stored register machine");
  if (other == NULL) {
    return;
  }
  build_access_image(image, ops, COUNT_OF(ops));
  load_fixture(other, image);
  run_ops(instance, image, ops, COUNT_OF(ops));
  REQUIRE(stored_words_read(instance, ops, 1),
          "every stored word holds its own value at once");
  REQUIRE(stored_words_read(other, ops, 0),
          "stored words are private to one instance");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              stored_words_read(instance, ops, 0),
          "a reset clears every stored word");
  run_ops(instance, image, ops, COUNT_OF(ops));
  load_fixture(instance, image);
  REQUIRE(stored_words_read(instance, ops, 0),
          "a reload clears every stored word");
  machine_destroy(other);
}

/* A word access that must stop: loads leave r4 as the ROM word put it. */
static void require_word_stops(machine *instance, uint8_t *image,
                               guest_op attempt, machine_stage stage) {
  guest_op ops[2] = {{OP_LDR(4), 0x03000000U, 0U}, {0U, 0U, 0U}};
  machine_stop stop;
  ops[1] = attempt;
  build_access_image(image, ops, COUNT_OF(ops));
  load_fixture(instance, image);
  if (machine_advance(instance, 7U, NULL, NULL, &stop) !=
          MACHINE_STATUS_DATA_UNMAPPED ||
      stop.stage != stage || reg(instance, 4U) != 0xe59ff000U) {
    (void)fprintf(stderr, "word %08x address %08x\n", (unsigned)attempt.word,
                  (unsigned)attempt.address);
    REQUIRE(0, "an access that was not added stops with a bus diagnostic");
  }
}

/* A byte store of 3 that must stop and leave the word at expected. A nonzero
   seed is first stored at seed_address. The seed 5 and the byte differ under
   overwrite, AND, OR and AND NOT. */
#define BYTE_SEED 0x00000005U
#define BYTE_ATTEMPT 0x00000003U

static void require_byte_store_keeps(machine *instance, uint8_t *image,
                                     uint32_t address, uint32_t seed_address,
                                     uint32_t expected) {
  guest_op ops[3];
  size_t count = 0U;
  machine_stop stop;
  if (seed_address != 0U) {
    ops[count++] = (guest_op){OP_STR, seed_address, BYTE_SEED};
  }
  ops[count++] = (guest_op){OP_LDR(4), 0x03000000U, 0U};
  ops[count++] = (guest_op){OP_STRB, address, BYTE_ATTEMPT};
  build_access_image(image, ops, count);
  load_fixture(instance, image);
  if (machine_advance(instance, 1U + 3U * count, NULL, NULL, &stop) !=
          MACHINE_STATUS_DATA_UNMAPPED ||
      stop.stage != MACHINE_STAGE_DATA_WRITE ||
      reg(instance, 4U) != 0xe59ff000U ||
      word_at(instance, address) != expected) {
    (void)fprintf(stderr, "byte store address %08x\n", (unsigned)address);
    REQUIRE(0, "a refused byte store stops and changes no word");
  }
}

static void test_stored_refusals(machine *instance, uint8_t *image) {
  static const uint32_t neighbours[] = {
      0x0330001cU, 0x03300024U, 0x03400008U, 0x03400050U, 0x03400060U,
      0x03400064U, 0x03400070U, 0x034000fcU, 0x03400180U, 0x03400210U,
      0x03400224U, 0x0340bffcU, 0x0340c008U,
  };
  static const uint32_t singles[] = {
      0x03300020U, 0x03400000U, 0x03400004U,
      0x0340000cU, 0x03400220U, 0x0340c004U,
  };
  uint32_t added[COUNT_OF(singles) + TIMER_WORDS];
  size_t index;
  for (index = 0U; index < COUNT_OF(neighbours); index += 1U) {
    require_word_stops(instance, image,
                       (guest_op){OP_LDR(4), neighbours[index], 0U},
                       MACHINE_STAGE_DATA_READ);
    require_word_stops(instance, image,
                       (guest_op){OP_STR, neighbours[index], 0U},
                       MACHINE_STAGE_DATA_WRITE);
  }
  for (index = 0U; index < COUNT_OF(added); index += 1U) {
    added[index] =
        index < COUNT_OF(singles)
            ? singles[index]
            : 0x03400100U + (uint32_t)(index - COUNT_OF(singles)) * 4U;
  }
  for (index = 0U; index < COUNT_OF(added); index += 1U) {
    require_word_stops(instance, image,
                       (guest_op){OP_LDRB(4), added[index], 0U},
                       MACHINE_STAGE_DATA_READ);
    /* The abort bits and Uncle words hold only zero, and the revision is
       read only. None of them can be seeded. */
    if (added[index] == 0x03300020U || added[index] == 0x0340c004U) {
      require_byte_store_keeps(instance, image, added[index], 0U, 0U);
    } else if (added[index] == 0x03400000U) {
      require_byte_store_keeps(instance, image, added[index], 0U, 0x02020000U);
    } else {
      require_byte_store_keeps(instance, image, added[index], added[index],
                               BYTE_SEED);
    }
  }
}

static void test_clio_revision(machine *instance, uint8_t *image) {
  static const guest_op read[] = {{OP_LDR(4), 0x03400000U, 0U}};
  run_ops(instance, image, read, COUNT_OF(read));
  REQUIRE(reg(instance, 4U) == 0x02020000U, "the CLIO revision reads");
  require_word_stops(instance, image,
                     (guest_op){OP_STR, 0x03400000U, 0x02020000U},
                     MACHINE_STAGE_DATA_WRITE);
  REQUIRE(word_at(instance, 0x03400000U) == 0x02020000U,
          "the CLIO revision cannot be written");
}

/* One access after r4 takes a ROM word: nonzero if it stops as unmapped at
   the stage and leaves r4 alone. */
static int access_stops(machine *instance, uint8_t *image, guest_op attempt,
                        machine_stage stage) {
  guest_op ops[2] = {{OP_LDR(4), 0x03000000U, 0U}, {0U, 0U, 0U}};
  machine_stop stop;
  ops[1] = attempt;
  build_access_image(image, ops, COUNT_OF(ops));
  load_fixture(instance, image);
  return machine_advance(instance, 7U, NULL, NULL, &stop) ==
             MACHINE_STATUS_DATA_UNMAPPED &&
         stop.stage == stage && reg(instance, 4U) == 0xe59ff000U;
}

/* The card ID word below the Uncle word reads zero and takes no write. */
static void test_clio_uncle_id(machine *instance, uint8_t *image) {
  static const guest_op read[] = {
      {OP_LDR(4), 0x03000000U, 0U},
      {OP_LDR(4), 0x0340c000U, 0U},
  };
  static const guest_op block[] = {
      {OP_LDR(4), 0x03000000U, 0U},
      {OP_LDM2, 0x0340c000U, 0x55U},
  };
  static const guest_op branch[] = {{OP_JUMP, 0x0340c000U, 0U}};
  machine_stop stop;
  static const guest_op uncle_bits[] = {
      {OP_STR, 0x0340c004U, 0U},
      {OP_LDR(4), 0x03000000U, 0U},
      {OP_LDR(4), 0x0340c004U, 0U},
  };
  run_ops(instance, image, read, COUNT_OF(read));
  REQUIRE(reg(instance, 4U) == 0U,
          "0x0340c000 reads zero over a nonzero register");
  /* A stored word would refuse the nonzero value too, but not zero. */
  REQUIRE(access_stops(instance, image, (guest_op){OP_STR, 0x0340c000U, 0U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340c000 refuses a word write of zero");
  REQUIRE(access_stops(instance, image, (guest_op){OP_STR, 0x0340c000U, 5U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340c000 refuses a word write of a nonzero value");
  REQUIRE(access_stops(instance, image,
                       (guest_op){OP_LDRB(4), 0x0340c000U, 0U},
                       MACHINE_STAGE_DATA_READ),
          "0x0340c000 refuses a byte read");
  REQUIRE(access_stops(instance, image, (guest_op){OP_STRB, 0x0340c000U, 3U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340c000 refuses a byte write");
  REQUIRE(access_stops(instance, image, (guest_op){OP_STM3, 0x0340c000U, 0U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340c000 refuses a block store");
  run_ops(instance, image, block, COUNT_OF(block));
  REQUIRE(reg(instance, 3U) == 0U && reg(instance, 4U) == 0U,
          "a block load reads zero from 0x0340c000 and 0x0340c004");
  /* Device words are fetched like any word: two zero words run, and the
     fetch past them stops. */
  build_access_image(image, branch, COUNT_OF(branch));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 16U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_FETCH_UNMAPPED &&
              stop.stage == MACHINE_STAGE_FETCH && stop.tick == 6U &&
              stop.cpu_address == UINT32_C(0x0340c008),
          "a branch to 0x0340c000 runs on and stops at 0x0340c008");
  REQUIRE(access_stops(instance, image,
                       (guest_op){OP_LDR(4), 0x0340bffcU, 0U},
                       MACHINE_STAGE_DATA_READ),
          "0x0340bffc, below 0x0340c000, refuses a load");
  REQUIRE(access_stops(instance, image, (guest_op){OP_STR, 0x0340bffcU, 0U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340bffc, below 0x0340c000, refuses a store");
  REQUIRE(access_stops(instance, image,
                       (guest_op){OP_LDR(4), 0x0340c008U, 0U},
                       MACHINE_STAGE_DATA_READ),
          "0x0340c008, above 0x0340c000, refuses a load");
  REQUIRE(access_stops(instance, image, (guest_op){OP_STR, 0x0340c008U, 0U},
                       MACHINE_STAGE_DATA_WRITE),
          "0x0340c008, above 0x0340c000, refuses a store");
  run_ops(instance, image, uncle_bits, COUNT_OF(uncle_bits));
  REQUIRE(reg(instance, 4U) == 0U,
          "0x0340c004, beside 0x0340c000, takes zero and reads it");
}

/* Every one of the 32 bits, alone on top of the three accepted ones. */
static void test_mctl_bits(machine *instance, uint8_t *image) {
  unsigned bit;
  for (bit = 0U; bit < 32U; bit += 1U) {
    uint32_t value = UINT32_C(1) << bit;
    int accepted = bit == 13U || bit == 14U || bit == 16U;
    machine_stop stop;
    build_store_pair(image, 0x03300008U, 0x00016000U, value);
    load_fixture(instance, image);
    if (machine_advance(instance, 5U, NULL, NULL, &stop) !=
            (accepted ? MACHINE_STATUS_BUDGET : MACHINE_STATUS_DATA_UNMAPPED) ||
        word_at(instance, 0x03300008U) != (accepted ? value : 0x00016000U)) {
      (void)fprintf(stderr, "MCTL bit %u\n", bit);
      REQUIRE(0, "MCTL accepts bits 13, 14 and 16 only");
    }
  }
}

/* Timers never count. Timer n gets control nibble n, so each control bit is
   also set on its own, whichever of them enables counting. */
static void test_timer_holds(machine *instance, uint8_t *image) {
  guest_op ops[TIMER_WORDS + 2];
  machine_stop stop;
  uint32_t index;
  int okay;
  for (index = 0U; index < (uint32_t)TIMER_WORDS; index += 1U) {
    ops[index] =
        (guest_op){OP_STR, 0x03400100U + index * 4U, 0x1234U + index};
  }
  ops[TIMER_WORDS] = (guest_op){OP_STR, 0x03400200U, 0x76543210U};
  ops[TIMER_WORDS + 1] = (guest_op){OP_STR, 0x03400208U, 0xfedcba98U};
  run_ops(instance, image, ops, COUNT_OF(ops));
  okay = machine_advance(instance, 500000U, NULL, NULL, &stop) ==
             MACHINE_STATUS_BUDGET &&
         word_at(instance, 0x03400200U) == 0x76543210U &&
         word_at(instance, 0x03400208U) == 0xfedcba98U;
  for (index = 0U; index < (uint32_t)TIMER_WORDS; index += 1U) {
    okay &= word_at(instance, ops[index].address) == ops[index].value;
  }
  REQUIRE(okay, "no timer word changes under any control setting");
}

/* The interrupt mask and timer control banks: set address, clear address. */
enum { SET_CLEAR_BANKS = 4 };

static const uint32_t set_clear_pairs[SET_CLEAR_BANKS][2] = {
    {0x03400048U, 0x0340004cU},
    {0x03400068U, 0x0340006cU},
    {0x03400200U, 0x03400204U},
    {0x03400208U, 0x0340020cU},
};

static int banks_read(const machine *instance, const uint32_t *expected) {
  unsigned bank;
  unsigned side;
  for (bank = 0U; bank < (unsigned)SET_CLEAR_BANKS; bank += 1U) {
    for (side = 0U; side < 2U; side += 1U) {
      uint32_t value = 0U;
      if (machine_inspect_word(instance, set_clear_pairs[bank][side],
                               &value) != MACHINE_STATUS_OK ||
          value != (expected == NULL ? 0U : expected[bank])) {
        return 0;
      }
    }
  }
  return 1;
}

static void test_set_clear_results(machine *instance, uint8_t *image) {
  unsigned bank;
  for (bank = 0U; bank < (unsigned)SET_CLEAR_BANKS; bank += 1U) {
    const guest_op ops[] = {
        {OP_STR, set_clear_pairs[bank][0], 0x00000005U},
        {OP_STR, set_clear_pairs[bank][0], 0x80000002U},
        {OP_STR, set_clear_pairs[bank][1], 0x00000001U},
        {OP_LDR(4), set_clear_pairs[bank][0], 0U},
        {OP_LDR(5), set_clear_pairs[bank][1], 0U},
    };
    run_ops(instance, image, ops, COUNT_OF(ops));
    REQUIRE(reg(instance, 4U) == 0x80000006U &&
                reg(instance, 5U) == 0x80000006U,
            "a bank sets, clears and reads at both its addresses");
  }
}

static void test_set_clear_lifetime(machine *instance, uint8_t *image) {
  static const uint32_t expected[SET_CLEAR_BANKS] = {
      0x11111111U, 0x22222222U, 0x44444444U, 0x88888888U};
  guest_op ops[SET_CLEAR_BANKS];
  machine *other = NULL;
  unsigned bank;
  for (bank = 0U; bank < (unsigned)SET_CLEAR_BANKS; bank += 1U) {
    ops[bank] =
        (guest_op){OP_STR, set_clear_pairs[bank][0], expected[bank]};
  }
  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK,
          "second set and clear machine");
  if (other == NULL) {
    return;
  }
  build_access_image(image, ops, COUNT_OF(ops));
  load_fixture(other, image);
  run_ops(instance, image, ops, COUNT_OF(ops));
  REQUIRE(banks_read(instance, expected), "the four banks do not alias");
  REQUIRE(banks_read(other, NULL), "the banks are private to one instance");
  REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
              banks_read(instance, NULL),
          "a reset clears every bank");
  run_ops(instance, image, ops, COUNT_OF(ops));
  load_fixture(instance, image);
  REQUIRE(banks_read(instance, NULL), "a reload clears every bank");
  machine_destroy(other);
}

/* No source is pending and no timer counts, with IRQ and FIQ enabled. */
static void test_set_clear_inert(machine *instance, uint8_t *image) {
  static const guest_op ops[] = {
      {OP_STR, 0x03400048U, 0xffffffffU},
      {OP_STR, 0x03400068U, 0xffffffffU},
      {OP_STR, 0x03400100U, 0x00001234U},
      {OP_STR, 0x03400200U, 0xffffffffU},
      {OP_STR, 0x03400208U, 0xffffffffU},
      {OP_LDR(4), 0x03400040U, 0U}, /* Not cleared first. */
  };
  size_t end = 0x40U + COUNT_OF(ops) * 12U;
  machine_stop stop;
  build_access_image(image, ops, COUNT_OF(ops));
  put_be32(image, end, UINT32_C(0xe321f013));      /* MSR CPSR_c, #0x13. */
  put_be32(image, end + 4U, UINT32_C(0xeafffffe)); /* B . */
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 500000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == 0x03000000U + (uint32_t)end + 4U,
          "an enabled guest with no pending source is never interrupted");
  REQUIRE(reg(instance, 4U) == 0U &&
              word_at(instance, 0x03400040U) == 0U &&
              word_at(instance, 0x03400100U) == 0x1234U &&
              word_at(instance, 0x03400048U) == 0xffffffffU &&
              word_at(instance, 0x03400068U) == 0xffffffffU,
          "no interrupt pends, no timer counts and the masks hold");
}

/* Builds the completed-sector bit-29 fixture. cpsr is the MSR CPSR_c value and
   mask_bits is written to mask bank 0 (zero leaves both sources masked). The
   caller owns the provider so the machine's sector context stays valid. */
static machine *sector_fiq_machine(uint8_t *image, uint32_t cpsr,
                                   uint32_t mask_bits,
                                   block_provider *provider) {
  guest_op ops[16];
  size_t count = 0U;
  machine *instance = NULL;
  ops[count++] = (guest_op)SET_MSYSBITS(0x52U);
  ops[count++] = (guest_op)REMAP;
  /* The remap switches the low overlay to DRAM, so write the FIQ vector there. */
  ops[count++] = (guest_op){OP_STR, 0x1cU, UINT32_C(0xeafffffe)};
  if (mask_bits != 0U) {
    ops[count++] = (guest_op){OP_STR, 0x03400048U, mask_bits};
  }
  ops[count++] = (guest_op){cpsr, 0U, 0U};
  ops[count++] = (guest_op){UINT32_C(0xe10f4000), 0U, 0U}; /* MRS r4, CPSR. */
  ops[count++] = (guest_op){OP_STRB, 0x03400500U, 0U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 0x10U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 0U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 0U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 0U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 1U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 0U};
  ops[count++] = (guest_op){OP_STRB, 0x03400580U, 1U};
  ops[count++] = (guest_op){OP_STR, 0x03300540U, 0x400000U};
  ops[count++] = (guest_op){OP_STR, 0x03300544U, 2048U};
  build_access_image(image, ops, count);
  put_be32(image, 0x1cU, UINT32_C(0xeafffffe)); /* B . at the FIQ vector. */
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_attach_media(instance, 2048U, provide_block, provider) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  load_fixture(instance, image);
  return instance;
}

/* The guest loop address for the sector fixture with or without the mask op. */
static uint32_t sector_fiq_loop(uint32_t mask_bits) {
  size_t count = mask_bits != 0U ? 16U : 15U;
  return 0x03000040U + (uint32_t)count * 12U;
}

/* FIQ-01: a completed sector read raises bit 29; with mask bank 0 bit 29 set
   and F clear, the next boundary enters FIQ at 0x1c and the pending bit stays
   set because entry does not acknowledge. */
static void test_pending_is_delivered(uint8_t *image) {
  block_provider provider = {0U};
  machine *instance =
      sector_fiq_machine(image, UINT32_C(0xe321f013), 0x20000000U, &provider);
  machine_stop stop;
  REQUIRE(instance != NULL, "pending-delivery machine and media");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 500000U, NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE &&
              reg(instance, 4U) == 0x13U &&
              word_at(instance, 0x03400040U) == 0x20000000U &&
              word_at(instance, 0x03400048U) == 0x20000000U,
          "a source pends with its mask bit and the CPU enabled");
  REQUIRE(stop.cpu_address == 0x1cU,
          "a pending unmasked source is delivered at the FIQ vector");
  machine_destroy(instance);
}

/* FIQ-01: the F-set and mask-bank-0-clear negatives stay in the guest loop and
   keep the pending bit. */
static void test_fiq_delivery_gates(uint8_t *image) {
  block_provider provider = {0U};
  machine *instance;
  machine_stop stop;
  instance =
      sector_fiq_machine(image, UINT32_C(0xe321f053), 0x20000000U, &provider);
  REQUIRE(instance != NULL, "F-set gate machine and media");
  if (instance != NULL) {
    REQUIRE(machine_advance(instance, 500000U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE &&
                word_at(instance, 0x03400040U) == 0x20000000U,
            "an F-set source pends and is not delivered");
    REQUIRE(stop.cpu_address == sector_fiq_loop(0x20000000U),
            "an F-set source stays in the guest loop");
    machine_destroy(instance);
  }
  provider = (block_provider){0U};
  instance = sector_fiq_machine(image, UINT32_C(0xe321f013), 0U, &provider);
  REQUIRE(instance != NULL, "mask-clear gate machine and media");
  if (instance != NULL) {
    REQUIRE(machine_advance(instance, 500000U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_BUDGET &&
                machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE &&
                word_at(instance, 0x03400040U) == 0x20000000U,
            "a mask-bank-0-clear source pends and is not delivered");
    REQUIRE(stop.cpu_address == sector_fiq_loop(0U),
            "a mask-bank-0-clear source stays in the guest loop");
    machine_destroy(instance);
  }
}

static void test_set_clear_refusals(machine *instance, uint8_t *image) {
  unsigned bank;
  unsigned side;
  for (bank = 0U; bank < (unsigned)SET_CLEAR_BANKS; bank += 1U) {
    for (side = 0U; side < 2U; side += 1U) {
      uint32_t address = set_clear_pairs[bank][side];
      require_word_stops(instance, image,
                         (guest_op){OP_LDRB(4), address, 0U},
                         MACHINE_STAGE_DATA_READ);
      require_byte_store_keeps(instance, image, address,
                               set_clear_pairs[bank][0], BYTE_SEED);
    }
  }
}

static void test_clio_set_clear(void) {
  machine *instance;
  uint8_t *image;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_set_clear_results(instance, image);
  test_set_clear_lifetime(instance, image);
  test_set_clear_inert(instance, image);
  test_pending_is_delivered(image);
  test_fiq_delivery_gates(image);
  test_set_clear_refusals(instance, image);
  free(image);
  machine_destroy(instance);
}

static void test_stored_registers(void) {
  machine *instance;
  uint8_t *image;

  test_clio_config_word(0x03300020U, 0U, 0U, 1U); /* Abort bits. */
  test_clio_config_word(0x0340c004U, 0U, 0U, 1U);
  test_clio_config_word(0x03400004U, 0x00ffffffU, 0x00ffffffU, 0x01000000U);
  test_clio_config_word(0x0340000cU, 0x7ffU, 0x7ffU, 0x800U);
  test_clio_config_word(0x03400220U, 0x3ffU, 0x3ffU, 0x400U);
  test_clio_config_word(0x03400100U, 0xffffU, 0xffffU, 0x10000U);
  test_clio_config_word(0x0340017cU, 0xffffU, 0xffffU, 0x10000U);
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_stored_lifetime(instance, image);
  test_stored_refusals(instance, image);
  test_clio_revision(instance, image);
  test_clio_uncle_id(instance, image);
  test_mctl_bits(instance, image);
  test_timer_holds(instance, image);
  free(image);
  machine_destroy(instance);
}

/* The fence words are stored and read back only. */
enum { FENCE_WORDS = 4 };

static const uint32_t fences[FENCE_WORDS] = {0x03300218U, 0x0330021cU,
                                             0x03300238U, 0x0330023cU};

static int fences_read(const machine *instance, const uint32_t *expected) {
  unsigned index;
  int okay = 1;
  for (index = 0U; index < (unsigned)FENCE_WORDS; index += 1U) {
    okay &= word_at(instance, fences[index]) == expected[index];
  }
  return okay;
}

static void test_fence_words(void) {
  static const uint32_t zero[FENCE_WORDS] = {0U, 0U, 0U, 0U};
  static const uint32_t ones[FENCE_WORDS] = {0xffffffffU, 0xffffffffU,
                                             0xffffffffU, 0xffffffffU};
  static const uint32_t pattern[FENCE_WORDS] = {0x00200100U, 0x00200ffcU,
                                                0x5aa5c33cU, 0x80000001U};
  static const uint32_t neighbours[] = {0x03300214U, 0x03300220U,
                                        0x03300234U, 0x03300240U};
  machine *instance;
  machine *other = NULL;
  uint8_t *image;
  guest_op ops[2 * FENCE_WORDS + 2];
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  for (index = 0U; index < (size_t)FENCE_WORDS; index += 1U) {
    ops[index] = (guest_op){OP_STR, fences[index], 0xffffffffU};
    ops[index + FENCE_WORDS] =
        (guest_op){OP_STR, fences[index], pattern[index]};
  }
  /* Enable the fences in MADAM control, then store inside the range the first
     pair of values names. */
  ops[2 * FENCE_WORDS] = (guest_op){OP_STR, 0x03300008U, 0x00010000U};
  ops[2 * FENCE_WORDS + 1] = (guest_op){OP_STR, 0x00200104U, 0xfeedfaceU};
  REQUIRE(machine_create(&other) == MACHINE_STATUS_OK,
          "second fence machine");
  if (other != NULL) {
    build_access_image(image, ops, COUNT_OF(ops));
    load_fixture(instance, image);
    load_fixture(other, image);
    REQUIRE(fences_read(instance, zero), "every fence word resets to zero");
    run_ops(instance, image, ops, FENCE_WORDS);
    REQUIRE(fences_read(instance, ones), "a fence word holds a full word");
    run_ops(instance, image, ops, COUNT_OF(ops));
    REQUIRE(fences_read(instance, pattern), "the fence words do not alias");
    REQUIRE(word_at(instance, 0x03300008U) == 0x00010000U &&
                word_at(instance, 0x00200104U) == 0xfeedfaceU,
            "an enabled fence protects nothing");
    REQUIRE(fences_read(other, zero),
            "fence words are private to one instance");
    REQUIRE(machine_reset(instance) == MACHINE_STATUS_OK &&
                fences_read(instance, zero),
            "a reset clears every fence word");
    run_ops(instance, image, ops, COUNT_OF(ops));
    load_fixture(instance, image);
    REQUIRE(fences_read(instance, zero), "a reload clears every fence word");
    machine_destroy(other);
  }
  for (index = 0U; index < (size_t)FENCE_WORDS; index += 1U) {
    require_word_stops(instance, image,
                       (guest_op){OP_LDRB(4), fences[index], 0U},
                       MACHINE_STAGE_DATA_READ);
    require_byte_store_keeps(instance, image, fences[index], fences[index],
                             BYTE_SEED);
    require_word_stops(instance, image,
                       (guest_op){OP_STM3, fences[index], 0U},
                       MACHINE_STAGE_DATA_WRITE);
  }
  for (index = 0U; index < COUNT_OF(neighbours); index += 1U) {
    require_word_stops(instance, image,
                       (guest_op){OP_LDR(4), neighbours[index], 0U},
                       MACHINE_STAGE_DATA_READ);
    require_word_stops(instance, image,
                       (guest_op){OP_STR, neighbours[index], 0U},
                       MACHINE_STAGE_DATA_WRITE);
  }
  free(image);
  machine_destroy(instance);
}

static void test_stub_devices(void) {
  machine *instance;
  uint8_t *image;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  test_hdelay(instance, image);
  test_nvram_access(instance, image);
  test_nvram_lifetime(instance, image);
  test_sport_copy(instance, image);
  test_sport_refusals(instance, image);
  test_sport_lifetime(instance, image);
  free(image);
  machine_destroy(instance);
}

#define SWEEP_SEED UINT32_C(0x2545f491)
#define SWEEP_RANDOM_CASES 2048U
#define SWEEP_FORCED_CASES 256U

static uint32_t xorshift32(uint32_t *state) {
  uint32_t value = *state;
  value ^= value << 13U;
  value ^= value >> 17U;
  value ^= value << 5U;
  *state = value;
  return value;
}

/* The seeded window spans a full register list either side of the scratch
   base in R0. The word under test follows the four loads and the seeds. */
#define SWEEP_SCRATCH UINT32_C(0x002000c0)
#define SWEEP_SCRATCH_WORDS 33U
#define SWEEP_WORD_ADDRESS (UINT32_C(0x10) + SWEEP_SCRATCH_WORDS * 4U)
#define SWEEP_SENTINEL UINT32_C(0x80000001)

/* Runs one word once, after distinct values are loaded into R0 to R3 and the
   scratch window is seeded from R3. */
static void sweep_case(machine *instance, uint8_t *image, uint32_t word,
                       size_t index, int must_refuse) {
  static const uint32_t seeded[4] = {0x00200100U, 0x03000200U, 0x00000004U,
                                     0x80000001U};
  machine_stop stop;
  machine_status status;
  unsigned number;
  int okay = 1;
  put_be32(image, SWEEP_WORD_ADDRESS, word);
  load_fixture(instance, image);
  status = machine_advance(instance, 5U + SWEEP_SCRATCH_WORDS, NULL, NULL,
                           &stop);
  okay &= status == MACHINE_STATUS_BUDGET ||
          status == MACHINE_STATUS_UNSUPPORTED ||
          status == MACHINE_STATUS_DATA_UNMAPPED ||
          status == MACHINE_STATUS_DATA_UNALIGNED ||
          status == MACHINE_STATUS_READ_ONLY;
  if (must_refuse) {
    okay &= status == MACHINE_STATUS_UNSUPPORTED;
  }
  if (status != MACHINE_STATUS_BUDGET) {
    for (number = 0U; number < 15U; number += 1U) {
      okay &= reg(instance, number) == (number < 4U ? seeded[number] : 0U);
    }
    okay &= reg(instance, 15U) == SWEEP_WORD_ADDRESS;
    okay &= machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM;
    for (number = 0U; number < SWEEP_SCRATCH_WORDS; number += 1U) {
      okay &= word_at(instance, SWEEP_SCRATCH + number * 4U) == SWEEP_SENTINEL;
    }
  }
  if (!okay) {
    (void)fprintf(stderr, "sweep case %zu word %08x seed %08x\n", index,
                  (unsigned)word, (unsigned)SWEEP_SEED);
    REQUIRE(0, "a swept word ends in success or a clean typed stop");
  }
}

static void test_decoder_sweep(void) {
  machine *instance;
  uint8_t *image;
  uint32_t state = SWEEP_SEED;
  size_t index;
  if (!open_fixture(&instance, &image)) {
    return;
  }
  put_be32(image, 0x00U, UINT32_C(0xe59f01f8)); /* LDR r0, [0x200]. */
  put_be32(image, 0x04U, UINT32_C(0xe59f11f8)); /* LDR r1, [0x204]. */
  put_be32(image, 0x08U, UINT32_C(0xe59f21f8)); /* LDR r2, [0x208]. */
  put_be32(image, 0x0cU, UINT32_C(0xe59f31f8)); /* LDR r3, [0x20c]. */
  put_be32(image, 0x200U, UINT32_C(0x00200100));
  put_be32(image, 0x204U, UINT32_C(0x03000200));
  put_be32(image, 0x208U, UINT32_C(0x00000004));
  put_be32(image, 0x20cU, SWEEP_SENTINEL);
  for (index = 0U; index < SWEEP_SCRATCH_WORDS; index += 1U) {
    /* STR r3, [r0, #-64] up to [r0, #64]. */
    uint32_t seed = index < 16U
                        ? UINT32_C(0xe5003000) | (64U - (uint32_t)index * 4U)
                        : UINT32_C(0xe5803000) | ((uint32_t)index * 4U - 64U);
    put_be32(image, 0x10U + index * 4U, seed);
  }
  for (index = 0U; index < SWEEP_RANDOM_CASES; index += 1U) {
    sweep_case(instance, image, xorshift32(&state), index, 0);
  }
  for (index = 0U; index < SWEEP_FORCED_CASES; index += 1U) {
    uint32_t bits = xorshift32(&state);
    /* LDM and STM: these S-bit shapes must refuse, the whole space stays
       clean. STM, LDM with writeback and LDM with R15 listed. The return
       shapes among them refuse only because the sweep writes no saved
       status. */
    sweep_case(instance, image,
               UINT32_C(0xe8400000) | (bits & UINT32_C(0x01efffff)), index, 1);
    sweep_case(instance, image,
               UINT32_C(0xe8700000) | (bits & UINT32_C(0x01ffffff)), index, 1);
    sweep_case(instance, image,
               UINT32_C(0xe8508000) | (bits & UINT32_C(0x01ffffff)), index, 1);
    sweep_case(instance, image,
               UINT32_C(0xe8000000) | (bits & UINT32_C(0x01ffffff)), index, 0);
    /* Coprocessor, then the software interrupt, which need not refuse. */
    sweep_case(instance, image,
               UINT32_C(0xec000000) | (bits & UINT32_C(0x01ffffff)), index, 1);
    sweep_case(instance, image,
               UINT32_C(0xee000000) | (bits & UINT32_C(0x00ffffff)), index, 1);
    sweep_case(instance, image,
               UINT32_C(0xef000000) | (bits & UINT32_C(0x00ffffff)), index, 0);
    /* Register offset with bit 4 set. */
    sweep_case(instance, image,
               UINT32_C(0xe6000010) | (bits & UINT32_C(0x01ffffef)), index, 1);
  }
  free(image);
  machine_destroy(instance);
}

#define RETURN_SEED UINT32_C(0x6c8e9cf5)
#define RETURN_CASES 512U
#define RETURN_WINDOW UINT32_C(0x002fff80)
#define RETURN_WINDOW_WORDS 32U
#define RETURN_END UINT32_C(0x00300000) /* The first unmapped address. */

/* Validate before commit for a return with a written saved status. Every
   prediction comes from the drawn values, not from the machine. */
static void test_return_property(void) {
  static const uint32_t modes[] = {0x10U, 0x12U, 0x13U};
  /* r13 and r14 as seeded in the user, IRQ and supervisor banks. */
  static const uint32_t banks[][2] = {
      {0x71U, 0x72U}, {0x51U, 0x52U}, {0x61U, 0x62U}};
  machine *instance;
  uint8_t *image;
  program code;
  uint32_t window[RETURN_WINDOW_WORDS];
  uint32_t state = RETURN_SEED;
  uint32_t saved_at;
  uint32_t base_at;
  uint32_t address;
  size_t completed = 0U;
  size_t unmapped = 0U;
  size_t unaligned = 0U;
  size_t index;
  unsigned number;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  start_program(&code, image);
  put_be32(image, 0x900U, banks[0][0]);
  put_be32(image, 0x904U, banks[0][1]);
  emit_load(&code, 2U, 0x03000900U);
  (void)emit(&code, UINT32_C(0xe8d26000)); /* LDMIA r2, {sp, lr}^. */
  emit_mode(&code, 0xd2U);
  emit_mov(&code, 13U, banks[1][0]);
  emit_mov(&code, 14U, banks[1][1]);
  emit_mode(&code, 0xd3U);
  emit_mov(&code, 13U, banks[2][0]);
  emit_mov(&code, 14U, banks[2][1]);
  emit_load(&code, 3U, RETURN_WINDOW);
  for (number = 0U; number < RETURN_WINDOW_WORDS; number += 1U) {
    window[number] = xorshift32(&state);
    emit_load(&code, 2U, window[number]);
    (void)emit(&code, UINT32_C(0xe4832004)); /* STR r2, [r3], #4. */
  }
  saved_at = code.pool;
  emit_load(&code, 1U, 0U);
  (void)emit(&code, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  for (number = 1U; number <= 7U; number += 1U) {
    emit_mov(&code, number, 0x80U + number);
  }
  base_at = code.pool;
  emit_load(&code, 0U, 0U);
  address = code.at;

  for (index = 0U; index < RETURN_CASES; index += 1U) {
    uint32_t shape = xorshift32(&state);
    uint32_t flags = xorshift32(&state) & UINT32_C(0xf0000000);
    unsigned target = (unsigned)(xorshift32(&state) % 3U);
    uint32_t list = (xorshift32(&state) & UINT32_C(0x60fe)) | 0x8000U;
    uint32_t base =
        UINT32_C(0x002fffc0) + (xorshift32(&state) % 32U) * UINT32_C(4);
    uint32_t pre = shape & 1U;
    uint32_t up = (shape >> 1U) & 1U;
    uint32_t writeback = (shape >> 2U) & 1U;
    uint32_t word = UINT32_C(0xe8500000) | (pre << 24U) | (up << 23U) |
                    (writeback << 21U) | list;
    uint32_t before[16];
    uint32_t expected[16];
    uint32_t count = 0U;
    uint32_t lowest;
    uint32_t next;
    machine_status status;
    machine_status predicted;
    machine_stop stop;
    int okay;

    for (number = 0U; number < 16U; number += 1U) {
      count += (list >> number) & 1U;
    }
    lowest = up != 0U ? base + pre * 4U : base - count * 4U + (1U - pre) * 4U;
    /* Unaligned only where every byte stays mapped, so faults never compete. */
    if (((shape >> 3U) & 3U) == 0U && lowest + count * 4U < RETURN_END) {
      uint32_t offset = 1U + (shape >> 5U) % 3U;
      base += offset;
      lowest += offset;
      predicted = MACHINE_STATUS_DATA_UNALIGNED;
    } else if (lowest + (count - 1U) * 4U >= RETURN_END) {
      predicted = MACHINE_STATUS_DATA_UNMAPPED;
    } else {
      predicted = MACHINE_STATUS_BUDGET;
    }

    put_be32(image, saved_at, flags | 0xc0U | modes[target]);
    put_be32(image, base_at, base);
    put_be32(image, address, word);
    load_fixture(instance, image);
    run_to(instance, address);
    for (number = 0U; number < 16U; number += 1U) {
      before[number] = reg(instance, number);
      expected[number] = before[number];
    }
    status = machine_advance(instance, 1U, NULL, NULL, &stop);
    okay = status == predicted;
    if (predicted == MACHINE_STATUS_BUDGET) {
      completed += 1U;
      next = (lowest - RETURN_WINDOW) / 4U;
      if (modes[target] != 0x13U) {
        expected[13] = banks[target][0];
        expected[14] = banks[target][1];
      }
      for (number = 0U; number < 16U; number += 1U) {
        if ((list & (UINT32_C(1) << number)) != 0U) {
          uint32_t value = next < RETURN_WINDOW_WORDS ? window[next] : 0U;
          if (number == 15U) {
            expected[15] = value & ~UINT32_C(3);
          } else if (number < 13U || modes[target] == 0x13U) {
            expected[number] = value;
          }
          next += 1U;
        }
      }
      if (writeback != 0U) {
        expected[0] = up != 0U ? base + count * 4U : base - count * 4U;
      }
    } else {
      unmapped += predicted == MACHINE_STATUS_DATA_UNMAPPED ? 1U : 0U;
      unaligned += predicted == MACHINE_STATUS_DATA_UNALIGNED ? 1U : 0U;
      okay &= stop.stage == MACHINE_STAGE_DATA_READ;
    }
    for (number = 0U; number < 16U; number += 1U) {
      okay &= reg(instance, number) == expected[number];
    }
    if (!okay) {
      (void)fprintf(stderr, "return case %zu word %08x seed %08x\n", index,
                    (unsigned)word, (unsigned)RETURN_SEED);
      REQUIRE(0, "a return completes as predicted or changes nothing");
      break;
    }
  }
  REQUIRE(completed != 0U && unmapped != 0U && unaligned != 0U,
          "random returns cover completed, unmapped and unaligned loads");
  free(image);
  machine_destroy(instance);
}

#define OP_LDM UINT32_C(0xe8920008) /* LDMIA r2, {r3}. */
#define OP_STM UINT32_C(0xe8820008) /* STMIA r2, {r3}. */

/* A refused data event names its direction and width. Every other event
   carries no width. */
static void test_refused_access_widths(void) {
  static const struct {
    guest_op op;
    machine_event_kind kind;
    machine_access access;
  } rows[] = {
      {{OP_LDR(4), 0x03800000U, 0U}, MACHINE_EVENT_READ, MACHINE_ACCESS_WORD},
      {{OP_STR, 0x03800000U, 0x5aU}, MACHINE_EVENT_WRITE, MACHINE_ACCESS_WORD},
      {{OP_LDRB(4), 0x03800000U, 0U}, MACHINE_EVENT_READ, MACHINE_ACCESS_BYTE},
      {{OP_STRB, 0x03800000U, 0x5aU}, MACHINE_EVENT_WRITE,
       MACHINE_ACCESS_BYTE},
      {{OP_LDM, 0x03800000U, 0U}, MACHINE_EVENT_READ, MACHINE_ACCESS_BLOCK},
      {{OP_STM, 0x03800000U, 0x5aU}, MACHINE_EVENT_WRITE,
       MACHINE_ACCESS_BLOCK},
      /* Unaligned and read-only refusals carry the width too. */
      {{OP_LDR(4), 0x00200102U, 0U}, MACHINE_EVENT_READ, MACHINE_ACCESS_WORD},
      {{OP_STR, 0x00200102U, 0x5aU}, MACHINE_EVENT_WRITE, MACHINE_ACCESS_WORD},
      {{OP_STR, 0x03000200U, 0x5aU}, MACHINE_EVENT_WRITE, MACHINE_ACCESS_WORD},
      {{OP_LDM, 0x00200102U, 0U}, MACHINE_EVENT_READ, MACHINE_ACCESS_BLOCK},
      {{OP_STM, 0x00200102U, 0x5aU}, MACHINE_EVENT_WRITE,
       MACHINE_ACCESS_BLOCK},
  };
  machine *instance;
  uint8_t *image;
  size_t row;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  for (row = 0U; row < COUNT_OF(rows); row += 1U) {
    event_log log;
    machine_stop stop;
    size_t index;
    unsigned refused = 0U;
    int okay = 1;
    (void)memset(&log, 0, sizeof(log));
    build_access_image(image, &rows[row].op, 1U);
    load_fixture(instance, image);
    (void)machine_advance(instance, 4U, observe, &log, &stop);
    for (index = 0U; index < log.count; index += 1U) {
      const machine_event *event = &log.events[index];
      if (event->bus_status == MACHINE_BUS_OK) {
        okay &= event->access == MACHINE_ACCESS_NONE;
      } else {
        refused += 1U;
        okay &= event->kind == rows[row].kind &&
                event->access == rows[row].access;
      }
    }
    if (!okay || refused != 1U) {
      (void)fprintf(stderr, "access row %zu\n", row);
      REQUIRE(0, "a refused data event names its direction and width");
    }
  }
  free(image);
  machine_destroy(instance);
}

/* One refused access for the tracer: four attempts, stopping at tick 3. */
static int export_fault_fixture(const char *path, uint32_t word,
                                uint32_t value) {
  const guest_op op = {word, 0x03800000U, value};
  uint8_t *image = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_access_image(image, &op, 1U);
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

/* A word store the machine accepts and drops, then a neighbouring word store
   it refuses: the count must show one. */
static int export_inert_write_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STR, UINT32_C(0x03400408), UINT32_C(0x12345678)},
      {OP_STR, UINT32_C(0x0340040c), UINT32_C(0x5a)},
  };
  uint8_t *image = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_access_image(image, ops, COUNT_OF(ops));
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

/* Two-operation guests for the expansion-access line. The first operation
   makes the first access in its window, the second one touches another window
   or a word beside the three, and spins afterwards. */
static int export_ops_fixture(const char *path, const guest_op *ops,
                              size_t count) {
  uint8_t *image = (uint8_t *)malloc(BOOT_IMAGE_SIZE);
  int okay;
  if (image == NULL) {
    return 0;
  }
  build_access_image(image, ops, count);
  okay = write_bytes(path, image, BOOT_IMAGE_SIZE);
  free(image);
  return okay;
}

/* Select first, then a poll read: one select line. */
static int export_xbus_select_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STR, UINT32_C(0x03400500), UINT32_C(0)},
      {OP_LDR(4), UINT32_C(0x03400540), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* Poll read first, then a select store: one poll line. */
static int export_xbus_poll_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_LDR(4), UINT32_C(0x03400540), UINT32_C(0)},
      {OP_STR, UINT32_C(0x03400500), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* Command byte first, then a select store: one command line. */
static int export_xbus_command_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STRB, UINT32_C(0x03400580), UINT32_C(0x10)},
      {OP_STR, UINT32_C(0x03400500), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* A refused first access still counts: a byte store to the poll word, which
   has no write handler. The accepted word store is its own positive guest. */
static int export_xbus_poll_write_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STRB, UINT32_C(0x03400540), UINT32_C(1)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* XBUS-04/XBUS-05: a word store to the poll word stores its low-nibble
   enables and is no longer counted inert. */
static int export_xbus_poll_write_inert_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STR, UINT32_C(0x03400540), UINT32_C(1)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* The word below the select window and the first word after the command
   window: neither is an expansion window, so no access line. */
static int export_xbus_below_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_LDR(4), UINT32_C(0x034004fc), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

static int export_xbus_above_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_LDR(4), UINT32_C(0x034005c0), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* A word read of the expansion bus control register: the one access it
   answers, below the select window, so no expansion-access line. */
static int export_xbus_control_read_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_LDR(4), UINT32_C(0x03400400), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* A byte read of the control register: refused, but the control line still
   prints once without a value. */
static int export_xbus_control_byte_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_LDRB(4), UINT32_C(0x03400400), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* The word-width identify sequence: select device zero, read the control
   register, send the seven-byte READ command as word stores whose upper 24
   bits are non-zero, then read the poll word. The first command store prints
   the command line and the poll read prints the status line. */
static int export_xbus_command_word_fixture(const char *path) {
  const guest_op ops[] = {
      {OP_STR, UINT32_C(0x03400500), UINT32_C(0)},
      {OP_LDR(4), UINT32_C(0x03400400), UINT32_C(0)},
      {OP_STR, UINT32_C(0x03400580), UINT32_C(0xaa000010)},
      {OP_STR, UINT32_C(0x03400584), UINT32_C(0xaa000000)},
      {OP_STR, UINT32_C(0x03400588), UINT32_C(0xaa000000)},
      {OP_STR, UINT32_C(0x0340058c), UINT32_C(0xaa000001)},
      {OP_STR, UINT32_C(0x03400590), UINT32_C(0xaa000001)},
      {OP_STR, UINT32_C(0x03400594), UINT32_C(0xaa000000)},
      {OP_STR, UINT32_C(0x03400598), UINT32_C(0xaa000001)},
      {OP_LDR(4), UINT32_C(0x03400540), UINT32_C(0)},
  };
  return export_ops_fixture(path, ops, COUNT_OF(ops));
}

/* DEV-02: a word store of any value to the expansion bus type register
   succeeds with no effect and is counted. Every other access to it, and the
   words beside it, keep their typed refusals and are not counted. */
static void test_expansion_timing_write(void) {
  static const struct {
    guest_op op;
    machine_status status;
    machine_stage stage;
  } refusals[] = {
      {{OP_STRB, 0x03400408U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x0340040aU, 0x5aU}, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STM, 0x03400408U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_LDR(4), 0x03400408U, 0U}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {{OP_STR, 0x03400400U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x03400404U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x0340040cU, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
  };
  static const guest_op accepted[] = {
      {OP_STR, 0x03400408U, 0x00000000U},
      {OP_STR, 0x03400408U, 0xa5a5a5a5U},
  };
  machine *instance;
  uint8_t *image;
  event_log log;
  machine_stop stop;
  uint32_t before = 0U;
  uint32_t after = 0U;
  uint32_t word = 0U;
  size_t row;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  (void)memset(&log, 0, sizeof(log));
  build_access_image(image, accepted, COUNT_OF(accepted));
  load_fixture(instance, image);
  REQUIRE(machine_inspect_word(instance, 0x03400004U, &before) ==
              MACHINE_STATUS_OK,
          "CSysBits reads before the timing writes");
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(accepted), observe,
                          &log, &stop) == MACHINE_STATUS_BUDGET,
          "two word stores of different values to the timing word both succeed");
  REQUIRE(machine_inert_accesses(instance) == UINT64_C(2),
          "both timing word stores are counted");
  {
    const machine_event *first = find_event(&log, MACHINE_EVENT_WRITE, 0U);
    const machine_event *second = find_event(&log, MACHINE_EVENT_WRITE, 1U);
    REQUIRE(first != NULL && second != NULL &&
                first->address == UINT32_C(0x03400408) &&
                second->address == UINT32_C(0x03400408) &&
                first->value == UINT32_C(0) &&
                second->value == UINT32_C(0xa5a5a5a5) &&
                first->bus_status == MACHINE_BUS_OK &&
                second->bus_status == MACHINE_BUS_OK,
            "each timing word store is a successful bus write with its value");
  }
  REQUIRE(machine_inspect_word(instance, 0x03400004U, &after) ==
              MACHINE_STATUS_OK && after == before,
          "the timing word store changes no CSysBits value");
  REQUIRE(machine_current_mapping(instance) == MACHINE_MAPPING_LOW_ROM,
          "the timing word store does not change the low mapping");
  REQUIRE(machine_inspect_word(instance, 0x03400408U, &word) ==
              MACHINE_STATUS_DATA_UNMAPPED,
          "the timing word stays unreadable");

  for (row = 0U; row < COUNT_OF(refusals); row += 1U) {
    machine_status status;
    build_access_image(image, &refusals[row].op, 1U);
    load_fixture(instance, image);
    status = machine_advance(instance, 4U, NULL, NULL, &stop);
    if (status != refusals[row].status ||
        stop.stage != refusals[row].stage ||
        machine_inert_accesses(instance) != UINT64_C(0)) {
      (void)fprintf(stderr, "timing refusal row %zu\n", row);
      REQUIRE(0, "each other access keeps its typed refusal and is not counted");
    }
  }
  {
    /* The count does not name a register: an encoder store followed by a
       refused neighbour of the timing word leaves a count of one, the same
       value one timing word store gives. */
    static const guest_op mixed[] = {
        {OP_STR, 0x03100000U, 0x5aU},
        {OP_STR, 0x0340040cU, 0x5aU},
    };
    build_access_image(image, mixed, COUNT_OF(mixed));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 8U, NULL, NULL, &stop) ==
                    MACHINE_STATUS_DATA_UNMAPPED &&
                stop.stage == MACHINE_STAGE_DATA_WRITE &&
                machine_inert_accesses(instance) == UINT64_C(1),
            "an encoder store then a refused timing neighbour counts one");
  }
  free(image);
  machine_destroy(instance);
}

/* XBUS-02: a word read of the expansion bus control register answers the
   CPU-has-XBus bit, through inspection and through a guest read. Byte reads,
   every write, block and unaligned stores, and the neighbouring words keep
   their typed refusals and are not counted. */
static void test_expansion_control_read(void) {
  static const struct {
    guest_op op;
    machine_status status;
    machine_stage stage;
  } refusals[] = {
      {{OP_LDRB(4), 0x03400400U, 0U}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {{OP_STR, 0x03400400U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STRB, 0x03400400U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STM, 0x03400400U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_LDR(4), 0x03400402U, 0U}, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_READ},
      {{OP_LDR(4), 0x034003fcU, 0U}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {{OP_LDR(4), 0x03400404U, 0U}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
      {{OP_LDR(4), 0x0340040cU, 0U}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_READ},
  };
  static const guest_op accepted[] = {
      {OP_LDR(4), 0x03400400U, 0U},
  };
  machine *instance;
  uint8_t *image;
  event_log log;
  machine_stop stop;
  uint32_t word = 0U;
  size_t row;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  (void)memset(&log, 0, sizeof(log));
  build_access_image(image, accepted, COUNT_OF(accepted));
  load_fixture(instance, image);
  REQUIRE(machine_inspect_word(instance, 0x03400400U, &word) ==
              MACHINE_STATUS_OK &&
              word == UINT32_C(0x00000080),
          "inspection reads the bit-7 value from the control register");
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(accepted), observe,
                          &log, &stop) == MACHINE_STATUS_BUDGET,
          "a word read of the control register succeeds");
  {
    const machine_event *read = NULL;
    size_t index;
    /* The guest's two literal loads are reads too, so find the control read
       by address rather than by ordinal. */
    for (index = 0U; index < log.count; index += 1U) {
      if (log.events[index].kind == MACHINE_EVENT_READ &&
          log.events[index].address == UINT32_C(0x03400400)) {
        read = &log.events[index];
        break;
      }
    }
    REQUIRE(read != NULL && read->value == UINT32_C(0x00000080) &&
                read->bus_status == MACHINE_BUS_OK,
            "the guest word read is a successful bus read of the bit-7 value");
  }
  REQUIRE(machine_inert_accesses(instance) == UINT64_C(0),
          "the control read is not counted inert");

  for (row = 0U; row < COUNT_OF(refusals); row += 1U) {
    machine_status status;
    build_access_image(image, &refusals[row].op, 1U);
    load_fixture(instance, image);
    status = machine_advance(instance, 4U, NULL, NULL, &stop);
    if (status != refusals[row].status ||
        stop.stage != refusals[row].stage ||
        machine_inert_accesses(instance) != UINT64_C(0)) {
      (void)fprintf(stderr, "control refusal row %zu\n", row);
      REQUIRE(0, "each other access keeps its typed refusal and is not counted");
    }
  }
  free(image);
  machine_destroy(instance);
}

/* XBUS-01/XBUS-04/XBUS-05: a word store to the poll word stores its low
   nibble as the enables and is no longer counted inert. The word read returns
   the byte zero-extended and the byte reads return the matching lane; the
   status bits stay clear and a bit-7 write reads back clear. Byte, block and
   unaligned stores at the poll word, and word stores to the neighbouring
   words, keep their typed refusals and are not counted. */
static void test_xbus_poll_write(void) {
  static const struct {
    guest_op op;
    machine_status status;
    machine_stage stage;
  } refusals[] = {
      {{OP_STRB, 0x03400540U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x03400542U, 0x5aU}, MACHINE_STATUS_DATA_UNALIGNED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STM, 0x03400540U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x0340053cU, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
      {{OP_STR, 0x03400544U, 0x5aU}, MACHINE_STATUS_DATA_UNMAPPED,
       MACHINE_STAGE_DATA_WRITE},
  };
  static const guest_op accepted[] = {
      {OP_STR, 0x03400500U, 0x00000000U}, /* Select present device zero. */
      {OP_LDR(6), 0x03400540U, 0U},       /* Bit 7 clear before any store. */
      {OP_STR, 0x03400540U, 0x0000000fU},
      {OP_LDR(4), 0x03400540U, 0U},
      {OP_STR, 0x03400540U, 0xa5a5a5a5U}, /* Bit 7 set: not stored. */
      {OP_LDR(5), 0x03400540U, 0U},
  };
  machine *instance;
  uint8_t *image;
  event_log log;
  machine_stop stop;
  uint32_t word = 0U;
  uint32_t lane = 0U;
  size_t row;
  size_t index;
  size_t poll_writes = 0U;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  (void)memset(&log, 0, sizeof(log));
  build_access_image(image, accepted, COUNT_OF(accepted));
  load_fixture(instance, image);
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(accepted), observe, &log,
                          &stop) == MACHINE_STATUS_BUDGET,
          "two word stores of different values to the poll word both succeed");
  REQUIRE(machine_inert_accesses(instance) == UINT64_C(0),
          "a poll word store is no longer counted inert");
  for (index = 0U; index < log.count; index += 1U) {
    if (log.events[index].kind == MACHINE_EVENT_WRITE &&
        log.events[index].address == UINT32_C(0x03400540)) {
      poll_writes += 1U;
      REQUIRE(log.events[index].bus_status == MACHINE_BUS_OK,
              "each poll word store is a successful bus write");
    }
  }
  REQUIRE(poll_writes == 2U, "both poll word stores are observed");
  REQUIRE(machine_read_register(instance, 6U, &word) == MACHINE_STATUS_OK &&
              word == UINT32_C(0),
          "bit 7 reads back clear before a store that sets it");
  REQUIRE(machine_read_register(instance, 4U, &word) == MACHINE_STATUS_OK &&
              word == UINT32_C(0x0f),
          "the word read returns the stored low-nibble enables");
  REQUIRE(machine_read_register(instance, 5U, &word) == MACHINE_STATUS_OK &&
              word == UINT32_C(0x05),
          "a bit-7 store leaves only the low nibble and bit 7 reads back clear");
  REQUIRE(machine_inspect_word(instance, 0x03400540U, &word) ==
                  MACHINE_STATUS_OK &&
              word == UINT32_C(0x05),
          "the poll word reads the last stored low nibble, not the sector result");

  {
    /* The byte lanes: store 0x0f, then read the low and high byte; store
       0xa5a5a5a5, then read the low byte again. Both selects target present
       device zero. */
    static const guest_op byte_read[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x03400540U, 0x0000000fU},
        {OP_LDRB(4), 0x03400543U, 0U},
        {OP_LDRB(5), 0x03400540U, 0U},
        {OP_STR, 0x03400540U, 0xa5a5a5a5U},
        {OP_LDRB(6), 0x03400543U, 0U},
    };
    (void)memset(&log, 0, sizeof(log));
    build_access_image(image, byte_read, COUNT_OF(byte_read));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(byte_read), observe,
                            &log, &stop) == MACHINE_STATUS_BUDGET,
            "a byte read of the poll word succeeds");
    REQUIRE(machine_read_register(instance, 4U, &lane) == MACHINE_STATUS_OK &&
                lane == UINT32_C(0x0f),
            "the least-significant byte lane carries the enables");
    REQUIRE(machine_read_register(instance, 5U, &lane) == MACHINE_STATUS_OK &&
                lane == UINT32_C(0),
            "the most-significant byte lane is zero");
    REQUIRE(machine_read_register(instance, 6U, &lane) == MACHINE_STATUS_OK &&
                lane == UINT32_C(0x05),
            "the low byte reads the stored nibble after a bit-7 store");
  }

  for (row = 0U; row < COUNT_OF(refusals); row += 1U) {
    machine_status status;
    build_access_image(image, &refusals[row].op, 1U);
    load_fixture(instance, image);
    status = machine_advance(instance, 4U, NULL, NULL, &stop);
    if (status != refusals[row].status ||
        stop.stage != refusals[row].stage ||
        machine_inert_accesses(instance) != UINT64_C(0)) {
      (void)fprintf(stderr, "poll write refusal row %zu\n", row);
      REQUIRE(0, "each other access keeps its typed refusal and is not counted");
    }
  }
  free(image);
  machine_destroy(instance);
}

/* XBUS-03: a word store in the command window appends its low 8 bits as the
   next command byte in store order, mirroring the byte path. Seven stores parse
   the one-sector READ command, an eighth sets the rejected result and appends
   nothing while the bus answers OK, and the byte command path is unchanged. */
static void test_xbus_command_word_path(void) {
  machine *instance;
  uint8_t *image;
  event_log log;
  machine_stop stop;
  size_t index;

  if (!open_fixture(&instance, &image)) {
    return;
  }
  {
    /* Seven word stores, each with distinct non-zero upper 24 bits. */
    static const guest_op command[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x03400580U, 0xab000010U},
        {OP_STR, 0x03400584U, 0xcd000000U},
        {OP_STR, 0x03400588U, 0xef000000U},
        {OP_STR, 0x0340058cU, 0x12000001U},
        {OP_STR, 0x03400590U, 0x34000001U},
        {OP_STR, 0x03400594U, 0x56000000U},
        {OP_STR, 0x03400598U, 0x78000001U},
    };
    build_access_image(image, command, COUNT_OF(command));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(command), NULL, NULL,
                            &stop) == MACHINE_STATUS_BUDGET,
            "seven word command stores all succeed");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT,
            "seven word command stores parse the one-sector read command");
  }
  {
    /* The same seven bytes in store order, at a scrambled order of distinct
       addresses: store order, not address order, drives the buffer. */
    static const guest_op scrambled[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x034005a0U, 0x11000010U},
        {OP_STR, 0x03400588U, 0x22000000U},
        {OP_STR, 0x034005b4U, 0x33000000U},
        {OP_STR, 0x03400580U, 0x44000001U},
        {OP_STR, 0x0340059cU, 0x55000001U},
        {OP_STR, 0x034005bcU, 0x66000000U},
        {OP_STR, 0x03400590U, 0x77000001U},
    };
    build_access_image(image, scrambled, COUNT_OF(scrambled));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(scrambled), NULL, NULL,
                            &stop) == MACHINE_STATUS_BUDGET,
            "a scrambled address order of word command stores all succeed");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT,
            "store order, not address order, parses the command");
  }
  {
    /* Two stores to the same address append two bytes; seven total parse. */
    static const guest_op repeated[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x03400580U, 0xaa000010U},
        {OP_STR, 0x03400580U, 0xbb000000U},
        {OP_STR, 0x03400584U, 0xcc000000U},
        {OP_STR, 0x03400588U, 0xdd000001U},
        {OP_STR, 0x0340058cU, 0xee000001U},
        {OP_STR, 0x03400590U, 0xff000000U},
        {OP_STR, 0x03400594U, 0x11000001U},
    };
    build_access_image(image, repeated, COUNT_OF(repeated));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(repeated), NULL, NULL,
                            &stop) == MACHINE_STATUS_BUDGET,
            "two stores to one command word both succeed");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IN_FLIGHT,
            "a second store to the same address appends a second byte");
  }
  {
    /* The eighth store is rejected without an append and answers bus OK. */
    static const guest_op overlong[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x03400580U, 0xaa000010U},
        {OP_STR, 0x03400584U, 0xbb000000U},
        {OP_STR, 0x03400588U, 0xcc000000U},
        {OP_STR, 0x0340058cU, 0xdd000001U},
        {OP_STR, 0x03400590U, 0xee000001U},
        {OP_STR, 0x03400594U, 0xff000000U},
        {OP_STR, 0x03400598U, 0x11000001U},
        {OP_STR, 0x034005bcU, 0x220000ffU},
    };
    const machine_event *eighth = NULL;
    (void)memset(&log, 0, sizeof(log));
    build_access_image(image, overlong, COUNT_OF(overlong));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(overlong), observe,
                            &log, &stop) == MACHINE_STATUS_BUDGET,
            "the eighth command word store does not fault");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_REJECTED,
            "the eighth word store sets the rejected result");
    for (index = 0U; index < log.count; index += 1U) {
      if (log.events[index].kind == MACHINE_EVENT_WRITE &&
          log.events[index].address == UINT32_C(0x034005bc)) {
        eighth = &log.events[index];
        break;
      }
    }
    REQUIRE(eighth != NULL && eighth->bus_status == MACHINE_BUS_OK,
            "the eighth word store answers bus OK");
  }
  {
    /* The last word of the command window is accepted and advances the length. */
    static const guest_op last_word[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
        {OP_STR, 0x034005bcU, 0x00000010U},
    };
    const machine_event *last = NULL;
    (void)memset(&log, 0, sizeof(log));
    build_access_image(image, last_word, COUNT_OF(last_word));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(last_word), observe,
                            &log, &stop) == MACHINE_STATUS_BUDGET,
            "the last command word store succeeds");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_INCOMPLETE,
            "the last command word store advances the command length");
    for (index = 0U; index < log.count; index += 1U) {
      if (log.events[index].kind == MACHINE_EVENT_WRITE &&
          log.events[index].address == UINT32_C(0x034005bc)) {
        last = &log.events[index];
        break;
      }
    }
    REQUIRE(last != NULL && last->bus_status == MACHINE_BUS_OK,
            "the last command word store answers bus OK");
  }
  {
    /* The last poll word and the first word after the window are refused and
       leave the sector result unchanged. */
    static const struct {
      guest_op op;
      machine_status status;
      machine_stage stage;
    } neighbours[] = {
        {{OP_STR, 0x0340057cU, 0x10U}, MACHINE_STATUS_DATA_UNMAPPED,
         MACHINE_STAGE_DATA_WRITE},
        {{OP_STR, 0x034005c0U, 0x10U}, MACHINE_STATUS_DATA_UNMAPPED,
         MACHINE_STAGE_DATA_WRITE},
    };
    size_t row;
    for (row = 0U; row < COUNT_OF(neighbours); row += 1U) {
      machine_status status;
      const guest_op ops[] = {
          {OP_STR, 0x03400500U, 0x00000000U},
          neighbours[row].op,
      };
      build_access_image(image, ops, COUNT_OF(ops));
      load_fixture(instance, image);
      status = machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                               &stop);
      if (status != neighbours[row].status ||
          stop.stage != neighbours[row].stage ||
          machine_sector_status(instance) != MACHINE_SECTOR_IDLE) {
        (void)fprintf(stderr, "command window neighbour row %zu\n", row);
        REQUIRE(0, "a word beside the command window keeps its refusal");
      }
    }
  }
  {
    /* A fresh select leaves the sector idle with no command bytes, so the seven
       valid bytes still parse: no phantom byte was appended. */
    static const guest_op select_only[] = {
        {OP_STR, 0x03400500U, 0x00000000U},
    };
    build_access_image(image, select_only, COUNT_OF(select_only));
    load_fixture(instance, image);
    REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(select_only), NULL,
                            NULL, &stop) == MACHINE_STATUS_BUDGET,
            "a select of device zero succeeds");
    REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_IDLE,
            "a fresh select leaves the sector idle with no command bytes");
  }
  free(image);
  machine_destroy(instance);
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "--write-xbus-poll-write") == 0) {
    return export_xbus_poll_write_fixture(argv[2]) ? EXIT_SUCCESS
                                                   : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-poll-write-inert") == 0) {
    return export_xbus_poll_write_inert_fixture(argv[2]) ? EXIT_SUCCESS
                                                        : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-below") == 0) {
    return export_xbus_below_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-above") == 0) {
    return export_xbus_above_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-select") == 0) {
    return export_xbus_select_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-poll") == 0) {
    return export_xbus_poll_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-command") == 0) {
    return export_xbus_command_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-control-read") == 0) {
    return export_xbus_control_read_fixture(argv[2]) ? EXIT_SUCCESS
                                                     : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-control-byte") == 0) {
    return export_xbus_control_byte_fixture(argv[2]) ? EXIT_SUCCESS
                                                     : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-xbus-command-word") == 0) {
    return export_xbus_command_word_fixture(argv[2]) ? EXIT_SUCCESS
                                                     : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-inert-write") == 0) {
    return export_inert_write_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-fault-read") == 0) {
    return export_fault_fixture(argv[2], OP_LDR(4), 0U) ? EXIT_SUCCESS
                                                        : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-fault-byte") == 0) {
    return export_fault_fixture(argv[2], OP_STRB, 0x5aU) ? EXIT_SUCCESS
                                                         : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-fault-block") == 0) {
    return export_fault_fixture(argv[2], OP_STM, 0xa5U) ? EXIT_SUCCESS
                                                        : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-fixture") == 0) {
    return export_fixture(argv[2], BOOT_IMAGE_SIZE) ? EXIT_SUCCESS
                                                    : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-short") == 0) {
    return export_fixture(argv[2], (size_t)4) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-remap-fault") == 0) {
    return export_remap_fault(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-loop") == 0) {
    return export_loop_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-full-rom") == 0) {
    uint8_t *image = create_full_rom_fixture();
    int okay = image != NULL &&
               write_bytes(argv[2], image, (size_t)MACHINE_FZ1_ROM_SIZE);
    free(image);
    return okay ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-config-remap") == 0) {
    return export_config_fixture(argv[2], UINT32_C(0x01010000)) ? EXIT_SUCCESS
                                                                : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-config-stop") == 0) {
    return export_config_fixture(argv[2], UINT32_C(0x01020000)) ? EXIT_SUCCESS
                                                                : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-dram-entry") == 0) {
    return export_dram_fixture(argv[2], DRAM_ENTRY) ? EXIT_SUCCESS
                                                    : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-dram-stay") == 0) {
    return export_dram_fixture(argv[2], DRAM_STAY) ? EXIT_SUCCESS
                                                   : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-sizing-wrong") == 0) {
    return export_sizing_wrong_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-sizing-entry") == 0) {
    return export_sizing_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-vram-entry") == 0) {
    return export_vram_entry_fixture(argv[2]) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-entry") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_ENTRY) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-other") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OTHER) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-bypass") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_BYPASS) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-vram") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_VRAM) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-rom") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_ROM) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-twice") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_TWICE) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-calls") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_CALLS) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-skip") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_SKIP) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-skip-first") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_SKIP_FIRST) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-skip-second") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_SKIP_SECOND) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-stale") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_STALE) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-return") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_RETURN) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-modes") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_MODES) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-c-skip") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_C_SKIP) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-create") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_CREATE) ? EXIT_SUCCESS
                                                         : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-create-skip") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_CREATE_SKIP) ? EXIT_SUCCESS
                                                              : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-create-loop") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_CREATE_LOOP) ? EXIT_SUCCESS
                                                              : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-c-loop") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_C_LOOP) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-c-away") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_C_AWAY) ? EXIT_SUCCESS
                                                         : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-operator") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OPERATOR) ? EXIT_SUCCESS
                                                           : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-operator-svc") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OPERATOR_SVC) ? EXIT_SUCCESS
                                                               : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-operator-skip") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OPERATOR_SKIP) ? EXIT_SUCCESS
                                                                : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-operator-early") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OPERATOR_EARLY) ? EXIT_SUCCESS
                                                                 : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-operator-twice") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_OPERATOR_TWICE) ? EXIT_SUCCESS
                                                                 : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-swi") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_SWI) ? EXIT_SUCCESS
                                                      : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-ram-device") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_RAM_DEVICE) ? EXIT_SUCCESS
                                                             : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-ram-device-none") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_RAM_DEVICE_NONE)
               ? EXIT_SUCCESS
               : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-ram-device-msr") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_RAM_DEVICE_MSR)
               ? EXIT_SUCCESS
               : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-ram-device-swi") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_RAM_DEVICE_SWI)
               ? EXIT_SUCCESS
               : EXIT_FAILURE;
  }
  if (argc == 3 && strcmp(argv[1], "--write-kernel-c-bounds") == 0) {
    return export_kernel_fixture(argv[2], KERNEL_C_BOUNDS) ? EXIT_SUCCESS
                                                           : EXIT_FAILURE;
  }
  if (argc != 1) {
    (void)fprintf(stderr,
                  "usage: boot_witness [--write-fixture PATH|--write-short PATH|"
                  "--write-remap-fault PATH|--write-loop PATH|--write-full-rom PATH|"
                  "--write-config-remap PATH|--write-config-stop PATH|"
                  "--write-dram-entry PATH|--write-dram-stay PATH|"
                  "--write-sizing-entry PATH|--write-sizing-wrong PATH|"
                  "--write-vram-entry PATH|--write-kernel-entry PATH|"
                  "--write-kernel-other PATH|--write-kernel-bypass PATH|"
                  "--write-kernel-vram PATH|--write-kernel-rom PATH|"
                  "--write-kernel-twice PATH|--write-kernel-calls PATH|"
                  "--write-kernel-skip PATH|--write-kernel-skip-first PATH|"
                  "--write-kernel-skip-second PATH|"
                  "--write-kernel-stale PATH|"
                  "--write-kernel-return PATH|--write-kernel-modes PATH|"
                  "--write-kernel-c-skip PATH|--write-kernel-c-loop PATH|"
                  "--write-kernel-create PATH|"
                  "--write-kernel-create-skip PATH|"
                  "--write-kernel-create-loop PATH|"
                  "--write-kernel-c-away PATH|--write-kernel-c-bounds PATH|"
                  "--write-kernel-operator PATH|"
                  "--write-kernel-operator-svc PATH|"
                  "--write-kernel-operator-skip PATH|"
                  "--write-kernel-operator-early PATH|"
                  "--write-kernel-swi PATH|"
                  "--write-kernel-ram-device PATH|"
                  "--write-kernel-ram-device-none PATH|"
                  "--write-kernel-ram-device-msr PATH|"
                  "--write-kernel-ram-device-swi PATH|"
                  "--write-fault-read PATH|"
                  "--write-fault-byte PATH|--write-fault-block PATH|"
                  "--write-inert-write PATH|"
                  "--write-xbus-select PATH|--write-xbus-poll PATH|"
                  "--write-xbus-command PATH|--write-xbus-poll-write PATH|"
                  "--write-xbus-poll-write-inert PATH|"
                  "--write-xbus-control-read PATH|"
                  "--write-xbus-control-byte PATH|"
                  "--write-xbus-command-word PATH|"
                  "--write-xbus-below PATH|--write-xbus-above PATH]\n");
    return EXIT_FAILURE;
  }

  test_positive_and_reset();
  test_admission_and_owned_firmware();
  test_full_rom_mapping();
  test_register_mov();
  test_cpsr_write_preserves_reset_control();
  test_supervisor_saved_status();
  test_clio_config_word(UINT32_C(0x03400024), UINT32_C(0xa00512ab),
                        UINT32_C(0xa00512ab),
                        UINT32_C(0x01000000)); /* AUDOUT reserved bit. */
  test_clio_config_word(UINT32_C(0x03400088), UINT32_C(1),
                        UINT32_C(1), UINT32_C(2)); /* ADBCTL unused mode. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x11),
                        UINT32_C(0x11), UINT32_C(0x40)); /* Driven pad. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(1),
                        UINT32_C(0), UINT32_C(0x40)); /* Input pulldown. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x33),
                        UINT32_C(0x33), UINT32_C(0x4)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x33),
                        UINT32_C(0x33), UINT32_C(0x8)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x33),
                        UINT32_C(0x33), UINT32_C(0x40)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x33),
                        UINT32_C(0x33), UINT32_C(0x80)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x22),
                        UINT32_C(0x22), UINT32_C(0x4)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x13),
                        UINT32_C(0x11), UINT32_C(0x4)); /* ADBIO pins. */
  test_clio_config_word(UINT32_C(0x03400084), UINT32_C(0x2),
                        UINT32_C(0x0), UINT32_C(0x4)); /* ADBIO pins. */
  test_clio_power_on_latch();
  test_madam_revision_diagnostic_write();
  test_brooktree_register_writes();
  test_immediate_and();
  test_branch_with_link();
  test_supervisor_return();
  test_first_stops_and_budgets();
  test_mapping_sensitive_negative();
  test_upper_low_window_write();
  test_instances_and_edges();
  test_config_to_remap();
  test_madam_configuration();
  test_madam_control();
  test_line_counter();
  test_kernel_handoff();
  test_mode_switch_path();
  test_kernel_create_path();
  test_operator_path();
  test_software_interrupt_path();
  test_ram_device_path();
  test_ram_device_none_path();
  test_ram_device_miss_paths();
  test_user_bank_load();
  test_software_interrupt();
  test_event_mode();
  test_processor_modes();
  test_saved_status_banks();
  test_aligned_pc_writes();
  test_byte_store_to_rom_is_read_only();
  test_condition_field();
  test_data_processing();
  test_multiply();
  test_swap();
  test_single_transfer();
  test_dram_entry_guest();
  test_block_transfer();
  test_memory_configuration();
  test_stub_devices();
  test_stored_registers();
  test_fence_words();
  test_clio_set_clear();
  test_refused_access_widths();
  test_expansion_timing_write();
  test_expansion_control_read();
  test_xbus_poll_write();
  test_xbus_command_word_path();
  test_decoder_sweep();
  test_return_property();
  if (failures != 0U) {
    (void)fprintf(stderr, "boot witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("boot witness: pass");
  return EXIT_SUCCESS;
}
