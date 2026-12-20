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
  if (failures != 0U) {
    (void)fprintf(stderr, "exception witness: %u assertion(s) failed\n",
                  failures);
    return EXIT_FAILURE;
  }
  (void)puts("exception witness: pass");
  return EXIT_SUCCESS;
}
