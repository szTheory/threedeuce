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

/* FIQ delivery: the authored vector, a handler placed clear of the ops code,
   the CLIO pending read/clear and the two mask banks. The ops guest runs from
   the permanent ROM window, so its instruction addresses carry that base. */
#define FIQ_VECTOR UINT32_C(0x1c)
#define FIQ_HANDLER UINT32_C(0x200)
#define FIQ_PENDING UINT32_C(0x03400040)
#define FIQ_PENDING_CLEAR UINT32_C(0x03400044)
#define FIQ_MASK0_SET UINT32_C(0x03400048)
#define FIQ_MASK1_SET UINT32_C(0x03400068)
#define FIQ_CODE_BASE UINT32_C(0x03000000)

/* The seven command-window stores of the authored 0x83 identify. */
#define FIQ_IDENTIFY_OPS                                                       \
  {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},                                \
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},                            \
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},                            \
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},                            \
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},                            \
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},                            \
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U}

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
#define OP_LDM2_W UINT32_C(0xe8b20018) /* LDMIA r2!, {r3, r4}. */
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

/* XBUS-10: a different-unit reselect drops a queued identify response on both
   select paths. After the reselect the poll byte has no STAT_VALID, a command
   read returns zero, and a fresh identify after re-selecting unit zero starts
   at index zero. */
static void check_reselect_drops_response(const guest_op *ops, size_t count,
                                          const char *label) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, label);
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, count, OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, label);
  if (instance == NULL) {
    return;
  }
  /* The drop case selects a different unit, so make unit one present. This is
     a control-only fact and does not change the model. */
  REQUIRE(machine_set_xbus_unit(instance, 1U, 1) == MACHINE_STATUS_OK, label);
  REQUIRE(machine_advance(instance, 1U + 3U * count, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          label);
  REQUIRE(reg_is(instance, 4U, UINT32_C(0)),
          "the reselect drops the queued response's STAT_VALID");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0)),
          "a command read after the reselect returns zero");
  REQUIRE(reg_is(instance, 6U, UINT32_C(0x83)),
          "a fresh identify after the reselect starts at index zero");
  machine_destroy(instance);
}

static void test_xbus_reselect_drops_response(void) {
  static const guest_op word_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {OP_LDR(4), XBUS_POLL, 0U},
      {OP_LDR(5), XBUS_COMMAND, 0U},
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDRB(6), XBUS_COMMAND, 0U},
  };
  static const guest_op byte_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_STRB, XBUS_SELECT, 0x00000001U},
      {OP_LDR(4), XBUS_POLL, 0U},
      {OP_LDR(5), XBUS_COMMAND, 0U},
      {OP_STRB, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDRB(6), XBUS_COMMAND, 0U},
  };
  check_reselect_drops_response(word_ops, COUNT_OF(word_ops),
                                "the word reselect guest runs");
  check_reselect_drops_response(byte_ops, COUNT_OF(byte_ops),
                                "the byte reselect guest runs");
}

/* XBUS-10: a same-unit re-select retains the queued identify response and its
   read cursor on both select paths. The helper asserts the four lifecycle
   points from values the op array captured: STAT_VALID and the first two
   authored bytes after the identify; STAT_VALID and the third authored byte
   after the same-unit re-select; a dropped response after a different-unit
   select; and a cleared status after a drain whose last read is the authored
   0xe1. A cursor reset would fail the third-byte assertion, a dropped response
   would fail the retention assertion, and a drain that never queued would fail
   the last-byte assertion. */
static void check_same_unit_retains_response(const guest_op *ops, size_t count,
                                             const char *label) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  REQUIRE(image != NULL, label);
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, count, OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, label);
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * count, NULL, NULL, &stop) ==
              MACHINE_STATUS_BUDGET,
          label);
  REQUIRE(reg_is(instance, 7U, UINT32_C(0x10)),
          "the identify sets STAT_VALID before the re-select");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0x83)) &&
              reg_is(instance, 5U, UINT32_C(0x00)),
          "the first two authored bytes read before the re-select");
  REQUIRE(reg_is(instance, 6U, UINT32_C(0x10)),
          "a same-unit re-select retains STAT_VALID");
  REQUIRE(reg_is(instance, 8U, UINT32_C(0x10)),
          "the same-unit re-select keeps the cursor at the third byte");
  REQUIRE(reg_is(instance, 9U, UINT32_C(0)) &&
              reg_is(instance, 10U, UINT32_C(0)),
          "a different-unit select drops the response and clears STAT_VALID");
  REQUIRE(reg_is(instance, 11U, UINT32_C(0)),
          "draining the response clears STAT_VALID");
  /* The last drain read captured the final authored byte, so this proves the
     second identify queued a response and every byte was drained. */
  REQUIRE(reg_is(instance, 0U, UINT32_C(0xe1)),
          "the second identify queued and the drain reached its last byte");
  machine_destroy(instance);
}

static void test_xbus_same_unit_retains_response(void) {
  static const guest_op word_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDR(7), XBUS_POLL, 0U},
      {OP_LDRB(4), XBUS_COMMAND, 0U},
      {OP_LDRB(5), XBUS_COMMAND, 0U},
      /* The nonzero upper byte pins the truncated comparison: the stored unit
         is still zero, so a full-word comparison would wrongly drop. */
      {OP_STR, XBUS_SELECT, 0x00000100U},
      {OP_LDR(6), XBUS_POLL, 0U},
      {OP_LDRB(8), XBUS_COMMAND, 0U},
      {OP_STR, XBUS_SELECT, 0x0000000fU},
      {OP_LDR(9), XBUS_POLL, 0U},
      {OP_LDRB(10), XBUS_COMMAND, 0U},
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
      {OP_LDR(11), XBUS_POLL, 0U},
  };
  static const guest_op byte_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDR(7), XBUS_POLL, 0U},
      {OP_LDRB(4), XBUS_COMMAND, 0U},
      {OP_LDRB(5), XBUS_COMMAND, 0U},
      {OP_STRB, XBUS_SELECT, 0x00000000U},
      {OP_LDR(6), XBUS_POLL, 0U},
      {OP_LDRB(8), XBUS_COMMAND, 0U},
      {OP_STRB, XBUS_SELECT, 0x0000000fU},
      {OP_LDR(9), XBUS_POLL, 0U},
      {OP_LDRB(10), XBUS_COMMAND, 0U},
      {OP_STRB, XBUS_SELECT, 0x00000000U},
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
      {OP_LDR(11), XBUS_POLL, 0U},
  };
  check_same_unit_retains_response(word_ops, COUNT_OF(word_ops),
                                   "the word same-unit reselect guest runs");
  check_same_unit_retains_response(byte_ops, COUNT_OF(byte_ops),
                                   "the byte same-unit reselect guest runs");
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

