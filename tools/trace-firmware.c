#include "../src/machine.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

/* The boot stub's fixed delay loop alone is about 2.0 million instructions,
   and the estimated total to the kernel entry is about 2.8 to 3.7 million.
   The cap still bounds a stuck line poll to under 50 guest fields. */
#define TRACE_BUDGET UINT64_C(10000000)
/* Where the unpacked image starts, and the last word of its four-word
   header. */
#define TRACE_KERNEL_IMAGE UINT32_C(0x00010000)
#define TRACE_KERNEL_HEADER_EXIT UINT32_C(0x0001000c)
/* Where the kernel's C code starts. */
#define TRACE_KERNEL_C_ENTRY UINT32_C(0x00011928)
/* Where the kernel creates the operator task. */
#define TRACE_OPERATOR_CREATE UINT32_C(0x00011858)
/* The operator task's entry and the code it unpacks, from static reading. They
   count only when fetched in user mode. */
#define TRACE_OPERATOR_ENTRY UINT32_C(0x00020000)
#define TRACE_OPERATOR_CODE UINT32_C(0x00020100)
#define TRACE_USER_MODE UINT32_C(0x10)
/* The software interrupt vector, and the address after the operator's SWI, from
   static reading. */
#define TRACE_SWI_VECTOR UINT32_C(0x00000008)
#define TRACE_SWI_RETURN UINT32_C(0x00020a30)
#define TRACE_SUPERVISOR_MODE UINT32_C(0x13)
/* Where the RAM device's software interrupt returns. The address is from static
   reading and is unobserved. */
#define TRACE_RAM_DEVICE_RETURN UINT32_C(0x000210f0)
/* The public select, poll and command windows of the expansion bus, sixteen
   words each. The data window after them is not one. The bounds are the
   machine's own. */
#define TRACE_XBUS_SELECT MACHINE_XBUS_SELECT
#define TRACE_XBUS_POLL MACHINE_XBUS_POLL
#define TRACE_XBUS_COMMAND MACHINE_XBUS_COMMAND
#define TRACE_XBUS_END MACHINE_XBUS_END
/* How many returns from supervisor to user mode after swi-return are listed. */
#define TRACE_PRIVATE_RETURN_LIMIT 256U
/* Branch edges are kept for the first 64 KiB of the unpacked image, one per
   source word. */
#define TRACE_BRANCH_END (TRACE_KERNEL_IMAGE + UINT32_C(0x00010000))
#define TRACE_BRANCH_SOURCES 16384U

typedef struct trace_state {
  int first_fetch_seen;
  int permanent_fetch_seen;
  int remap_seen;
  int post_remap_fetch_seen;
  int dram_entry_seen;
  int kernel_image_seen;
  /* The header word expected next, or 0 before the image start. */
  uint32_t kernel_header_next;
  int kernel_header_done;
  int kernel_entry_pending;
  int kernel_entry_seen;
  int kernel_c_entry_seen;
  int operator_create_seen;
  int operator_entry_seen;
  int operator_code_seen;
  int swi_vector_seen;
  int swi_return_seen;
  int ram_return_seen;
  unsigned private_returns;
  uint32_t last_fetch_value;
  uint32_t last_fetch_mode;
  /* The last successful user-mode fetch: its address. */
  uint32_t last_user_address;
  int last_user_seen;
  /* The last fetch from the C entry on, or 0 if it was not from DRAM. */
  uint32_t previous_fetch;
  unsigned char branch_seen[TRACE_BRANCH_SOURCES];
  int expansion_access_seen;
  int expansion_control_read_seen;
  int select_access_seen;
  int command_write_seen;
  int poll_read_after_command_seen;
  int data_fault_seen;
  uint32_t data_fault_address;
  uint32_t data_fault_value;
  machine_event_kind data_fault_kind;
  machine_access data_fault_access;
  /* The authored identify and status model. The command accumulator follows
     the machine: a write to exactly the select register clears it and accepted
     (bus OK) command-window writes append one byte each. */
  uint8_t xbus_command_bytes[7];
  unsigned xbus_command_count;
  int xbus_identify_seen;
  int xbus_status_valid_seen;
  unsigned xbus_status_reads;
  int xbus_status_read_seen;
  int data_abort_entry_seen;
  int data_abort_return_seen;
  int fiq_entry_seen;
  int fiq_return_seen;
} trace_state;

