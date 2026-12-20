#include "../src/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXCEPTION_IMAGE_SIZE ((size_t)524288)
#define LOG_CAPACITY 128U
#define RETURN_TARGET UINT32_C(0x40)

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

static const machine_event *find_exception(const event_log *log,
                                           machine_exception_kind kind,
                                           size_t ordinal) {
  size_t index;
  size_t found = 0U;
  for (index = 0U; index < log->count; index += 1U) {
    if (log->events[index].kind == MACHINE_EVENT_EXCEPTION &&
        log->events[index].exception == kind) {
      if (found == ordinal) {
        return &log->events[index];
      }
      found += 1U;
    }
  }
  return NULL;
}

static void assert_non_exception_fields_zero(const event_log *log) {
  size_t index;
  for (index = 0U; index < log->count; index += 1U) {
    const machine_event *event = &log->events[index];
    if (event->kind != MACHINE_EVENT_EXCEPTION) {
      REQUIRE(event->exception == MACHINE_EXCEPTION_NONE &&
                  event->from_mode == UINT32_C(0) &&
                  event->to_mode == UINT32_C(0) &&
                  event->vector == UINT32_C(0) &&
                  event->saved_address == UINT32_C(0),
              "a non-exception event carries zero in the exception fields");
    }
  }
}

static machine *new_exception_machine(const uint8_t *image) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_load_firmware(instance, image, EXCEPTION_IMAGE_SIZE) !=
      MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

#define XBUS_SELECT UINT32_C(0x03400500)
#define XBUS_POLL UINT32_C(0x03400540)
#define XBUS_COMMAND UINT32_C(0x03400580)
#define XBUS_DMA_ADDRESS UINT32_C(0x03300540)
#define XBUS_DMA_LENGTH UINT32_C(0x03300544)

/* Access guest: each operation loads r2 with an address and r3 with a value
   from ROM literals and then runs one transfer word. It runs from the
   permanent ROM window and ends in the caller's terminator. */
typedef struct guest_op {
  uint32_t word;
  uint32_t address;
  uint32_t value;
} guest_op;

#define OP_STR UINT32_C(0xe5823000)
#define OP_STRB UINT32_C(0xe5c23000)
#define OP_LDR(rd) (UINT32_C(0xe5920000) | ((uint32_t)(rd) << 12U))
#define OP_LDRB(rd) (UINT32_C(0xe5d20000) | ((uint32_t)(rd) << 12U))
#define OP_LDM2 UINT32_C(0xe8920018) /* LDMIA r2, {r3, r4}. */
#define OP_SPIN UINT32_C(0xeafffffe)
#define OP_UNDEFINED UINT32_C(0xee000000)

static void build_ops_image(uint8_t *image, const guest_op *ops, size_t count,
                            uint32_t terminator) {
  size_t index;
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xe59ff000)); /* LDR pc, [pc]. */
  put_be32(image, (size_t)0x08, UINT32_C(0x03000040));
  for (index = 0U; index < count; index += 1U) {
    size_t code = 0x40U + index * 12U;
    uint32_t offset = UINT32_C(0xfb8) - (uint32_t)index * 4U;
    put_be32(image, code, UINT32_C(0xe59f2000) | offset);
    put_be32(image, code + 4U, UINT32_C(0xe59f3000) | offset);
    put_be32(image, code + 8U, ops[index].word);
    put_be32(image, 0x1000U + index * 8U, ops[index].address);
    put_be32(image, 0x1004U + index * 8U, ops[index].value);
  }
  put_be32(image, 0x40U + count * 12U, terminator);
}

static int reg_is(const machine *instance, unsigned index, uint32_t expected) {
  uint32_t actual = UINT32_C(0);
  return machine_read_register(instance, index, &actual) == MACHINE_STATUS_OK &&
         actual == expected;
}

static int provide_sector(void *context, uint32_t lba, uint8_t *scratch,
                          size_t capacity, size_t *out_actual) {
  (void)context;
  (void)lba;
  if (scratch == NULL || out_actual == NULL) {
    return 0;
  }
  (void)memset(scratch, 0x5a, capacity);
  *out_actual = capacity;
  return 1;
}

static machine *new_exception_machine_media(const uint8_t *image) {
  machine *instance = NULL;
  if (machine_create(&instance) != MACHINE_STATUS_OK || instance == NULL) {
    return NULL;
  }
  if (machine_attach_media(instance, UINT64_C(4096), provide_sector, NULL) !=
          MACHINE_STATUS_OK ||
      machine_load_firmware(instance, image, EXCEPTION_IMAGE_SIZE) !=
          MACHINE_STATUS_OK) {
    machine_destroy(instance);
    return NULL;
  }
  return instance;
}