/* XBUS-06/XBUS-07: identify completes for selected unit zero only. The same
   seven-byte 0x83 command sent to present non-zero unit 0x0F is rejected: no
   response is queued, STAT_VALID stays clear and no interrupt is raised. */
static void test_xbus_identify_nonzero_unit(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x0000000fU},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
      {OP_LDR(4), XBUS_COMMAND, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t poll = UINT32_C(0xff);
  REQUIRE(image != NULL, "nonzero-unit identify fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "nonzero-unit identify machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, 1U + 3U * COUNT_OF(ops), NULL, NULL,
                          &stop) == MACHINE_STATUS_BUDGET,
          "the nonzero-unit identify command does not fault");
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_REJECTED,
          "identify is rejected for a selected unit other than zero");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &poll) ==
                  MACHINE_STATUS_OK &&
              (poll & UINT32_C(0x10)) == UINT32_C(0),
          "the rejected identify leaves STAT_VALID clear");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0),
          "the rejected identify raises no interrupt");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0)),
          "the rejected identify queues no status byte");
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

/* XBUS-08/CPU-08: the abort vector, the ABT state and the AbortBits cause. */
#define ABORT_BITS UINT32_C(0x03300020)
#define ABORT_BITS_CLIOT UINT32_C(0x00000004)
/* The ops builder jumps to the permanent ROM window, so its guest addresses
   carry the ROM base; build_abort_main branches to 0x40 in the low overlay. */
#define CODE_BASE UINT32_C(0x03000000)

/* The shared main guest: clear I and F, select absent unit 1 and read the poll
   word. The faulting load sits at 0x58 and links 0x60. */
static void build_abort_main(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xea00000e)); /* B 0x40. */
  put_be32(image, (size_t)0x40, UINT32_C(0xe59f6038)); /* LDR r6, [0x80]. */
  put_be32(image, (size_t)0x44, UINT32_C(0xe121f006)); /* MSR CPSR_c, r6. */
  put_be32(image, (size_t)0x48, UINT32_C(0xe59f2034)); /* LDR r2, [0x84]. */
  put_be32(image, (size_t)0x4c, UINT32_C(0xe59f3034)); /* LDR r3, [0x88]. */
  put_be32(image, (size_t)0x50, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x54, UINT32_C(0xe59f2030)); /* LDR r2, [0x8c]. */
  put_be32(image, (size_t)0x58, UINT32_C(0xe5925000)); /* LDR r5, [r2]. */
  put_be32(image, (size_t)0x5c, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, (size_t)0x80, UINT32_C(0x00000013)); /* SVC, I clear, F clear. */
  put_be32(image, (size_t)0x84, XBUS_SELECT);
  put_be32(image, (size_t)0x88, UINT32_C(0x00000001)); /* Unit 1 is absent. */
  put_be32(image, (size_t)0x8c, XBUS_POLL);
}

/* XBUS-08/CPU-08: the byte-width twin of build_abort_main. The faulting load
   is LDRB r5, [r5] at 0x58, so the byte read path's presence guard is the one
   under test. r5 is pre-loaded with the nonzero poll address, which the aborted
   read cannot produce, so a committed destination write would be observable. */
static void build_abort_byte_main(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xea00000e)); /* B 0x40. */
  put_be32(image, (size_t)0x40, UINT32_C(0xe59f6038)); /* LDR r6, [0x80]. */
  put_be32(image, (size_t)0x44, UINT32_C(0xe121f006)); /* MSR CPSR_c, r6. */
  put_be32(image, (size_t)0x48, UINT32_C(0xe59f2034)); /* LDR r2, [0x84]. */
  put_be32(image, (size_t)0x4c, UINT32_C(0xe59f3034)); /* LDR r3, [0x88]. */
  put_be32(image, (size_t)0x50, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x54, UINT32_C(0xe59f5030)); /* LDR r5, [0x8c]. */
  put_be32(image, (size_t)0x58, UINT32_C(0xe5d55000)); /* LDRB r5, [r5]. */
  put_be32(image, (size_t)0x5c, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, (size_t)0x80, UINT32_C(0x00000013)); /* SVC, I and F clear. */
  put_be32(image, (size_t)0x84, XBUS_SELECT);
  put_be32(image, (size_t)0x88, UINT32_C(0x00000001)); /* Unit 1 is absent. */
  put_be32(image, (size_t)0x8c, XBUS_POLL);
}

/* A plain spin handler at the abort vector, for controls that only observe the
   entry state. */
static void put_abort_spin(uint8_t *image) {
  put_be32(image, (size_t)0x10, UINT32_C(0xeafffffe)); /* B . */
}

static void build_ops_abort_image(uint8_t *image, const guest_op *ops,
                                  size_t count, uint32_t terminator) {
  build_ops_image(image, ops, count, terminator);
  put_abort_spin(image);
}

static void test_abort_entry_state(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t value = UINT32_C(0);
  size_t index;
  size_t read_index = 0U;
  size_t abort_index = 0U;
  int read_seen = 0;
  int abort_seen = 0;
  REQUIRE(image != NULL, "abort-entry fixture allocation");
  if (image == NULL) {
    return;
  }
  build_abort_main(image);
  /* Pre-load the destination with the nonzero poll address, which the aborted
     read cannot produce, and use it as the base too so the layout and tick
     count are unchanged. A committed destination write would make r5 zero. */
  put_be32(image, (size_t)0x54, UINT32_C(0xe59f5030)); /* LDR r5, [0x8c]. */
  put_be32(image, (size_t)0x58, UINT32_C(0xe5955000)); /* LDR r5, [r5]. */
  put_be32(image, (size_t)0x10, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe10f1000)); /* MRS r1, CPSR. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe59f2010)); /* LDR r2, [0x30]. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xe3a03000)); /* MOV r3, #0. */
  put_be32(image, (size_t)0x20, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x24, UINT32_C(0xeafffffe)); /* B . */
  put_be32(image, (size_t)0x30, ABORT_BITS);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "abort-entry machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x18),
          "the abort handler reads SPSR and CPSR");
  REQUIRE(machine_read_register(instance, 0U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x13),
          "SPSR_abt is the pre-abort CPSR exactly");
  REQUIRE(machine_read_register(instance, 1U, &value) == MACHINE_STATUS_OK &&
              (value & UINT32_C(0x1f)) == UINT32_C(0x17) &&
              (value & UINT32_C(0x80)) != UINT32_C(0) &&
              (value & UINT32_C(0x40)) == UINT32_C(0),
          "abort entry sets I and leaves F unchanged");
  REQUIRE(machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x60),
          "LR_abt is the faulting instruction plus eight");
  REQUIRE(machine_read_register(instance, 5U, &value) == MACHINE_STATUS_OK &&
              value == XBUS_POLL,
          "the aborted load commits no destination register");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "abort entry latches the CLIO timeout bit");
  for (index = 0U; index < log.count; index += 1U) {
    const machine_event *event = &log.events[index];
    if (event->kind == MACHINE_EVENT_READ &&
        event->address == XBUS_POLL) {
      read_seen = 1;
      read_index = index;
      REQUIRE(event->bus_status == MACHINE_BUS_ABORT &&
                  event->access == MACHINE_ACCESS_WORD &&
                  event->value == UINT32_C(0) &&
                  event->instruction_address == UINT32_C(0x58),
              "the refused poll read is a word-width abort event");
    }
    if (event->kind == MACHINE_EVENT_EXCEPTION &&
        event->exception == MACHINE_EXCEPTION_DATA_ABORT) {
      abort_seen = 1;
      abort_index = index;
      REQUIRE(event->from_mode == UINT32_C(0x13) &&
                  event->to_mode == UINT32_C(0x17) &&
                  event->vector == UINT32_C(0x10) &&
                  event->saved_address == UINT32_C(0x60) &&
                  event->instruction_address == UINT32_C(0x58) &&
                  event->mode == UINT32_C(0x17),
              "the abort event names its modes, vector and link");
    }
  }
  REQUIRE(read_seen != 0, "the refused poll read is observed");
  REQUIRE(abort_seen != 0, "the data-abort entry is observed");
  REQUIRE(read_seen != 0 && abort_seen != 0 && read_index < abort_index,
          "the refused read is emitted before the exception event");
  REQUIRE(machine_advance(instance, UINT64_C(3), NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x24),
          "the handler writes zero to the abort bits");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "a zero write clears AbortBits");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

