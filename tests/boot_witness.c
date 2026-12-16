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
        a->mapping_after != b->mapping_after) {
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
  static const uint32_t refused[] = {
      UINT32_C(0xe1a03080), /* MOV with LSL #1. */
      UINT32_C(0xe1b03000), /* MOVS. */
      UINT32_C(0xe1a0300f), /* PC as source. */
      UINT32_C(0xe1a0f000), /* PC as destination. */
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
  put_be32(image, 16U, UINT32_C(0xef000000)); /* Failure stop. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "register MOV fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x14),
          "register MOV advances and preserves flags for the following branch");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "register MOV copies a nonzero value");
  for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
    put_be32(image, 8U, refused[i]);
    REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
                MACHINE_STATUS_OK,
            "unsupported MOV fixture admission");
    REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
                MACHINE_STATUS_UNSUPPORTED &&
                stop.stage == MACHINE_STAGE_DECODE && stop.tick == 2U &&
                stop.cpu_address == 8U,
            "unsupported MOV form stops before execution");
    REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
                value == 0U,
            "refused MOV does not write the destination");
  }
  free(image);
  machine_destroy(instance);
}

static void test_cpsr_write_preserves_reset_control(void) {
  static const uint32_t refused[] = {
      UINT32_C(0x400000d2), /* IRQ mode instead of supervisor mode. */
      UINT32_C(0x40000053), /* IRQ unmasked. */
      UINT32_C(0x40000093), /* FIQ unmasked. */
      UINT32_C(0x400001d3), /* A reserved bit is set. */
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
  put_be32(image, 12U, UINT32_C(0xef000000)); /* Failure stop. */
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
  put_be32(image, 12U, UINT32_C(0xef000000)); /* Failure stop. */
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
  put_be32(image, 16U, UINT32_C(0xef000000)); /* Failure stop. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "immediate AND fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET && stop.cpu_address == UINT32_C(0x14),
          "immediate AND preserves the flags used by the branch");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x80000000),
          "immediate AND applies the rotated mask");
  put_be32(image, 8U, UINT32_C(0xe2103102)); /* ANDS remains unsupported. */
  REQUIRE(machine_load_firmware(instance, image, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unsupported ANDS fixture admission");
  REQUIRE(machine_advance(instance, 4U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE && stop.cpu_address == 8U,
          "ANDS stops before modifying flags or destination");
  REQUIRE(machine_read_register(instance, 3U, &value) == MACHINE_STATUS_OK &&
              value == 0U,
          "refused ANDS preserves the destination register");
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
  put_be32(image, 16U, UINT32_C(0xef000000)); /* Failure stop. */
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
          "unsupported return fixture admission");
  REQUIRE(machine_advance(instance, 5U, NULL, NULL, &stop) ==
              MACHINE_STATUS_UNSUPPORTED && stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == 24U,
          "return to an unmodeled processor mode stops at decode");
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
  put_be32(generated, (size_t)0, UINT32_C(0xef000000));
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
  put_be32(generated, (size_t)8, UINT32_C(0x00000001));
  REQUIRE(machine_load_firmware(instance, generated, BOOT_IMAGE_SIZE) ==
              MACHINE_STATUS_OK,
          "unaligned fetch fixture admission");
  (void)memset(&log, 0, sizeof(log));
  REQUIRE(machine_advance(instance, UINT64_C(4), observe, &log, &first) ==
              MACHINE_STATUS_FETCH_UNALIGNED,
          "unaligned target fetch is typed");
  REQUIRE(first.stage == MACHINE_STAGE_FETCH && first.tick == UINT64_C(1) &&
              first.cpu_address == UINT32_C(1),
          "unaligned target first-stop details");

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
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_UNSUPPORTED,
      MACHINE_STATUS_DATA_UNALIGNED, MACHINE_STATUS_UNSUPPORTED,
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_BUDGET, MACHINE_STATUS_BUDGET,
      MACHINE_STATUS_BUDGET, MACHINE_STATUS_UNSUPPORTED,
      MACHINE_STATUS_UNSUPPORTED, MACHINE_STATUS_UNSUPPORTED};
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
      UINT32_C(0xef000000), /* 0x48 SWI. */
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
      {0x03300004U, 0x00000029U, 0x00000039U}, /* Second set field 3. */
      {0x03300004U, 0x00000052U, 0x000000a9U}, /* Bit 7. */
      {0x03300004U, 0x00000052U, 0x00000229U}, /* Bit 9. */
      {0x03300004U, 0x00000052U, 0x00010029U}, /* Bit 16. */
      {0x03300004U, 0x00000052U, 0x80000029U}, /* Bit 31. */
      {0x0330000cU, 0x00178906U, 0x00800000U},
      {0x0330000cU, 0x007fffffU, 0x01000000U},
      {0x0330000cU, 0x00000000U, 0xffffffffU},
  };
  static const uint32_t refused_accesses[][2] = {
      {0x03300008U, 0xe5912000U}, /* LDR at MCTL. */
      {0x03300008U, 0xe5812000U}, /* STR at MCTL. */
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
            "MCTL and byte access to the configuration words stop");
  }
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

int main(int argc, char **argv) {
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
  if (argc != 1) {
    (void)fprintf(stderr,
                  "usage: boot_witness [--write-fixture PATH|--write-short PATH|"
                  "--write-remap-fault PATH|--write-loop PATH|--write-full-rom PATH|"
                  "--write-config-remap PATH|--write-config-stop PATH]\n");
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
  test_condition_field();
  if (failures != 0U) {
    (void)fprintf(stderr, "boot witness: %u assertion(s) failed\n", failures);
    return EXIT_FAILURE;
  }
  (void)puts("boot witness: pass");
  return EXIT_SUCCESS;
}