typedef enum return_form {
  RETURN_FORM_8 = 0,
  RETURN_FORM_4,
  RETURN_FORM_0
} return_form;

/* A guest that enters ABT mode, optionally writes a saved status, sets the ABT
   link register and returns with SUBS pc, lr, #imm. The target then runs. */
static void build_return_image(uint8_t *image, return_form form,
                               int write_spsr) {
  uint32_t offset = form == RETURN_FORM_8
                        ? UINT32_C(8)
                        : (form == RETURN_FORM_4 ? UINT32_C(4) : UINT32_C(0));
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xe59f0028)); /* LDR r0, [0x30]. */
  put_be32(image, (size_t)0x04, UINT32_C(0xe121f000)); /* MSR CPSR_c, r0. */
  if (write_spsr != 0) {
    put_be32(image, (size_t)0x08, UINT32_C(0xe59f1024)); /* LDR r1, [0x34]. */
    put_be32(image, (size_t)0x0c, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  } else {
    put_be32(image, (size_t)0x08, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
    put_be32(image, (size_t)0x0c, UINT32_C(0xe1a00000)); /* MOV r0, r0. */
  }
  put_be32(image, (size_t)0x10, UINT32_C(0xe59fe020)); /* LDR lr, [0x38]. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe25ef000) | offset);
  put_be32(image, (size_t)0x18, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, (size_t)0x30, UINT32_C(0x000000d7)); /* ABT, I and F set. */
  put_be32(image, (size_t)0x34, UINT32_C(0x400000d3)); /* Saved Z and SVC. */
  put_be32(image, (size_t)0x38, RETURN_TARGET + offset); /* Link = target+imm. */
  put_be32(image, (size_t)0x40, UINT32_C(0xe3a0205a)); /* MOV r2, #0x5a. */
  put_be32(image, (size_t)0x44, UINT32_C(0xeafffffe)); /* B . */
}

/* The abort-mode stack and link are distinct from the untouched user bank; a
   return that failed to switch the bank would leave them in r13/r14. */
static void build_bank_image(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xe59f0028)); /* LDR r0, [0x30]. */
  put_be32(image, (size_t)0x04, UINT32_C(0xe121f000)); /* MSR CPSR_c, r0. */
  put_be32(image, (size_t)0x08, UINT32_C(0xe3a0d033)); /* MOV sp, #0x33. */
  put_be32(image, (size_t)0x0c, UINT32_C(0xe59f1024)); /* LDR r1, [0x38]. */
  put_be32(image, (size_t)0x10, UINT32_C(0xe169f001)); /* MSR SPSR, r1. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe59fe020)); /* LDR lr, [0x3c]. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, (size_t)0x30, UINT32_C(0x000000d7)); /* ABT, I and F set. */
  put_be32(image, (size_t)0x34, UINT32_C(0x00000000)); /* Unused padding. */
  put_be32(image, (size_t)0x38, UINT32_C(0x40000010)); /* Saved Z and user. */
  put_be32(image, (size_t)0x3c, UINT32_C(0x00000048)); /* Link = target + 8. */
  put_be32(image, (size_t)0x40, UINT32_C(0xe3a0605a)); /* MOV r6, #0x5a. */
  put_be32(image, (size_t)0x44, UINT32_C(0xeafffffe)); /* B . */
}

/* MOVS pc, lr, LSL #1 is not the accepted MOVS pc, lr form. */
static void build_shifted_image(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xe1b0f08e));
  put_be32(image, (size_t)0x04, UINT32_C(0xeafffffe));
}

static void test_return_form(return_form form, const char *label) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "return fixture allocation");
  if (image == NULL) {
    return;
  }
  build_return_image(image, form, 1);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "return machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(8), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == RETURN_TARGET + UINT32_C(4),
          label);
  REQUIRE(machine_read_register(instance, 2U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "the instruction after the return runs");
  event = find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U);
  REQUIRE(event != NULL, "the return emits one exception event");
  if (event != NULL) {
    REQUIRE(event->exception == MACHINE_EXCEPTION_RETURN &&
                event->from_mode == UINT32_C(0x17) &&
                event->to_mode == UINT32_C(0x13) &&
                event->vector == UINT32_C(0) &&
                event->saved_address == RETURN_TARGET &&
                event->instruction_address == UINT32_C(0x14) &&
                event->address == UINT32_C(0),
            "the return event names its modes, zero vector and target");
  }
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