static void test_abort_retry(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "abort-retry fixture allocation");
  if (image == NULL) {
    return;
  }
  build_abort_main(image);
  put_be32(image, (size_t)0x10, UINT32_C(0xe59f0008)); /* LDR r0, [0x20]. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe3a01000)); /* MOV r1, #0. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe5801000)); /* STR r1, [r0]. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x20, XBUS_SELECT);
  put_be32(image, (size_t)0x24, UINT32_C(0xeafffffe)); /* B . */
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "abort-retry machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(13), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x5c),
          "the handler selects a present unit and the retried poll runs");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0)),
          "the retried poll read succeeds");
  REQUIRE(reg_is(instance, 2U, XBUS_POLL),
          "the retried read leaves its base unchanged");
  event = find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U);
  REQUIRE(event != NULL, "the handler returns with SUBS pc, lr, #8");
  if (event != NULL) {
    REQUIRE(event->saved_address == UINT32_C(0x58) &&
                event->from_mode == UINT32_C(0x17) &&
                event->to_mode == UINT32_C(0x13),
            "the return event names the retry target and restored mode");
  }
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) != NULL,
          "the first poll aborts");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 1U) == NULL,
          "the retried poll does not re-abort");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "the present unit reads the poll normally");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* XBUS-08/CPU-08: a byte-width poll read of a selected absent unit enters the
   data abort, commits no destination byte, and succeeds when the handler
   selects a present unit and retries the byte load. The destination is
   pre-loaded with the poll address, so the abort-entry assertion would fail if
   the aborted read committed its destination. */
static void test_abort_byte_poll(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  size_t index;
  size_t read_seen = 0U;
  size_t abort_seen = 0U;
  REQUIRE(image != NULL, "byte-abort fixture allocation");
  if (image == NULL) {
    return;
  }
  build_abort_byte_main(image);
  put_be32(image, (size_t)0x10, UINT32_C(0xe59f0008)); /* LDR r0, [0x20]. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe3a01000)); /* MOV r1, #0. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe5801000)); /* STR r1, [r0]. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x20, XBUS_SELECT);
  put_be32(image, (size_t)0x24, UINT32_C(0xeafffffe)); /* B . */
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "byte-abort machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(8), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the byte poll abort enters the abort vector");
  REQUIRE(reg_is(instance, 5U, XBUS_POLL),
          "the aborted byte load commits no destination register");
  REQUIRE(machine_advance_observed(instance, UINT64_C(5), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x5c),
          "the handler selects a present unit and the retried byte poll runs");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0)),
          "the retried byte poll succeeds");
  for (index = 0U; index < log.count; index += 1U) {
    event = &log.events[index];
    if (event->kind == MACHINE_EVENT_READ && event->address == XBUS_POLL) {
      read_seen += 1U;
      if (event->bus_status == MACHINE_BUS_ABORT) {
        abort_seen += 1U;
        REQUIRE(event->access == MACHINE_ACCESS_BYTE &&
                    event->value == UINT32_C(0) &&
                    event->instruction_address == UINT32_C(0x58),
                "the refused poll byte read is a byte-width abort event");
      }
    }
  }
  REQUIRE(read_seen == 2U,
          "the byte poll reads once before and once after the abort");
  REQUIRE(abort_seen == 1U,
          "only the first byte poll read answers the abort bus");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) != NULL,
          "the byte poll abort enters the data abort");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 1U) == NULL,
          "the retried byte poll does not re-abort");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* CPU-08: a faulting post-indexed load with writeback commits neither the
   destination nor the base increment. r5 is pre-loaded with a sentinel the
   aborted read cannot produce, and r2 holds the nonzero poll address, so a
   committed destination or writeback would be observable. */
static void test_abort_writeback_no_commit(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {UINT32_C(0xe3a050aa), 0U, 0U},        /* MOV r5, #0xaa. */
      {UINT32_C(0xe4925004), XBUS_POLL, 0U}, /* LDR r5, [r2], #4. */
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "writeback-abort fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_abort_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "writeback-abort machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the faulting writeback load enters the abort");
  REQUIRE(reg_is(instance, 2U, XBUS_POLL),
          "the aborted writeback load leaves its base unchanged");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0xaa)),
          "the aborted writeback load commits no destination register");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "the writeback abort latches the cause");
  event = find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U);
  REQUIRE(event != NULL, "the writeback load emits a data-abort event");
  if (event != NULL) {
    REQUIRE(event->instruction_address == CODE_BASE + UINT32_C(0x60) &&
                event->saved_address == CODE_BASE + UINT32_C(0x68),
            "the writeback abort links the load plus eight");
  }
  machine_destroy(instance);
}

static void test_abort_reentry(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "abort-reentry fixture allocation");
  if (image == NULL) {
    return;
  }
  build_abort_main(image);
  put_be32(image, (size_t)0x10, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x14, UINT32_C(0xeafffffe)); /* B . */
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "abort-reentry machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the unchanged condition re-enters the abort vector");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) != NULL &&
              find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 1U) != NULL,
          "the handler that changes nothing re-aborts");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U) != NULL,
          "the first entry returned before re-aborting");
  REQUIRE(machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x60),
          "the second entry links the faulting instruction plus eight");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "the second abort keeps the latch set");
  machine_destroy(instance);
}