static const char *bus_name(machine_bus_status status) {
  switch (status) {
  case MACHINE_BUS_OK:
    return "ok";
  case MACHINE_BUS_UNMAPPED:
    return "unmapped";
  case MACHINE_BUS_UNALIGNED:
    return "unaligned";
  case MACHINE_BUS_READ_ONLY:
    return "read-only";
  case MACHINE_BUS_ABORT:
    return "abort";
  default:
    return "unknown";
  }
}

static const char *width_name(machine_access access) {
  switch (access) {
  case MACHINE_ACCESS_WORD:
    return "word";
  case MACHINE_ACCESS_BYTE:
    return "byte";
  case MACHINE_ACCESS_BLOCK:
    return "block";
  default:
    return "unknown";
  }
}

/* A non-sequential DRAM fetch within the range, the first time for each
   source address. The line is private: it describes the image's code. */
static void trace_branch(trace_state *state, const machine_event *event) {
  uint32_t from = state->previous_fetch;
  uint32_t to = event->address;
  size_t slot;
  state->previous_fetch = to;
  if (to == from + UINT32_C(4) || from < TRACE_KERNEL_IMAGE ||
      from >= TRACE_BRANCH_END || to < TRACE_KERNEL_IMAGE ||
      to >= TRACE_BRANCH_END) {
    return;
  }
  slot = (size_t)((from - TRACE_KERNEL_IMAGE) / UINT32_C(4));
  if (state->branch_seen[slot] != 0U) {
    return;
  }
  state->branch_seen[slot] = 1U;
  (void)printf("private-branch tick=%" PRIu64 " from=%08" PRIx32
               " to=%08" PRIx32 "\n",
               event->tick, from, to);
}

/* The entry is whatever DRAM fetch follows the header's last word, the first
   time the four header words are fetched in order. Other fetches between them
   are calls out of the header and do not count. Each fetch of the image start
   begins the order again. Only addresses and ticks are printed. */