static void test_return_forms(void) {
  test_return_form(RETURN_FORM_8, "SUBS pc, lr, #8 resumes at LR-8");
  test_return_form(RETURN_FORM_4, "SUBS pc, lr, #4 resumes at LR-4");
  test_return_form(RETURN_FORM_0, "the general SUBS pc, lr, #0 form is accepted");
}

static void test_no_saved_status(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, "no-saved-status fixture allocation");
  if (image == NULL) {
    return;
  }
  build_return_image(image, RETURN_FORM_8, 0);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "no-saved-status machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(6), NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == UINT32_C(0x14),
          "SUBS pc, lr without a written saved status stops at decode");
  machine_destroy(instance);
}

static void test_shifted_movs_refused(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, "shifted MOVS fixture allocation");
  if (image == NULL) {
    return;
  }
  build_shifted_image(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "shifted MOVS machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(1), NULL, NULL, &stop) ==
                  MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == UINT32_C(0),
          "a shifted MOVS pc, lr stays refused at decode");
  machine_destroy(instance);
}

static void test_bank_leak(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "bank-leak fixture allocation");
  if (image == NULL) {
    return;
  }
  build_bank_image(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "bank-leak machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(8), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == RETURN_TARGET + UINT32_C(4),
          "the bank-leak guest returns to its user target");
  REQUIRE(machine_read_register(instance, 6U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x5a),
          "the user-mode target ran");
  REQUIRE(machine_read_register(instance, 13U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "the user stack pointer is intact after the return");
  REQUIRE(machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "the user link register is intact after the return");
  event = find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U);
  REQUIRE(event != NULL, "the bank-leak return emits one exception event");
  if (event != NULL) {
    REQUIRE(event->from_mode == UINT32_C(0x17) &&
                event->to_mode == UINT32_C(0x10) &&
                event->saved_address == RETURN_TARGET &&
                event->instruction_address == UINT32_C(0x18),
            "the bank-leak return restores the user mode");
  }
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* XBUS-06/XBUS-07: a command-window read before any command returns zero with
   bus OK and consumes nothing. */
static void test_xbus_status_before_command(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_LDR(4), XBUS_COMMAND, 0U},
      {OP_LDR(5), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t poll = UINT32_C(0xff);
  size_t index;
  size_t reads = 0U;
  REQUIRE(image != NULL, "status-before-command fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "status-before-command machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, 1U + 3U * COUNT_OF(ops), observe,
                                   &log, NULL, &stop) == MACHINE_STATUS_BUDGET,
          "a read before any command succeeds");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0)) &&
              reg_is(instance, 5U, UINT32_C(0)),
          "two command-window reads before any command both return zero");
  for (index = 0U; index < log.count; index += 1U) {
    if (log.events[index].kind == MACHINE_EVENT_READ &&
        log.events[index].address == XBUS_COMMAND &&
        log.events[index].bus_status == MACHINE_BUS_OK) {
      reads += 1U;
    }
  }
  REQUIRE(reads == 2U, "both pre-command reads answer bus OK");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0),
          "no queued response leaves the poll status clear");
  machine_destroy(instance);
}

/* XBUS-06/XBUS-07: a complete 0x83 identify queues STAT_VALID and raises
   expansion-bus interrupt 2 only. */
static void test_xbus_status_valid(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t poll = UINT32_C(0);
  uint32_t peek = UINT32_C(0);
  REQUIRE(image != NULL, "status-valid fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "status-valid machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "a seven-byte 0x83 identify completes");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0x10),
          "STAT_VALID is set while the response has bytes");
  REQUIRE(machine_inspect_word(instance, XBUS_COMMAND, &peek) ==
                  MACHINE_STATUS_OK &&
              peek == UINT32_C(0x83),
          "the first queued byte is readable without consuming it");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x00000004),
          "identify raises expansion-bus interrupt 2 only");
  machine_destroy(instance);
}