static void test_xbus_presence_overrides(void) {
  static const guest_op absent_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_LDR(5), XBUS_POLL, 0U},
  };
  static const guest_op present_ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {OP_LDR(5), XBUS_POLL, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  REQUIRE(image != NULL, "presence-override fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_abort_image(image, absent_ops, COUNT_OF(absent_ops), OP_SPIN);
  instance = new_exception_machine(image);
  REQUIRE(instance != NULL, "presence-override absent machine create");
  if (instance == NULL) {
    free(image);
    return;
  }
  REQUIRE(machine_set_xbus_unit(instance, 0U, 0) == MACHINE_STATUS_OK,
          "unit zero can be made absent");
  REQUIRE(machine_set_xbus_unit(instance, 2U, 2) == MACHINE_STATUS_INVALID,
          "a present value other than zero or one is refused");
  REQUIRE(machine_set_xbus_unit(NULL, 0U, 1) == MACHINE_STATUS_INVALID,
          "a null instance is refused");
  REQUIRE(machine_advance_observed(instance, UINT64_C(7), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "an overridden-absent unit aborts");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) != NULL,
          "the overridden-absent unit zero aborts");
  machine_destroy(instance);
  (void)memset(&log, 0, sizeof(log));
  build_ops_abort_image(image, present_ops, COUNT_OF(present_ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "presence-override present machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_set_xbus_unit(instance, 1U, 1) == MACHINE_STATUS_OK,
          "unit one can be made present");
  REQUIRE(machine_advance_observed(instance, UINT64_C(7), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == CODE_BASE + UINT32_C(0x58),
          "an overridden-present unit reads normally");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) == NULL,
          "the overridden-present unit does not abort");
  REQUIRE(reg_is(instance, 5U, UINT32_C(0)),
          "the present unit poll returns the idle byte");
  machine_destroy(instance);
}

static void test_abort_unaligned_poll(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {OP_LDR(5), XBUS_POLL + 0x02U, 0U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "unaligned-poll fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "unaligned-poll machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(20), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_DATA_UNALIGNED &&
              stop.stage == MACHINE_STAGE_DATA_READ &&
              stop.cpu_address == CODE_BASE + UINT32_C(0x54),
          "an unaligned poll read keeps its typed stop");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) == NULL,
          "the unaligned read does not enter the abort");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "the unaligned read latches nothing");
  machine_destroy(instance);
}

static void test_abort_split_budget(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "split-budget fixture allocation");
  if (image == NULL) {
    return;
  }
  build_abort_main(image);
  put_abort_spin(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "split-budget machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance(instance, UINT64_C(7), NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x58),
          "the first budget stops before the poll instruction");
  REQUIRE(machine_advance(instance, UINT64_C(1), NULL, NULL, &stop) ==
                  MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the next tick enters the abort at an instruction boundary");
  REQUIRE(machine_read_register(instance, 14U, &value) == MACHINE_STATUS_OK &&
              value == UINT32_C(0x60),
          "the split run links the faulting instruction plus eight");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "the split run latches the cause");
  machine_destroy(instance);
}

/* XBUS-08/XBUS-09: inspection may report the abort but never latches, emits or
   consumes a tick. */
static void test_abort_inspect_side_effect_free(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint64_t ticks;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "abort-inspect fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "abort-inspect machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(4), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == CODE_BASE + UINT32_C(0x4c),
          "the guest selects absent unit one");
  ticks = machine_ticks(instance);
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &value) ==
                  MACHINE_STATUS_DATA_ABORT,
          "inspection reports the absent poll as a data abort");
  REQUIRE(machine_ticks(instance) == ticks,
          "inspection consumes no tick");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "inspection latches nothing");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) == NULL,
          "inspection emits no exception");
  REQUIRE(machine_set_xbus_unit(instance, 1U, 1) == MACHINE_STATUS_OK,
          "unit one can be made present");
  REQUIRE(machine_inspect_word(instance, XBUS_POLL, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "a present unit inspects normally");
  machine_destroy(instance);
}

/* CPU-08: a faulting block load commits no register or writeback. The
   destinations are pre-loaded with sentinels and the base holds the nonzero
   poll address, so any committed write or writeback would be observable. */
static void test_abort_block_load_no_commit(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {UINT32_C(0xe3a040bb), 0U, 0U},      /* MOV r4, #0xbb. */
      {OP_LDM2_W, XBUS_POLL, 0x000000aaU}, /* LDMIA r2!, {r3, r4}. */
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "block-abort fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_abort_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "block-abort machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the faulting block load enters the abort");
  REQUIRE(reg_is(instance, 2U, XBUS_POLL),
          "the block load writeback is not committed");
  REQUIRE(reg_is(instance, 3U, UINT32_C(0xaa)) &&
              reg_is(instance, 4U, UINT32_C(0xbb)),
          "no block-load destination register is committed");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "the block abort latches the cause");
  event = find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U);
  REQUIRE(event != NULL, "the block load emits a data-abort event");
  if (event != NULL) {
    REQUIRE(event->instruction_address == CODE_BASE + UINT32_C(0x60) &&
                event->saved_address == CODE_BASE + UINT32_C(0x68),
            "the block abort links the block instruction plus eight");
  }
  machine_destroy(instance);
}

/* CPU-08: a faulting swap commits no store, destination or base. The
   destination is pre-loaded with a sentinel and the base holds the nonzero poll
   address, so a committed destination or base would be observable. */
static void test_abort_swap_no_commit(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {UINT32_C(0xe1a04003), 0U, 0x0000005aU},        /* MOV r4, r3. */
      {UINT32_C(0xe1023094), XBUS_POLL, 0x000000aaU}, /* SWP r3, r4, [r2]. */
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *event;
  uint32_t value = UINT32_C(0);
  size_t index;
  size_t writes = 0U;
  REQUIRE(image != NULL, "swap-abort fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_abort_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "swap-abort machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(10), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x10),
          "the faulting swap enters the abort");
  REQUIRE(reg_is(instance, 3U, UINT32_C(0xaa)),
          "the swap destination register is not committed");
  REQUIRE(reg_is(instance, 4U, UINT32_C(0x5a)),
          "the swap source register is unchanged");
  REQUIRE(reg_is(instance, 2U, XBUS_POLL),
          "the swap base is unchanged");
  for (index = 0U; index < log.count; index += 1U) {
    if (log.events[index].kind == MACHINE_EVENT_WRITE &&
        log.events[index].address == XBUS_POLL) {
      writes += 1U;
    }
  }
  REQUIRE(writes == 0U, "the aborted swap performs no store");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              (value & ABORT_BITS_CLIOT) != UINT32_C(0),
          "the swap abort latches the cause");
  event = find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U);
  REQUIRE(event != NULL, "the swap emits a data-abort event");
  if (event != NULL) {
    REQUIRE(event->instruction_address == CODE_BASE + UINT32_C(0x60) &&
                event->saved_address == CODE_BASE + UINT32_C(0x68),
            "the swap abort links the swap instruction plus eight");
  }
  machine_destroy(instance);
}

