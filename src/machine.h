#ifndef THREEDUECE_MACHINE_H
#define THREEDUECE_MACHINE_H

#include <stddef.h>
#include <stdint.h>

#define MACHINE_ROM_SIZE ((size_t)524288)
#define MACHINE_DRAM_SIZE ((size_t)2097152)
#define MACHINE_ROM_BASE UINT32_C(0x03000000)

typedef struct machine machine;

typedef enum machine_status {
  MACHINE_STATUS_OK = 0,
  MACHINE_STATUS_ABSENT,
  MACHINE_STATUS_INVALID,
  MACHINE_STATUS_NO_MEMORY,
  MACHINE_STATUS_UNLOADED,
  MACHINE_STATUS_UNSUPPORTED,
  MACHINE_STATUS_FETCH_UNMAPPED,
  MACHINE_STATUS_FETCH_UNALIGNED,
  MACHINE_STATUS_DATA_UNMAPPED,
  MACHINE_STATUS_DATA_UNALIGNED,
  MACHINE_STATUS_READ_ONLY,
  MACHINE_STATUS_BUDGET,
  MACHINE_STATUS_CLOCK_OVERFLOW
} machine_status;

typedef enum machine_stage {
  MACHINE_STAGE_NONE = 0,
  MACHINE_STAGE_FETCH,
  MACHINE_STAGE_DECODE,
  MACHINE_STAGE_DATA_READ,
  MACHINE_STAGE_DATA_WRITE,
  MACHINE_STAGE_BUDGET
} machine_stage;

typedef enum machine_mapping {
  MACHINE_MAPPING_LOW_ROM = 0,
  MACHINE_MAPPING_LOW_DRAM = 1
} machine_mapping;

typedef enum machine_event_kind {
  MACHINE_EVENT_FETCH = 0,
  MACHINE_EVENT_MAPPING,
  MACHINE_EVENT_READ,
  MACHINE_EVENT_WRITE
} machine_event_kind;

typedef enum machine_bus_status {
  MACHINE_BUS_OK = 0,
  MACHINE_BUS_UNMAPPED,
  MACHINE_BUS_UNALIGNED,
  MACHINE_BUS_READ_ONLY
} machine_bus_status;

typedef struct machine_event {
  machine_event_kind kind;
  uint64_t tick;
  uint32_t instruction_address;
  uint32_t address;
  uint32_t value;
  machine_bus_status bus_status;
  machine_mapping mapping_before;
  machine_mapping mapping_after;
} machine_event;

typedef void (*machine_observer_fn)(void *context,
                                    const machine_event *event);

typedef struct machine_stop {
  machine_status reason;
  machine_stage stage;
  uint64_t tick;
  uint32_t cpu_address;
} machine_stop;

machine_status machine_create(machine **out_machine);
void machine_destroy(machine *instance);

/* Admission accepts exactly one backed 512 KiB firmware span. A successful
   load copies it and starts a cold-reset session. Failed loads preserve the
   active session. NULL plus zero length means absent firmware. */
machine_status machine_load_firmware(machine *instance, const uint8_t *bytes,
                                     size_t length);
machine_status machine_reset(machine *instance);

/* One tick is one attempted instruction, including failed fetch/decode/data
   attempts. Observer callbacks are synchronous, bounded by guest work, and
   must not re-enter this instance. Budget exhaustion is resumable; guest
   faults are sticky until reset or a successful firmware load. */
machine_status machine_advance(machine *instance, uint64_t budget,
                               machine_observer_fn observer,
                               void *observer_context,
                               machine_stop *out_stop);

machine_status machine_read_register(const machine *instance,
                                     unsigned register_index,
                                     uint32_t *out_value);
machine_status machine_inspect_word(const machine *instance, uint32_t address,
                                    uint32_t *out_value);
uint64_t machine_ticks(const machine *instance);
machine_mapping machine_current_mapping(const machine *instance);

const char *machine_status_name(machine_status status);
const char *machine_stage_name(machine_stage stage);

#endif