static void trace_kernel(trace_state *state, const machine_event *event) {
  int from_dram;
  int c_entry_before = state->kernel_c_entry_seen;
  int swi_return_before = state->swi_return_seen;
  if (event->kind != MACHINE_EVENT_FETCH) {
    return;
  }
  from_dram = event->fetch_from_dram;
  if (state->kernel_entry_pending) {
    state->kernel_entry_pending = 0;
    if (from_dram) {
      state->kernel_entry_seen = 1;
      (void)printf("kernel-entry tick=%" PRIu64 " address=%08" PRIx32
                   " mode=%02" PRIx32 "\n",
                   event->tick, event->address, event->mode);
    }
  }
  if (!from_dram) {
    state->previous_fetch = UINT32_C(0); /* Below the range: no edge. */
    return;
  }
  if (state->kernel_entry_seen && !state->kernel_c_entry_seen &&
      event->address == TRACE_KERNEL_C_ENTRY) {
    state->kernel_c_entry_seen = 1;
    (void)printf("kernel-c-entry tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  if (state->kernel_c_entry_seen && !state->operator_create_seen &&
      event->address == TRACE_OPERATOR_CREATE) {
    state->operator_create_seen = 1;
    (void)printf("operator-create tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  if (state->kernel_c_entry_seen && !state->operator_entry_seen &&
      event->address == TRACE_OPERATOR_ENTRY &&
      event->mode == TRACE_USER_MODE) {
    state->operator_entry_seen = 1;
    (void)printf("operator-entry tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  if (state->operator_entry_seen && !state->operator_code_seen &&
      event->address == TRACE_OPERATOR_CODE &&
      event->mode == TRACE_USER_MODE) {
    state->operator_code_seen = 1;
    (void)printf("operator-code tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  /* In this model software interrupt is the only way from user to supervisor
     mode, so gating on operator_code_seen is what makes the entry come from the
     operator's user code. The condition stays SWI-specific: a data abort uses
     vector 0x10 in ABT mode and FIQ uses 0x1c in FIQ mode, and both are
     reported from the explicit exception event instead of a fetch here. */
  if (state->operator_code_seen && !state->swi_vector_seen &&
      event->address == TRACE_SWI_VECTOR &&
      event->mode == TRACE_SUPERVISOR_MODE) {
    state->swi_vector_seen = 1;
    (void)printf("swi-vector tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  if (state->swi_vector_seen && !state->swi_return_seen &&
      event->address == TRACE_SWI_RETURN && event->mode == TRACE_USER_MODE) {
    state->swi_return_seen = 1;
    (void)printf("swi-return tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  /* last_fetch_mode and the last user fetch still hold the previous fetches
     here. The line has four controlled conditions: the fetch is after
     swi-return, in user mode, its previous fetch was in supervisor mode, and
     the previous user-mode fetch was at the word before it. It does not show
     which call that was or that its handler did its work. The address clause
     is what the MSR and other software interrupt guests control. */
  if (swi_return_before && !state->ram_return_seen &&
      event->mode == TRACE_USER_MODE &&
      state->last_fetch_mode == TRACE_SUPERVISOR_MODE &&
      event->address == TRACE_RAM_DEVICE_RETURN &&
      state->last_user_seen &&
      state->last_user_address == TRACE_RAM_DEVICE_RETURN - UINT32_C(4)) {
    state->ram_return_seen = 1;
    (void)printf("ram-device-return tick=%" PRIu64 " address=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->mode);
  }
  /* Where the other returns go, so that a wrong static address shows its
     replacement. The line is private: it describes the image's code. */
  if (swi_return_before && event->mode == TRACE_USER_MODE &&
      state->last_fetch_mode == TRACE_SUPERVISOR_MODE &&
      state->private_returns < TRACE_PRIVATE_RETURN_LIMIT) {
    state->private_returns += 1U;
    (void)printf("private-return tick=%" PRIu64 " address=%08" PRIx32 "\n",
                 event->tick, event->address);
  }
  if (event->address == TRACE_KERNEL_IMAGE) {
    if (!state->kernel_image_seen) {
      state->kernel_image_seen = 1;
      (void)printf("kernel-image tick=%" PRIu64 " address=%08" PRIx32
                   " mode=%02" PRIx32 "\n",
                   event->tick, event->address, event->mode);
    }
    state->kernel_header_next = TRACE_KERNEL_IMAGE + 4U;
  } else if (!state->kernel_header_done && state->kernel_header_next != 0U &&
             event->address == state->kernel_header_next) {
    if (event->address == TRACE_KERNEL_HEADER_EXIT) {
      state->kernel_header_done = 1;
      state->kernel_entry_pending = 1;
    } else {
      state->kernel_header_next += 4U;
    }
  }
  /* Last, so the line follows any checkpoint line of the same fetch. */
  if (c_entry_before) {
    trace_branch(state, event);
  } else if (state->kernel_c_entry_seen) {
    state->previous_fetch = event->address;
  }
}

static void trace_event(void *context, const machine_event *event) {
  trace_state *state = (trace_state *)context;
  if (event->kind == MACHINE_EVENT_FETCH && !state->first_fetch_seen) {
    state->first_fetch_seen = 1;
    (void)printf("first-fetch tick=%" PRIu64 " address=%08" PRIx32
                 " bus=%s\n",
                 event->tick, event->address, bus_name(event->bus_status));
  }
  if (event->kind == MACHINE_EVENT_FETCH &&
      event->bus_status == MACHINE_BUS_OK &&
      event->address >= MACHINE_ROM_BASE &&
      event->address - MACHINE_ROM_BASE < MACHINE_FZ1_ROM_SIZE &&
      !state->permanent_fetch_seen) {
    state->permanent_fetch_seen = 1;
    (void)printf("permanent-rom-fetch tick=%" PRIu64 " address=%08" PRIx32
                 "\n",
                 event->tick, event->address);
  }
  if (event->kind == MACHINE_EVENT_MAPPING &&
      event->mapping_before == MACHINE_MAPPING_LOW_ROM &&
      event->mapping_after == MACHINE_MAPPING_LOW_DRAM && !state->remap_seen) {
    state->remap_seen = 1;
    (void)printf("low-remap tick=%" PRIu64 " instruction=%08" PRIx32
                 " address=%08" PRIx32 "\n",
                 event->tick, event->instruction_address, event->address);
  }
  if (event->kind == MACHINE_EVENT_FETCH && state->remap_seen &&
      !state->post_remap_fetch_seen &&
      event->bus_status == MACHINE_BUS_OK &&
      event->mapping_before == MACHINE_MAPPING_LOW_DRAM &&
      event->mapping_after == MACHINE_MAPPING_LOW_DRAM) {
    state->post_remap_fetch_seen = 1;
    (void)printf("post-remap-fetch tick=%" PRIu64 " address=%08" PRIx32
                 "\n",
                 event->tick, event->address);
  }
  /* A fetch report only: it says nothing about how DRAM got its words. */
  if (event->kind == MACHINE_EVENT_FETCH && !state->dram_entry_seen &&
      event->address == UINT32_C(0) && event->fetch_from_dram) {
    state->dram_entry_seen = 1;
    (void)printf("dram-entry tick=%" PRIu64 " address=%08" PRIx32 "\n",
                 event->tick, event->address);
  }
  trace_kernel(state, event);
  if (event->kind == MACHINE_EVENT_FETCH) {
    state->last_fetch_value = event->value;
    state->last_fetch_mode = event->mode;
    if (event->mode == TRACE_USER_MODE &&
        event->bus_status == MACHINE_BUS_OK) {
      state->last_user_address = event->address;
      state->last_user_seen = 1;
    }
  }
  /* The first read or write in the select, poll or command windows, whatever
     the bus answered. The select and poll answers come from the authored
     sector model, so the line records that a window was touched, not what
     real hardware would have said. The machine reports a width only for a
     refused access. */
  if ((event->kind == MACHINE_EVENT_READ ||
       event->kind == MACHINE_EVENT_WRITE) &&
      !state->expansion_access_seen && event->address >= TRACE_XBUS_SELECT &&
      event->address < TRACE_XBUS_END) {
    const char *window = event->address < TRACE_XBUS_POLL      ? "select"
                         : event->address < TRACE_XBUS_COMMAND ? "poll"
                                                               : "command";
    state->expansion_access_seen = 1;
    (void)printf("expansion-access tick=%" PRIu64 " kind=%s access=%s bus=%s",
                 event->tick, window,
                 event->kind == MACHINE_EVENT_WRITE ? "write" : "read",
                 bus_name(event->bus_status));
    if (event->access != MACHINE_ACCESS_NONE) {
      (void)printf(" width=%s", width_name(event->access));
    }
    (void)putchar('\n');
  }
  /* The select access arms the command line. Any read or write in the select
     window counts, so the line depends on the window rather than one
     instruction. */
  if ((event->kind == MACHINE_EVENT_READ ||
       event->kind == MACHINE_EVENT_WRITE) &&
      event->address >= TRACE_XBUS_SELECT && event->address < TRACE_XBUS_POLL) {
    state->select_access_seen = 1;
  }
  /* The first command-window write after the select access, whatever the bus
     answered. The line records the sequence, not the command: it carries no
     value and no width. The literal sequence condition is the locked decision;
     it is not gated on the control read. */
  if (event->kind == MACHINE_EVENT_WRITE && state->select_access_seen &&
      event->address >= TRACE_XBUS_COMMAND && event->address < TRACE_XBUS_END &&
      !state->command_write_seen) {
    state->command_write_seen = 1;
    (void)printf("expansion-command tick=%" PRIu64 " address=%08" PRIx32
                 " bus=%s\n",
                 event->tick, event->address, bus_name(event->bus_status));
  }
  /* The first poll-window read after the command write, whatever the bus
     answered. The value prints only when the bus answered: a refused read
     carries no value. */
  if (event->kind == MACHINE_EVENT_READ && state->command_write_seen &&
      event->address >= TRACE_XBUS_POLL &&
      event->address < TRACE_XBUS_COMMAND &&
      !state->poll_read_after_command_seen) {
    state->poll_read_after_command_seen = 1;
    (void)printf("expansion-status tick=%" PRIu64 " address=%08" PRIx32
                 " bus=%s",
                 event->tick, event->address, bus_name(event->bus_status));
    if (event->bus_status == MACHINE_BUS_OK) {
      (void)printf(" value=%08" PRIx32, event->value);
    }
    (void)putchar('\n');
  }
  /* The authored identify follows the machine's append rules: only an accepted
     (bus OK) command-window write appends its low byte, and only a write to
     exactly the select register clears the accumulator. A refused write in the
     command window, and a write to a select-window neighbour, change nothing,
     so the identify line never describes a command the machine rejected. A
     seventh byte whose tag is 0x83 prints once. No command byte is printed. */
  if (event->kind == MACHINE_EVENT_WRITE &&
      event->address == TRACE_XBUS_SELECT) {
    state->xbus_command_count = 0U;
  }
  if (event->kind == MACHINE_EVENT_WRITE &&
      event->bus_status == MACHINE_BUS_OK &&
      event->address >= TRACE_XBUS_COMMAND && event->address < TRACE_XBUS_END) {
    if (state->xbus_command_count < 7U) {
      state->xbus_command_bytes[state->xbus_command_count] =
          (uint8_t)(event->value & UINT32_C(0xff));
      state->xbus_command_count += 1U;
    }
    if (state->xbus_command_count == 7U && !state->xbus_identify_seen &&
        state->xbus_command_bytes[0] == UINT8_C(0x83)) {
      state->xbus_identify_seen = 1;
      (void)printf("xbus-identify tick=%" PRIu64 " address=%08" PRIx32
                   " bus=%s\n",
                   event->tick, event->address, bus_name(event->bus_status));
    }
  }
  /* The first poll read whose modeled byte has STAT_VALID set. The value is
     the authored model byte, not a firmware-derived status byte. */
  if (event->kind == MACHINE_EVENT_READ &&
      event->address >= TRACE_XBUS_POLL &&
      event->address < TRACE_XBUS_COMMAND &&
      event->bus_status == MACHINE_BUS_OK &&
      (event->value & UINT32_C(0x10)) != UINT32_C(0) &&
      !state->xbus_status_valid_seen) {
    state->xbus_status_valid_seen = 1;
    (void)printf("xbus-status-valid tick=%" PRIu64 " address=%08" PRIx32
                 " value=%08" PRIx32 "\n",
                 event->tick, event->address, event->value);
  }
  /* The first command-window read after a completed identify. The count is
     the 1-based read index; no byte value is printed. */
  if (event->kind == MACHINE_EVENT_READ && state->xbus_identify_seen &&
      event->address >= TRACE_XBUS_COMMAND && event->address < TRACE_XBUS_END) {
    state->xbus_status_reads += 1U;
    if (!state->xbus_status_read_seen) {
      state->xbus_status_read_seen = 1;
      (void)printf("xbus-status-read tick=%" PRIu64 " address=%08" PRIx32
                   " count=%u\n",
                   event->tick, event->address, state->xbus_status_reads);
    }
  }
  /* The first read of the expansion bus control register, whatever the bus
     answered, so a refused byte read still prints it once. The value prints
     only when the bus answered: a refused read carries no value. */
  if (event->kind == MACHINE_EVENT_READ &&
      event->address == MACHINE_XBUS_CONTROL &&
      !state->expansion_control_read_seen) {
    state->expansion_control_read_seen = 1;
    (void)printf("expansion-control tick=%" PRIu64 " address=%08" PRIx32
                 " bus=%s",
                 event->tick, event->address, bus_name(event->bus_status));
    if (event->bus_status == MACHINE_BUS_OK) {
      (void)printf(" value=%08" PRIx32, event->value);
    }
    (void)putchar('\n');
  }
  /* Exception entry and return are keyed on the explicit event, never on a
     fetch at the vector: an authored jump to 0x10 prints no delivery line.
     Only ticks, the faulting data address, the vector and the modes are
     printed; the saved link is a code address and stays private. */
  if (event->kind == MACHINE_EVENT_EXCEPTION &&
      event->exception == MACHINE_EXCEPTION_DATA_ABORT &&
      !state->data_abort_entry_seen) {
    state->data_abort_entry_seen = 1;
    (void)printf("data-abort-entry tick=%" PRIu64 " address=%08" PRIx32
                 " vector=%08" PRIx32 " mode=%02" PRIx32 "\n",
                 event->tick, event->address, event->vector, event->mode);
  }
  /* ABT mode is 0x17; a return from it is the data-abort handler. */
  if (event->kind == MACHINE_EVENT_EXCEPTION &&
      event->exception == MACHINE_EXCEPTION_RETURN &&
      event->from_mode == UINT32_C(0x17) && !state->data_abort_return_seen) {
    state->data_abort_return_seen = 1;
    (void)printf("data-abort-return tick=%" PRIu64
                 " from_mode=%02" PRIx32 " to_mode=%02" PRIx32 "\n",
                 event->tick, event->from_mode, event->to_mode);
  }
  /* FIQ entry is keyed on the explicit exception event, never on a fetch at
     0x1c: an authored jump to the vector prints no delivery line. Only ticks,
     the vector and the modes are printed; the saved link is a code address and
     stays private. `swi-vector` stays SVC-only, so it does not print for a
     FIQ. */
  if (event->kind == MACHINE_EVENT_EXCEPTION &&
      event->exception == MACHINE_EXCEPTION_FIQ && !state->fiq_entry_seen) {
    state->fiq_entry_seen = 1;
    (void)printf("fiq-entry tick=%" PRIu64 " vector=%08" PRIx32
                 " mode=%02" PRIx32 "\n",
                 event->tick, event->vector, event->mode);
  }
  /* FIQ mode is 0x11; a return from it is the FIQ handler. */
  if (event->kind == MACHINE_EVENT_EXCEPTION &&
      event->exception == MACHINE_EXCEPTION_RETURN &&
      event->from_mode == UINT32_C(0x11) && !state->fiq_return_seen) {
    state->fiq_return_seen = 1;
    (void)printf("fiq-return tick=%" PRIu64
                 " from_mode=%02" PRIx32 " to_mode=%02" PRIx32 "\n",
                 event->tick, event->from_mode, event->to_mode);
  }
  /* A recovered abort is not a terminal data fault: the refused read still
     prints on expansion-access with bus=abort, and the handler continues. */
  if ((event->kind == MACHINE_EVENT_READ ||
       event->kind == MACHINE_EVENT_WRITE) &&
      event->bus_status != MACHINE_BUS_OK &&
      event->bus_status != MACHINE_BUS_ABORT) {
    state->data_fault_seen = 1;
    state->data_fault_address = event->address;
    state->data_fault_value = event->value;
    state->data_fault_kind = event->kind;
    state->data_fault_access = event->access;
  }
}

#ifdef TRACE_AUTHORED_MEDIA
/* The gate is the only user of this block: tools/trace-stock.sh never defines
   TRACE_AUTHORED_MEDIA, and a stock run must not hold a sector provider. It
   answers any sector of three with a fixed authored pattern. */
#define TRACE_MEDIA_EXTENT UINT64_C(6144)
static int trace_provide_sector(void *context, uint32_t lba, uint8_t *scratch,
                                size_t capacity, size_t *out_actual) {
  size_t index;
  (void)context;
  if (scratch == NULL || out_actual == NULL || lba >= UINT32_C(3)) {
    return 0;
  }
  for (index = (size_t)0; index < capacity; index += (size_t)1) {
    scratch[index] =
        (uint8_t)(UINT32_C(0xa5) ^ ((uint32_t)index & UINT32_C(0xff)));
  }
  *out_actual = capacity;
  return 1;
}
#endif

static int read_image(const char *path, uint8_t *bytes, size_t capacity,
                      size_t *out_length) {
  FILE *file;
  size_t length;
  if (path == NULL || bytes == NULL || out_length == NULL) {
    (void)puts("admission absent");
    return 1;
  }
  file = fopen(path, "rb");
  if (file == NULL) {
    (void)puts("host-open-failed");
    return 0;
  }
  length = fread(bytes, 1U, capacity, file);
  {
    int read_failed = ferror(file) != 0;
    int close_failed = fclose(file) != 0;
    if (read_failed || close_failed) {
      (void)puts("host-read-failed");
      return 0;
    }
  }
  *out_length = length;
  return 1;
}

int main(int argc, char **argv) {
  const size_t capacity = (size_t)MACHINE_FZ1_ROM_SIZE + (size_t)1;
  uint8_t *bytes = NULL;
  size_t length = (size_t)0;
  machine *instance = NULL;
  machine_status status;
  machine_stop stop;
  trace_state trace = {0};

  /* Unbuffered output keeps milestones when the host alarm fires; binary mode
     keeps Windows from writing CRLF into them. */
#ifdef _WIN32
  (void)_setmode(_fileno(stdout), _O_BINARY);
#endif
  (void)setvbuf(stdout, NULL, _IONBF, (size_t)0);

  if (argc > 2) {
    (void)puts("usage-error");
    return EXIT_FAILURE;
  }
  status = machine_create(&instance);
  if (status != MACHINE_STATUS_OK) {
    (void)printf("machine-create-failed status=%s\n",
                 machine_status_name(status));
    return EXIT_FAILURE;
  }
#ifdef TRACE_AUTHORED_MEDIA
  status = machine_attach_media(instance, TRACE_MEDIA_EXTENT,
                                trace_provide_sector, NULL);
  if (status != MACHINE_STATUS_OK) {
    (void)printf("media-attach-failed status=%s\n",
                 machine_status_name(status));
    machine_destroy(instance);
    return EXIT_FAILURE;
  }
#endif
  if (argc == 2) {
    bytes = (uint8_t *)malloc(capacity);
    if (bytes == NULL) {
      (void)puts("host-buffer-allocation-failed");
      machine_destroy(instance);
      return EXIT_FAILURE;
    }
    if (!read_image(argv[1], bytes, capacity, &length)) {
      (void)free(bytes);
      machine_destroy(instance);
      return EXIT_FAILURE;
    }
  }
  status = machine_load_firmware(instance, bytes, length);
  (void)free(bytes);
  if (status != MACHINE_STATUS_OK) {
    (void)printf("admission %s\n", machine_status_name(status));
    machine_destroy(instance);
    return status == MACHINE_STATUS_ABSENT ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  (void)puts("admission ok");
  status = machine_advance(instance, TRACE_BUDGET, trace_event, &trace, &stop);
  /* Read after the run: observer callbacks must not re-enter the machine. */
  if (trace.dram_entry_seen) {
    uint32_t msysbits = 0U;
    if (machine_inspect_word(instance, UINT32_C(0x03300004), &msysbits) ==
        MACHINE_STATUS_OK) {
      (void)printf("memory-config msysbits=%08" PRIx32 "\n", msysbits);
    }
  }
  if (trace.data_fault_seen && (stop.stage == MACHINE_STAGE_DATA_READ ||
                                stop.stage == MACHINE_STAGE_DATA_WRITE)) {
    (void)printf("data-fault address=%08" PRIx32 " access=%s width=%s\n",
                 trace.data_fault_address,
                 trace.data_fault_kind == MACHINE_EVENT_WRITE ? "write"
                                                              : "read",
                 width_name(trace.data_fault_access));
    /* A refused write value may come from the image, so it stays private. */
    if (trace.data_fault_kind == MACHINE_EVENT_WRITE) {
      (void)printf("private-value value=%08" PRIx32 "\n",
                   trace.data_fault_value);
    }
  }
  /* The refused word comes from the image, so it stays private. */
  if (stop.stage == MACHINE_STAGE_DECODE &&
      (trace.last_fetch_mode == TRACE_USER_MODE ||
       trace.operator_create_seen)) {
    (void)printf("private-instruction value=%08" PRIx32 "\n",
                 trace.last_fetch_value);
  }
  if (machine_inert_accesses(instance) > UINT64_C(0)) {
    (void)printf("inert-accesses count=%" PRIu64 "\n",
                 machine_inert_accesses(instance));
  }
  /* Raised is not delivered: the line says a pending bit was set, not that the
     guest took an interrupt. */
  if (machine_raised_interrupts(instance) != UINT32_C(0)) {
    (void)printf("interrupt-raised sources=%08" PRIx32 "\n",
                 machine_raised_interrupts(instance));
  }
  (void)printf("first-stop reason=%s stage=%s tick=%" PRIu64
               " address=%08" PRIx32 "\n",
               machine_status_name(status), machine_stage_name(stop.stage),
               stop.tick, stop.cpu_address);
  (void)printf("guest-work attempted=%" PRIu64 "\n",
               machine_ticks(instance));
  machine_destroy(instance);
  return EXIT_SUCCESS;
}