/* XBUS-08: a fetch from the absent poll window stays a terminal fetch stop. */
static void test_abort_fetch_stays_terminal(void) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000001U},
      {UINT32_C(0xe1a0f002), XBUS_POLL, 0U}, /* MOV pc, r2. */
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "fetch-abort fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fetch-abort machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(20), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_FETCH_UNMAPPED &&
              stop.stage == MACHINE_STAGE_FETCH &&
              stop.cpu_address == XBUS_POLL,
          "a fetch from the absent poll window is a terminal fetch stop");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U) == NULL,
          "the fetch does not enter the abort");
  REQUIRE(machine_inspect_word(instance, ABORT_BITS, &value) ==
                  MACHINE_STATUS_OK &&
              value == UINT32_C(0),
          "the fetch latches nothing");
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

/* XBUS-08/CPU-08: select absent unit 1 and poll, entering the abort. The
   handler selects present unit zero and returns with SUBS pc, lr, #8, so the
   retried poll succeeds; the guest then stops on an undefined instruction. */
static void build_export_data_abort(uint8_t *image) {
  build_abort_main(image);
  put_be32(image, (size_t)0x10, UINT32_C(0xe59f0008)); /* LDR r0, [0x20]. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe3a01000)); /* MOV r1, #0. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe5801000)); /* STR r1, [r0]. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x20, XBUS_SELECT);
  put_be32(image, (size_t)0x5c, OP_UNDEFINED);
}

/* The negative control: branch to the abort vector with no abort at all. The
   target is an undefined instruction, so the guest stops there without a
   delivery line. */
static void build_export_data_abort_jump(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xea000002)); /* B 0x10. */
  put_be32(image, (size_t)0x10, OP_UNDEFINED);
}

/* FIQ-01/FIQ-02: the authored identify raises pending bit 2 with mask bank 0
   bit 2 set and F clear, so the next boundary enters FIQ at 0x1c. The handler
   reads SPSR and CPSR into r0 and r1, clears the pending bit and returns with
   SUBS pc, lr, #4; the guest then stops on an undefined instruction. */
static void build_export_fiq(uint8_t *image) {
  static const guest_op ops[] = {
      {OP_STR, FIQ_MASK0_SET, 0x00000004U}, /* Unmask bit 2. */
      {UINT32_C(0xe321f013), 0U, 0U}, /* MSR CPSR_c, #0x13: I and F clear. */
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  build_ops_image(image, ops, COUNT_OF(ops), OP_UNDEFINED);
  put_be32(image, (size_t)FIQ_VECTOR, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
  put_be32(image, (size_t)0x20, UINT32_C(0xe10f1000)); /* MRS r1, CPSR. */
  put_be32(image, (size_t)0x24, UINT32_C(0xe59f2010)); /* LDR r2, [0x3c]. */
  put_be32(image, (size_t)0x28, UINT32_C(0xe3a03004)); /* MOV r3, #4. */
  put_be32(image, (size_t)0x2c, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x30, UINT32_C(0xe25ef004)); /* SUBS pc, lr, #4. */
  put_be32(image, (size_t)0x3c, FIQ_PENDING_CLEAR);
}

/* The FIQ negative control: branch to 0x1c with no delivery at all. The target
   is an undefined instruction, so the guest stops there without a delivery
   line and the tracer's `swi-vector` stays quiet. */
static void build_export_fiq_jump(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xea000005)); /* B 0x1c. */
  put_be32(image, (size_t)FIQ_VECTOR, OP_UNDEFINED);
}

/* WR-03: six accepted command bytes then a refused unaligned word store in the
   command window. The machine appends nothing for the refused store, so no
   identify completes; a tracer that appends on refused writes would print an
   xbus-identify line for a command the machine never parsed. */
static void build_export_xbus_identify_refused(uint8_t *image) {
  static const guest_op ops[] = {
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x1aU, 0x00000000U},
  };
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
}

/* XBUS-08/CPU-08: select absent unit 1, write one command byte and poll. The
   first poll read after the command write aborts, so the expansion-status line
   carries bus=abort. The handler selects present unit zero and returns with
   SUBS pc, lr, #8, so the retried poll succeeds; the guest then stops on an
   undefined instruction. */