/* XBUS-07: the twelve authored bytes read back in order through the cursor. */
static void test_xbus_identify_read_order(void) {
  static const uint32_t expected[12] = {
      UINT32_C(0x83), UINT32_C(0x00), UINT32_C(0x10), UINT32_C(0x00),
      UINT32_C(0x01), UINT32_C(0x00), UINT32_C(0x00), UINT32_C(0x00),
      UINT32_C(0x00), UINT32_C(0x00), UINT32_C(0x00), UINT32_C(0xe1)};
  static const unsigned regs[12] = {0U, 1U, 4U, 5U, 6U,
                                    7U, 8U, 9U, 10U, 11U, 12U, 3U};
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(1), XBUS_COMMAND, 0U},
      {OP_LDRB(4), XBUS_COMMAND, 0U},
      {OP_LDRB(5), XBUS_COMMAND, 0U},
      {OP_LDRB(6), XBUS_COMMAND, 0U},
      {OP_LDRB(7), XBUS_COMMAND, 0U},
      {OP_LDRB(8), XBUS_COMMAND, 0U},
      {OP_LDRB(9), XBUS_COMMAND, 0U},
      {OP_LDRB(10), XBUS_COMMAND, 0U},
      {OP_LDRB(11), XBUS_COMMAND, 0U},
      {OP_LDRB(12), XBUS_COMMAND, 0U},
      {OP_LDRB(3), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t poll = UINT32_C(0xff);
  size_t index;
  REQUIRE(image != NULL, "identify-order fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "identify-order machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "the twelve status reads drain the response");
  for (index = 0U; index < 12U; index += 1U) {
    REQUIRE(reg_is(instance, regs[index], expected[index]),
            "each status read returns the next authored byte in order");
  }
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0),
          "STAT_VALID clears after the twelfth read");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x00000004),
          "identify still reports only bit 2 after the drain");
  machine_destroy(instance);
}

/* XBUS-07: a word read returns the byte zero-extended and consumes one byte,
   so the next byte read is the second byte. */
static void test_xbus_word_read_consumes_one(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDR(4), XBUS_COMMAND, 0U},
      {OP_LDRB(5), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, "word-read fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "word-read machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "a word read of the command window succeeds");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0x83)),
          "the word read returns the first byte zero-extended");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0x00)),
          "the word read consumed one byte, so the byte read is the second");
  machine_destroy(instance);
}

/* XBUS-07: a post-drain read returns zero with bus OK and does not advance. */
static void test_xbus_post_drain(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(1), XBUS_COMMAND, 0U},
      {OP_LDRB(4), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t poll = UINT32_C(0xff);
  REQUIRE(image != NULL, "post-drain fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "post-drain machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "the twelve reads drain the response");
  REQUIRE(reg_is(instance, 1U, UINT32_C(0)) &&
              reg_is(instance, 4U, UINT32_C(0)),
          "each post-drain read returns zero and does not advance");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0),
          "the drained response leaves STAT_VALID clear");
  machine_destroy(instance);
}

/* XBUS-07: a block load that crosses the window end fails and restores the
   pre-load cursor. */
static void test_xbus_block_load_rollback(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDM2, XBUS_COMMAND + 0x3cU, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t peek = UINT32_C(0);
  uint32_t poll = UINT32_C(0);
  REQUIRE(image != NULL, "block-rollback fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "block-rollback machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_DATA_UNMAPPED &&
              stop.stage == MACHINE_STAGE_DATA_READ,
          "a block load that crosses the window end fails");
  REQUIRE(machine_inspect_word(instance, XBUS_COMMAND, &peek) ==
                  MACHINE_STATUS_OK &&
              peek == UINT32_C(0x83),
          "the failed block load restores the pre-load cursor");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0x10),
          "the failed block load consumes no status byte");
  machine_destroy(instance);
}

/* XBUS-07: inspection is side-effect-free; it never moves the cursor. */
static void test_xbus_inspect_side_effect_free(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDRB(4), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t first = UINT32_C(0);
  uint32_t second = UINT32_C(0);
  REQUIRE(image != NULL, "inspect fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "inspect machine create");
  if (instance == NULL) {
    return;
  }
  /* The first eight operations arm the response; the ninth reads one byte. */
  REQUIRE(machine_advance(instance, 1U + 3U * 8U, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "the guest reaches the status read");
  REQUIRE(machine_inspect_word(instance, XBUS_COMMAND, &first) ==
                  MACHINE_STATUS_OK &&
              first == UINT32_C(0x83),
          "the first inspection returns the first byte");
  REQUIRE(machine_inspect_word(instance, XBUS_COMMAND, &second) ==
                  MACHINE_STATUS_OK &&
              second == UINT32_C(0x83),
          "the second inspection returns the same byte");
  REQUIRE(machine_advance(instance, UINT64_C(3), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "the guest status read runs");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0x83)),
          "inspection did not consume the byte the guest then reads");
  machine_destroy(instance);
}

/* XBUS-06: an eighth command byte answers bus OK, appends nothing and leaves
   the queued response intact. */