static void build_export_data_abort_status(uint8_t *image) {
  (void)memset(image, 0, EXCEPTION_IMAGE_SIZE);
  put_be32(image, (size_t)0x00, UINT32_C(0xea00000e)); /* B 0x40. */
  put_be32(image, (size_t)0x40, UINT32_C(0xe59f6048)); /* LDR r6, [0x90]. */
  put_be32(image, (size_t)0x44, UINT32_C(0xe121f006)); /* MSR CPSR_c, r6. */
  put_be32(image, (size_t)0x48, UINT32_C(0xe59f2044)); /* LDR r2, [0x94]. */
  put_be32(image, (size_t)0x4c, UINT32_C(0xe59f3044)); /* LDR r3, [0x98]. */
  put_be32(image, (size_t)0x50, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x54, UINT32_C(0xe59f2040)); /* LDR r2, [0x9c]. */
  put_be32(image, (size_t)0x58, UINT32_C(0xe59f3040)); /* LDR r3, [0xa0]. */
  put_be32(image, (size_t)0x5c, UINT32_C(0xe5823000)); /* STR r3, [r2]. */
  put_be32(image, (size_t)0x60, UINT32_C(0xe59f203c)); /* LDR r2, [0xa4]. */
  put_be32(image, (size_t)0x64, UINT32_C(0xe5925000)); /* LDR r5, [r2]. */
  put_be32(image, (size_t)0x68, OP_UNDEFINED);
  put_be32(image, (size_t)0x90, UINT32_C(0x00000013)); /* SVC, I and F clear. */
  put_be32(image, (size_t)0x94, XBUS_SELECT);
  put_be32(image, (size_t)0x98, UINT32_C(0x00000001)); /* Unit 1 is absent. */
  put_be32(image, (size_t)0x9c, XBUS_COMMAND);
  put_be32(image, (size_t)0xa0, UINT32_C(0x00000010)); /* One command byte. */
  put_be32(image, (size_t)0xa4, XBUS_POLL);
  put_be32(image, (size_t)0x10, UINT32_C(0xe59f0008)); /* LDR r0, [0x20]. */
  put_be32(image, (size_t)0x14, UINT32_C(0xe3a01000)); /* MOV r1, #0. */
  put_be32(image, (size_t)0x18, UINT32_C(0xe5801000)); /* STR r1, [r0]. */
  put_be32(image, (size_t)0x1c, UINT32_C(0xe25ef008)); /* SUBS pc, lr, #8. */
  put_be32(image, (size_t)0x20, XBUS_SELECT);
  put_be32(image, (size_t)0x24, UINT32_C(0xeafffffe)); /* B . */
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
      {"xbus-identify-refused", build_export_xbus_identify_refused},
      {"data-abort", build_export_data_abort},
      {"data-abort-status", build_export_data_abort_status},
      {"data-abort-jump", build_export_data_abort_jump},
      {"fiq", build_export_fiq},
      {"fiq-jump", build_export_fiq_jump},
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

/* The FIQ vector jumps to a handler that captures SPSR, CPSR, LR and the five
   FIQ-bank registers into the shared r3-r7, clears pending bit 2 and returns
   with SUBS pc, lr, #4. The captured registers survive the return so the test
   can read them from the restored SVC bank. */
static void put_fiq_entry_handler(uint8_t *image) {
  put_be32(image, (size_t)FIQ_VECTOR, UINT32_C(0xea000077)); /* B 0x200. */
  put_be32(image, (size_t)0x200, UINT32_C(0xe14f0000)); /* MRS r0, SPSR. */
  put_be32(image, (size_t)0x204, UINT32_C(0xe10f1000)); /* MRS r1, CPSR. */
  put_be32(image, (size_t)0x208, UINT32_C(0xe1a0200e)); /* MOV r2, lr. */
  put_be32(image, (size_t)0x20c, UINT32_C(0xe1a03008)); /* MOV r3, r8. */
  put_be32(image, (size_t)0x210, UINT32_C(0xe1a04009)); /* MOV r4, r9. */
  put_be32(image, (size_t)0x214, UINT32_C(0xe1a0500a)); /* MOV r5, r10. */
  put_be32(image, (size_t)0x218, UINT32_C(0xe1a0600b)); /* MOV r6, r11. */
  put_be32(image, (size_t)0x21c, UINT32_C(0xe1a0700c)); /* MOV r7, r12. */
  put_be32(image, (size_t)0x220, UINT32_C(0xe59f8014)); /* LDR r8, [0x23c]. */
  put_be32(image, (size_t)0x224, UINT32_C(0xe3a09004)); /* MOV r9, #4. */
  put_be32(image, (size_t)0x228, UINT32_C(0xe5889000)); /* STR r9, [r8]. */
  put_be32(image, (size_t)0x22c, UINT32_C(0xe25ef004)); /* SUBS pc, lr, #4. */
  put_be32(image, (size_t)0x23c, FIQ_PENDING_CLEAR);
}

/* CPU-10/FIQ-01: an identify raises pending bit 2 with its mask bank 0 bit set
   and F clear, so the next instruction boundary enters FIQ at 0x1c. The
   handler captures the entry state, clears the pending bit and returns with
   SUBS pc, lr, #4. */
static void test_fiq_entry_state(void) {
  static const guest_op ops[] = {
      {UINT32_C(0xe3a08011), 0U, 0U}, /* MOV r8, #0x11. */
      {UINT32_C(0xe3a09022), 0U, 0U}, /* MOV r9, #0x22. */
      {UINT32_C(0xe3a0a033), 0U, 0U}, /* MOV r10, #0x33. */
      {UINT32_C(0xe3a0b044), 0U, 0U}, /* MOV r11, #0x44. */
      {UINT32_C(0xe3a0c055), 0U, 0U}, /* MOV r12, #0x55. */
      {OP_STR, FIQ_MASK0_SET, 0x00000004U}, /* Unmask bit 2. */
      {UINT32_C(0xe321f013), 0U, 0U}, /* MSR CPSR_c, #0x13: I and F clear. */
      {OP_STR, XBUS_SELECT, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x00U, 0x00000083U},
      {OP_STR, XBUS_COMMAND + 0x04U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x08U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x0cU, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x10U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x14U, 0x00000000U},
      {OP_STR, XBUS_COMMAND + 0x18U, 0x00000000U},
  };
  const uint32_t next = FIQ_CODE_BASE + UINT32_C(0x40) +
                        (uint32_t)COUNT_OF(ops) * UINT32_C(12);
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *entry;
  const machine_event *ret;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-entry fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), UINT32_C(0xe1a00000)); /* NOP. */
  put_be32(image, (size_t)(next - FIQ_CODE_BASE + UINT32_C(4)), OP_SPIN);
  put_fiq_entry_handler(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-entry machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(80), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == next + UINT32_C(4),
          "the FIQ handler returns to the spin after the identify");
  entry = find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U);
  REQUIRE(entry != NULL, "one FIQ entry is observed");
  if (entry != NULL) {
    REQUIRE(entry->from_mode == UINT32_C(0x13) &&
                entry->to_mode == UINT32_C(0x11) &&
                entry->vector == FIQ_VECTOR &&
                entry->saved_address == next + UINT32_C(4),
            "the FIQ entry names SVC, FIQ, vector 0x1c and the next instruction "
            "plus four");
  }
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 1U) == NULL,
          "the cleared pending bit is not re-delivered");
  ret = find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U);
  REQUIRE(ret != NULL, "the FIQ handler returns with SUBS pc, lr, #4");
  if (ret != NULL) {
    REQUIRE(ret->from_mode == UINT32_C(0x11) &&
                ret->to_mode == UINT32_C(0x13) && ret->saved_address == next,
            "the FIQ return restores SVC and targets the next instruction");
  }
  REQUIRE(reg_is(instance, 0U, UINT32_C(0x13)),
          "SPSR_fiq is the old CPSR exactly");
  REQUIRE(machine_read_register(instance, 1U, &value) == MACHINE_STATUS_OK &&
              (value & UINT32_C(0x1f)) == UINT32_C(0x11) &&
              (value & UINT32_C(0x40)) != UINT32_C(0) &&
              (value & UINT32_C(0x80)) != UINT32_C(0),
          "FIQ entry sets F and I in FIQ mode");
  REQUIRE(reg_is(instance, 2U, next + UINT32_C(4)),
          "LR_fiq is the next instruction plus four");
  REQUIRE(reg_is(instance, 3U, UINT32_C(0)) && reg_is(instance, 4U, UINT32_C(0)) &&
              reg_is(instance, 5U, UINT32_C(0)) &&
              reg_is(instance, 6U, UINT32_C(0)) &&
              reg_is(instance, 7U, UINT32_C(0)),
          "the handler sees the reset-zero FIQ bank, not the SVC sentinels");
  REQUIRE(reg_is(instance, 8U, UINT32_C(0x11)) &&
              reg_is(instance, 9U, UINT32_C(0x22)) &&
              reg_is(instance, 10U, UINT32_C(0x33)) &&
              reg_is(instance, 11U, UINT32_C(0x44)) &&
              reg_is(instance, 12U, UINT32_C(0x55)),
          "the SVC bank is restored intact after the return");
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &value) ==
                  MACHINE_STATUS_OK &&
              (value & UINT32_C(0x04)) == UINT32_C(0),
          "the handler clear leaves pending bit 2 clear");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* The FIQ vector jumps to a handler that clears the given pending bits through
   the pending-clear address and returns with SUBS pc, lr, #4. r0 carries the
   marker so a test can see the handler ran. */
static void put_fiq_clear_handler(uint8_t *image, uint32_t clear_bits,
                                  uint32_t marker) {
  put_be32(image, (size_t)FIQ_VECTOR, UINT32_C(0xea000077)); /* B 0x200. */
  put_be32(image, (size_t)0x200, UINT32_C(0xe3a00000) | marker); /* MOV r0. */
  put_be32(image, (size_t)0x204, UINT32_C(0xe59f800c)); /* LDR r8, [0x218]. */
  put_be32(image, (size_t)0x208, UINT32_C(0xe59f900c)); /* LDR r9, [0x21c]. */
  put_be32(image, (size_t)0x20c, UINT32_C(0xe5889000)); /* STR r9, [r8]. */
  put_be32(image, (size_t)0x210, UINT32_C(0xe25ef004)); /* SUBS pc, lr, #4. */
  put_be32(image, (size_t)0x218, FIQ_PENDING_CLEAR);
  put_be32(image, (size_t)0x21c, clear_bits);
}

/* The FIQ vector returns with SUBS pc, lr, #4 and never clears pending. */
static void put_fiq_return_only(uint8_t *image) {
  put_be32(image, (size_t)FIQ_VECTOR, UINT32_C(0xe25ef004));
}

/* FIQ-01: pending bit 29 raised by a completed authored sector read is
   delivered at the next boundary and not acknowledged by entry. */
static void test_fiq_bit29(void) {
  static const guest_op ops[] = {
      {OP_STR, FIQ_MASK0_SET, 0x20000000U}, /* Unmask bit 29. */
      {UINT32_C(0xe321f013), 0U, 0U}, /* MSR CPSR_c, #0x13: I and F clear. */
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
  const uint32_t spin = FIQ_CODE_BASE + UINT32_C(0x40) +
                        (uint32_t)COUNT_OF(ops) * UINT32_C(12);
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *entry;
  uint32_t value = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-bit29 fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  put_fiq_clear_handler(image, 0x20000000U, 0x77U);
  instance = new_exception_machine_media(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-bit29 machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(80), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == spin,
          "the bit-29 FIQ handler returns to the spin");
  REQUIRE(machine_sector_status(instance) == MACHINE_SECTOR_COMPLETE,
          "the authored sector read still completes");
  entry = find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U);
  REQUIRE(entry != NULL, "a completed sector read delivers one FIQ");
  if (entry != NULL) {
    REQUIRE(entry->vector == FIQ_VECTOR,
            "the bit-29 FIQ enters at vector 0x1c");
  }
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 1U) == NULL,
          "the cleared bit-29 source is not re-delivered");
  REQUIRE(machine_raised_interrupts(instance) == UINT32_C(0x20000000),
          "the sector read raised exactly bit 29");
  REQUIRE(reg_is(instance, 0U, UINT32_C(0x77)),
          "the bit-29 FIQ handler marker ran");
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &value) ==
                  MACHINE_STATUS_OK &&
              (value & UINT32_C(0x20000000)) == UINT32_C(0),
          "the handler clear leaves pending bit 29 clear");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* Run a fixture that must not deliver, asserting no FIQ event and bit 2 still
   pending. The vector spins, so a delivery is deterministic when a guard is
   removed. */
static void run_fiq_gate_negative(const guest_op *ops, size_t count,
                                  const char *label) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t pending = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-gate fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, count, OP_SPIN);
  put_be32(image, (size_t)FIQ_VECTOR, OP_SPIN);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-gate machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(120), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET,
          label);
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U) == NULL, label);
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &pending) ==
                  MACHINE_STATUS_OK &&
              (pending & UINT32_C(0x04)) != UINT32_C(0),
          label);
  machine_destroy(instance);
}

/* FIQ-01: the F-set, mask-bank-0-clear and mask-bank-1-only negatives stay
   pending and undelivered. */
static void test_fiq_gates(void) {
  static const guest_op fset[] = {
      {OP_STR, FIQ_MASK0_SET, 0x00000004U}, /* Unmask bit 2. */
      {UINT32_C(0xe321f053), 0U, 0U}, /* MSR CPSR_c, #0x53: F set. */
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  static const guest_op masked[] = {
      {UINT32_C(0xe321f013), 0U, 0U}, /* MSR CPSR_c, #0x13: F clear. */
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  static const guest_op mask1only[] = {
      {OP_STR, FIQ_MASK1_SET, 0x00000004U}, /* Unmask bit 2 in bank 1 only. */
      {UINT32_C(0xe321f013), 0U, 0U},
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  run_fiq_gate_negative(fset, COUNT_OF(fset),
                        "an F-set source stays pending and undelivered");
  run_fiq_gate_negative(masked, COUNT_OF(masked),
                        "a mask-bank-0-clear source stays pending and "
                        "undelivered");
  run_fiq_gate_negative(mask1only, COUNT_OF(mask1only),
                        "a mask-bank-1-only source stays pending and "
                        "undelivered");
}

/* FIQ-02: entry does not acknowledge, so a handler that never clears re-enters
   at the next boundary. */
static void test_fiq_no_ack_reentry(void) {
  static const guest_op ops[] = {
      {OP_STR, FIQ_MASK0_SET, 0x00000004U},
      {UINT32_C(0xe321f013), 0U, 0U},
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t pending = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-reentry fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  put_fiq_return_only(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-reentry machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(60), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET,
          "the uncleared FIQ guest spins to the budget");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U) != NULL &&
              find_exception(&log, MACHINE_EXCEPTION_FIQ, 1U) != NULL,
          "an uncleared pending bit re-enters the FIQ at the next boundary");
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &pending) ==
                  MACHINE_STATUS_OK &&
              (pending & UINT32_C(0x04)) != UINT32_C(0),
          "entry leaves the re-entered pending bit set");
  machine_destroy(instance);
}

/* FIQ-02: a handler that clears the pending bit does not re-enter. */
static void test_fiq_no_ack_clear(void) {
  static const guest_op ops[] = {
      {OP_STR, FIQ_MASK0_SET, 0x00000004U},
      {UINT32_C(0xe321f013), 0U, 0U},
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
  };
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  uint32_t pending = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-clear fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  put_fiq_clear_handler(image, 0x00000004U, 0x77U);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-clear machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(60), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET,
          "the cleared FIQ guest spins to the budget");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U) != NULL &&
              find_exception(&log, MACHINE_EXCEPTION_FIQ, 1U) == NULL,
          "a cleared pending bit does not re-enter the FIQ");
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &pending) ==
                  MACHINE_STATUS_OK &&
              (pending & UINT32_C(0x04)) == UINT32_C(0),
          "the clearing handler leaves the pending bit clear");
  machine_destroy(instance);
}

/* FIQ-02: a synchronous data abort is taken during the faulting instruction;
   the FIQ check runs only at the next boundary, so the abort wins the contested
   boundary and the FIQ stays pending until the abort handler clears F. */