static void test_xbus_eighth_byte(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x1cU, 0x00000055U},
      {OP_LDR(4), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t poll = UINT32_C(0);
  const machine_event *last = NULL;
  size_t index;
  size_t writes = 0U;
  REQUIRE(image != NULL, "eighth-byte fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "eighth-byte machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, 1U + 3U * COUNT_OF(ops), observe,
                                   &log, NULL, &stop) == MACHINE_STATUS_BUDGET,
          "the eighth command byte does not fault");
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_REJECTED,
          "the eighth command byte sets the rejected result");
  for (index = 0U; index < log.count; index += 1U) {
    if (log.events[index].kind == MACHINE_EVENT_WRITE &&
        log.events[index].address == XBUS_COMMAND + 0x1cU) {
      writes += 1U;
      last = &log.events[index];
    }
  }
  REQUIRE(writes == 1U && last != NULL &&
              last->bus_status == MACHINE_BUS_OK,
          "the eighth command byte answers bus OK");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              poll == UINT32_C(0x10),
          "the eighth command byte does not clear the queued response");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0x83)),
          "the queued response still reads its first byte");
  machine_destroy(instance);
}

/* XBUS-06: the 0x10 READ path still reaches IN_FLIGHT and raises only bit 29. */
static void test_xbus_read_path_unchanged(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000010U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000001U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000001U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000001U},
      {OP_STR, XBUS_DMA_ADDRESS, 0x00002000U},
      {OP_STR, XBUS_DMA_LENGTH, 0x00000800U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, "read-path fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine_media(image);
  free(image);
  REQUIRE(instance != NULL, "read-path machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(80), NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          "the 0x10 READ guest runs");
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE,
          "the 0x10 READ path still completes");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x20000000),
          "the 0x10 READ path raises only bit 29, not the identify bit");
  machine_destroy(instance);
}

static void build_export_return8(uint8_t *image) {
  build_return_image(image, RETURN_FORM_8, 1);
}

static void build_export_return4(uint8_t *image) {
  build_return_image(image, RETURN_FORM_4, 1);
}

static void build_export_return0(uint8_t *image) {
  build_return_image(image, RETURN_FORM_0, 1);
}

static void build_export_nospsr(uint8_t *image) {
  build_return_image(image, RETURN_FORM_8, 0);
}

/* XBUS-06/XBUS-07: select zero, send the seven-byte 0x83 identify, read the
   poll word and the twelve status bytes, then stop on an undefined
   instruction. */
static void build_export_xbus_identify(uint8_t *image) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDR(4), XBUS_POLL, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
      {OP_LDRB(0), XBUS_COMMAND, 0U},
  };
  build_ops_image(image, ops, COUNT_OF(ops), OP_UNDEFINED);
}

static int write_named_fixture(const char *name, const char *path) {
  static const struct {
    const char *name;
    void (*build)(uint8_t *image);
  } exports[] = {
      {"return8", build_export_return8},
      {"return4", build_export_return4},
      {"return0", build_export_return0},
      {"nospsr", build_export_nospsr},
      {"shifted", build_shifted_image},
      {"bankleak", build_bank_image},
      {"xbus-identify", build_export_xbus_identify},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  size_t index;
  int okay = 0;
  if (image == NULL) {
    return 0;
  }
  for (index = 0U; index < COUNT_OF(exports); index += 1U) {
    if (strcmp(exports[index].name, name) == 0) {
      exports[index].build(image);
      okay = write_bytes(path, image, EXCEPTION_IMAGE_SIZE);
      break;
    }
  }
  free(image);
  return okay;
}

int main(int argc, char **argv) {
  if (argc == 3 && strncmp(argv[1], "--write-", 8U) == 0) {
    return write_named_fixture(argv[1] + 8, argv[2]) ? EXIT_SUCCESS
                                                     : EXIT_FAILURE;
  }
  if (argc != 1) {
    (void)fprintf(stderr, "usage: exception_witness [--write-<name> PATH]\n");
    return EXIT_FAILURE;
  }
  test_return_forms();
  test_no_saved_status();
  test_shifted_movs_refused();
  test_bank_leak();
  test_xbus_status_before_command();
  test_xbus_status_valid();
  test_xbus_identify_read_order();
  test_xbus_word_read_consumes_one();
  test_xbus_post_drain();
  test_xbus_block_load_rollback();
  test_xbus_inspect_side_effect_free();
  test_xbus_eighth_byte();
  test_xbus_read_path_unchanged();
  if (failures != 0U) {
    (void)fprintf(stderr, "exception witness: %u assertion(s) failed\n",
                  failures);
    return EXIT_FAILURE;
  }
  (void)puts("exception witness: pass");
  return EXIT_SUCCESS;
}