static void test_fiq_abort_priority(void) {
  static const guest_op ops[] = {
      {OP_STR, FIQ_MASK0_SET, 0x00000004U}, /* Unmask bit 2. */
      {UINT32_C(0xe321f053), 0U, 0U}, /* MSR CPSR_c, #0x53: F set. */
      {OP_STR, XBUS_SELECT, 0x00000000U},
      FIQ_IDENTIFY_OPS,
      {OP_STR, XBUS_SELECT, 0x00000001U}, /* Select absent unit 1. */
      {OP_LDR(5), XBUS_POLL, 0U},         /* Faulting poll read. */
  };
  const uint32_t fault = FIQ_CODE_BASE + UINT32_C(0x40) +
                         (uint32_t)(COUNT_OF(ops) - 1U) * UINT32_C(12) +
                         UINT32_C(8);
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  const machine_event *abort_entry;
  const machine_event *fiq_entry;
  const machine_event *fiq_return;
  size_t index;
  size_t abort_index = 0U;
  size_t fiq_index = 0U;
  int abort_seen = 0;
  int fiq_seen = 0;
  uint32_t pending = UINT32_C(0);
  REQUIRE(image != NULL, "fiq-priority fixture allocation");
  if (image == NULL) {
    return;
  }
  build_ops_image(image, ops, COUNT_OF(ops), OP_SPIN);
  /* The abort handler clears F without leaving ABT mode, then spins. */
  put_be32(image, (size_t)0x10, UINT32_C(0xe321f017)); /* MSR CPSR_c, #0x17. */
  put_be32(image, (size_t)0x14, UINT32_C(0xeafffffe)); /* B . */
  put_fiq_clear_handler(image, 0x00000004U, 0x77U);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-priority machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(80), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_BUDGET &&
              stop.cpu_address == UINT32_C(0x14),
          "the FIQ returns to the abort handler spin");
  abort_entry = find_exception(&log, MACHINE_EXCEPTION_DATA_ABORT, 0U);
  fiq_entry = find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U);
  REQUIRE(abort_entry != NULL && fiq_entry != NULL,
          "the contested boundary takes the abort and then the FIQ");
  if (abort_entry != NULL) {
    REQUIRE(abort_entry->from_mode == UINT32_C(0x13) &&
                abort_entry->to_mode == UINT32_C(0x17) &&
                abort_entry->vector == UINT32_C(0x10) &&
                abort_entry->saved_address == fault + UINT32_C(8) &&
                abort_entry->instruction_address == fault,
            "the abort entry is the Phase 24 state");
  }
  if (fiq_entry != NULL) {
    REQUIRE(fiq_entry->from_mode == UINT32_C(0x17) &&
                fiq_entry->to_mode == UINT32_C(0x11) &&
                fiq_entry->vector == FIQ_VECTOR &&
                fiq_entry->saved_address == UINT32_C(0x18),
            "the FIQ enters from ABT at the abort handler's next boundary");
  }
  fiq_return = find_exception(&log, MACHINE_EXCEPTION_RETURN, 0U);
  REQUIRE(fiq_return != NULL, "the FIQ handler returns to the abort handler");
  if (fiq_return != NULL) {
    REQUIRE(fiq_return->from_mode == UINT32_C(0x11) &&
                fiq_return->to_mode == UINT32_C(0x17) &&
                fiq_return->saved_address == UINT32_C(0x14),
            "the FIQ return targets the abort handler");
  }
  for (index = 0U; index < log.count; index += 1U) {
    const machine_event *event = &log.events[index];
    if (event->kind == MACHINE_EVENT_EXCEPTION &&
        event->exception == MACHINE_EXCEPTION_DATA_ABORT) {
      abort_seen = 1;
      abort_index = index;
    }
    if (event->kind == MACHINE_EVENT_EXCEPTION &&
        event->exception == MACHINE_EXCEPTION_FIQ) {
      fiq_seen = 1;
      fiq_index = index;
    }
  }
  REQUIRE(abort_seen != 0 && fiq_seen != 0 && abort_index < fiq_index,
          "the data abort entry precedes the FIQ entry");
  REQUIRE(machine_inspect_word(instance, FIQ_PENDING, &pending) ==
                  MACHINE_STATUS_OK &&
              (pending & UINT32_C(0x04)) == UINT32_C(0),
          "the FIQ handler clears the pending bit after the abort");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
}

/* FIQ-01/FIQ-02: a branch to the FIQ vector with no delivery is not reported
   as an entry, and the guest stops on the undefined instruction at 0x1c. */
static void test_fiq_jump_no_delivery(void) {
  uint8_t *image = (uint8_t *)malloc(EXCEPTION_IMAGE_SIZE);
  machine *instance;
  machine_stop stop;
  event_log log = {0};
  REQUIRE(image != NULL, "fiq-jump fixture allocation");
  if (image == NULL) {
    return;
  }
  build_export_fiq_jump(image);
  instance = new_exception_machine(image);
  free(image);
  REQUIRE(instance != NULL, "fiq-jump machine create");
  if (instance == NULL) {
    return;
  }
  REQUIRE(machine_advance_observed(instance, UINT64_C(8), observe, &log, NULL,
                                   &stop) == MACHINE_STATUS_UNSUPPORTED &&
              stop.stage == MACHINE_STAGE_DECODE &&
              stop.cpu_address == FIQ_VECTOR,
          "a jump to the FIQ vector stops on the undefined instruction at 0x1c");
  REQUIRE(find_exception(&log, MACHINE_EXCEPTION_FIQ, 0U) == NULL,
          "a jump to the FIQ vector is not reported as delivery");
  assert_non_exception_fields_zero(&log);
  machine_destroy(instance);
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
  test_xbus_reselect_drops_response();
  test_xbus_same_unit_retains_response();
  test_xbus_block_load_rollback();
  test_xbus_inspect_side_effect_free();
  test_xbus_eighth_byte();
  test_xbus_identify_nonzero_unit();
  test_xbus_read_path_unchanged();
  test_fiq_entry_state();
  test_fiq_bit29();
  test_fiq_gates();
  test_fiq_no_ack_reentry();
  test_fiq_no_ack_clear();
  test_fiq_abort_priority();
  test_fiq_jump_no_delivery();
  test_abort_entry_state();
  test_abort_retry();
  test_abort_byte_poll();
  test_abort_writeback_no_commit();
  test_abort_reentry();
  test_xbus_presence_overrides();
  test_abort_unaligned_poll();
  test_abort_split_budget();
  test_abort_inspect_side_effect_free();
  test_abort_block_load_no_commit();
  test_abort_swap_no_commit();
  test_abort_fetch_stays_terminal();
  if (failures != 0U) {
    (void)fprintf(stderr, "exception witness: %u assertion(s) failed\n",
                  failures);
    return EXIT_FAILURE;
  }
  (void)puts("exception witness: pass");
  return EXIT_SUCCESS;
}
