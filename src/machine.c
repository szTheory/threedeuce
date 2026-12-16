#include "machine.h"

#include <stdlib.h>
#include <string.h>

#define MACHINE_LOW_ROM_SIZE UINT32_C(524288)
#define MACHINE_LOW_ROM_DECODE_SIZE UINT32_C(1048576)
#define MACHINE_LOW_DRAM_SIZE UINT32_C(2097152)
#define MACHINE_PERMANENT_ROM_SIZE UINT32_C(1048576)
#define MACHINE_BACKED_ROM_SIZE UINT32_C(524288)

struct machine {
  uint32_t registers[15];
  uint32_t pc;
  uint64_t ticks;
  uint8_t *firmware;
  uint8_t *dram;
  machine_mapping mapping;
  machine_stop terminal_stop;
  int loaded;
  int terminal;
};

static int aligned_word(uint32_t address) {
  return (address & UINT32_C(3)) == UINT32_C(0);
}

static int contained_word(uint32_t address, uint32_t base,
                          uint32_t extent) {
  uint32_t offset;
  if (address < base) {
    return 0;
  }
  offset = address - base;
  return offset <= extent && UINT32_C(4) <= extent - offset;
}

static uint32_t assemble_be32(const uint8_t *bytes) {
  return ((uint32_t)bytes[0] << 24U) | ((uint32_t)bytes[1] << 16U) |
         ((uint32_t)bytes[2] << 8U) | (uint32_t)bytes[3];
}

static void disassemble_be32(uint8_t *bytes, uint32_t value) {
  bytes[0] = (uint8_t)(value >> 24U);
  bytes[1] = (uint8_t)(value >> 16U);
  bytes[2] = (uint8_t)(value >> 8U);
  bytes[3] = (uint8_t)value;
}

static uint32_t rotate_right(uint32_t value, unsigned amount) {
  if (amount == 0U) {
    return value;
  }
  return (value >> amount) | (value << (32U - amount));
}

static void emit_event(machine_observer_fn observer, void *context,
                       machine_event_kind kind, uint64_t tick,
                       uint32_t instruction_address, uint32_t address,
                       uint32_t value, machine_bus_status bus_status,
                       machine_mapping before, machine_mapping after) {
  machine_event event;
  if (observer == NULL) {
    return;
  }
  event.kind = kind;
  event.tick = tick;
  event.instruction_address = instruction_address;
  event.address = address;
  event.value = value;
  event.bus_status = bus_status;
  event.mapping_before = before;
  event.mapping_after = after;
  observer(context, &event);
}

static machine_status read_word_at(const machine *instance, uint32_t address,
                                   uint32_t *out_value) {
  uint32_t offset;
  if (!aligned_word(address)) {
    return MACHINE_STATUS_DATA_UNALIGNED;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_ROM &&
      contained_word(address, UINT32_C(0), MACHINE_LOW_ROM_SIZE)) {
    offset = address;
    *out_value = assemble_be32(&instance->firmware[(size_t)offset]);
    return MACHINE_STATUS_OK;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_DRAM &&
      contained_word(address, UINT32_C(0), MACHINE_LOW_DRAM_SIZE)) {
    offset = address;
    *out_value = assemble_be32(&instance->dram[(size_t)offset]);
    return MACHINE_STATUS_OK;
  }
  if (contained_word(address, MACHINE_ROM_BASE, MACHINE_BACKED_ROM_SIZE)) {
    offset = address - MACHINE_ROM_BASE;
    *out_value = assemble_be32(&instance->firmware[(size_t)offset]);
    return MACHINE_STATUS_OK;
  }
  /* The decode window is one MiB but the board image backs only its first
     512 KiB. Keep the unbacked half out of the address map. */
  if (contained_word(address, MACHINE_ROM_BASE, MACHINE_PERMANENT_ROM_SIZE)) {
    return MACHINE_STATUS_DATA_UNMAPPED;
  }
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static machine_status write_word_at(machine *instance, uint32_t address,
                                    uint32_t value,
                                    machine_observer_fn observer,
                                    void *observer_context, uint64_t tick,
                                    uint32_t instruction_address) {
  uint32_t offset;
  if (!aligned_word(address)) {
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_UNALIGNED,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_DATA_UNALIGNED;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_ROM &&
      contained_word(address, UINT32_C(0), MACHINE_LOW_ROM_DECODE_SIZE)) {
    machine_mapping previous = instance->mapping;
    instance->mapping = MACHINE_MAPPING_LOW_DRAM;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK, previous,
               previous);
    emit_event(observer, observer_context, MACHINE_EVENT_MAPPING, tick,
               instruction_address, address, value, MACHINE_BUS_OK, previous,
               instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_DRAM &&
      contained_word(address, UINT32_C(0), MACHINE_LOW_DRAM_SIZE)) {
    offset = address;
    disassemble_be32(&instance->dram[(size_t)offset], value);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (contained_word(address, MACHINE_ROM_BASE, MACHINE_BACKED_ROM_SIZE)) {
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_READ_ONLY,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_READ_ONLY;
  }
  if (contained_word(address, MACHINE_ROM_BASE, MACHINE_PERMANENT_ROM_SIZE)) {
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_UNMAPPED,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_DATA_UNMAPPED;
  }
  emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
             instruction_address, address, value, MACHINE_BUS_UNMAPPED,
             instance->mapping, instance->mapping);
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static void set_terminal(machine *instance, machine_status reason,
                         machine_stage stage, uint64_t tick,
                         uint32_t address) {
  instance->terminal = 1;
  instance->terminal_stop.reason = reason;
  instance->terminal_stop.stage = stage;
  instance->terminal_stop.tick = tick;
  instance->terminal_stop.cpu_address = address;
}

static uint32_t register_value(const machine *instance, unsigned index,
                               uint32_t instruction_address) {
  if (index == 15U) {
    return instruction_address + UINT32_C(8);
  }
  return instance->registers[index];
}

static machine_status execute_instruction(machine *instance, uint32_t word,
                                          uint32_t instruction_address,
                                          uint64_t tick,
                                          machine_observer_fn observer,
                                          void *observer_context,
                                          machine_stage *out_stage) {
  uint32_t next_pc = instruction_address + UINT32_C(4);
  uint32_t condition = word >> 28U;
  *out_stage = MACHINE_STAGE_DECODE;
  if (condition != UINT32_C(0xe)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }

  /* Data-processing immediate MOV, S clear. Rn must be zero; writing PC is
     the supported immediate absolute-transfer form used by the witness. */
  if ((word & UINT32_C(0x0fe00000)) == UINT32_C(0x03a00000) &&
      (word & UINT32_C(0x00100000)) == UINT32_C(0) &&
      (word & UINT32_C(0x000f0000)) == UINT32_C(0)) {
    unsigned destination = (unsigned)((word >> 12U) & UINT32_C(15));
    unsigned rotation = (unsigned)((word >> 8U) & UINT32_C(15)) * 2U;
    uint32_t immediate = rotate_right(word & UINT32_C(0xff), rotation);
    if (destination == 15U) {
      next_pc = immediate;
    } else {
      instance->registers[destination] = immediate;
    }
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* Immediate pre-indexed, incrementing, word LDR/STR with no writeback. */
  if ((word & UINT32_C(0x0fe00000)) == UINT32_C(0x05800000)) {
    unsigned load = (unsigned)((word >> 20U) & UINT32_C(1));
    unsigned base_register = (unsigned)((word >> 16U) & UINT32_C(15));
    unsigned data_register = (unsigned)((word >> 12U) & UINT32_C(15));
    uint32_t base;
    uint32_t address;
    uint32_t value;
    machine_status access_status;
    if ((!load && (base_register == 15U || data_register == 15U))) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    base = register_value(instance, base_register, instruction_address);
    address = base + (word & UINT32_C(0xfff));
    *out_stage = load ? MACHINE_STAGE_DATA_READ : MACHINE_STAGE_DATA_WRITE;
    if (load != 0U) {
      access_status = read_word_at(instance, address, &value);
      emit_event(observer, observer_context, MACHINE_EVENT_READ, tick,
                 instruction_address, address,
                 access_status == MACHINE_STATUS_OK ? value : UINT32_C(0),
                 access_status == MACHINE_STATUS_OK
                     ? MACHINE_BUS_OK
                     : (access_status == MACHINE_STATUS_DATA_UNALIGNED
                            ? MACHINE_BUS_UNALIGNED
                            : MACHINE_BUS_UNMAPPED),
                 instance->mapping, instance->mapping);
      if (access_status != MACHINE_STATUS_OK) {
        return access_status;
      }
      if (data_register == 15U) {
        next_pc = value;
      } else {
        instance->registers[data_register] = value;
      }
    } else {
      value = instance->registers[data_register];
      access_status = write_word_at(instance, address, value, observer,
                                    observer_context, tick,
                                    instruction_address);
      if (access_status != MACHINE_STATUS_OK) {
        return access_status;
      }
    }
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* Unconditional B without link. The signed displacement is relative to
     ARM's PC+8 and target arithmetic is explicitly modulo 2^32. */
  if ((word & UINT32_C(0x0f000000)) == UINT32_C(0x0a000000) &&
      (word & UINT32_C(0x01000000)) == UINT32_C(0)) {
    uint32_t immediate = word & UINT32_C(0x00ffffff);
    int64_t signed_immediate = (int64_t)immediate;
    int64_t displacement;
    uint32_t branch_base = instruction_address + UINT32_C(8);
    if ((immediate & UINT32_C(0x00800000)) != UINT32_C(0)) {
      signed_immediate -= INT64_C(0x01000000);
    }
    displacement = signed_immediate * INT64_C(4);
    if (displacement < INT64_C(0)) {
      next_pc = branch_base - (uint32_t)(-displacement);
    } else {
      next_pc = branch_base + (uint32_t)displacement;
    }
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  return MACHINE_STATUS_UNSUPPORTED;
}

machine_status machine_create(machine **out_machine) {
  machine *instance;
  if (out_machine == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  *out_machine = NULL;
  instance = (machine *)calloc((size_t)1, sizeof(*instance));
  if (instance == NULL) {
    return MACHINE_STATUS_NO_MEMORY;
  }
  instance->dram = (uint8_t *)calloc(MACHINE_DRAM_SIZE, (size_t)1);
  if (instance->dram == NULL) {
    (void)free(instance);
    return MACHINE_STATUS_NO_MEMORY;
  }
  instance->mapping = MACHINE_MAPPING_LOW_ROM;
  *out_machine = instance;
  return MACHINE_STATUS_OK;
}

void machine_destroy(machine *instance) {
  if (instance == NULL) {
    return;
  }
  (void)free(instance->firmware);
  (void)free(instance->dram);
  (void)free(instance);
}

machine_status machine_load_firmware(machine *instance, const uint8_t *bytes,
                                     size_t length) {
  uint8_t *copy;
  if (instance == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  if (bytes == NULL && length == (size_t)0) {
    return MACHINE_STATUS_ABSENT;
  }
  if (bytes == NULL || length != MACHINE_ROM_SIZE) {
    return MACHINE_STATUS_INVALID;
  }
  copy = (uint8_t *)malloc(MACHINE_ROM_SIZE);
  if (copy == NULL) {
    return MACHINE_STATUS_NO_MEMORY;
  }
  (void)memcpy(copy, bytes, MACHINE_ROM_SIZE);
  (void)free(instance->firmware);
  instance->firmware = copy;
  instance->loaded = 1;
  return machine_reset(instance);
}

machine_status machine_reset(machine *instance) {
  if (instance == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  (void)memset(instance->registers, 0, sizeof(instance->registers));
  (void)memset(instance->dram, 0, MACHINE_DRAM_SIZE);
  instance->pc = UINT32_C(0);
  instance->ticks = UINT64_C(0);
  instance->mapping = MACHINE_MAPPING_LOW_ROM;
  instance->terminal = 0;
  instance->terminal_stop.reason = MACHINE_STATUS_OK;
  instance->terminal_stop.stage = MACHINE_STAGE_NONE;
  instance->terminal_stop.tick = UINT64_C(0);
  instance->terminal_stop.cpu_address = UINT32_C(0);
  return MACHINE_STATUS_OK;
}

machine_status machine_advance(machine *instance, uint64_t budget,
                               machine_observer_fn observer,
                               void *observer_context,
                               machine_stop *out_stop) {
  uint64_t used = UINT64_C(0);
  if (instance == NULL || out_stop == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  if (!instance->loaded) {
    out_stop->reason = MACHINE_STATUS_UNLOADED;
    out_stop->stage = MACHINE_STAGE_NONE;
    out_stop->tick = instance->ticks;
    out_stop->cpu_address = instance->pc;
    return MACHINE_STATUS_UNLOADED;
  }
  if (instance->terminal) {
    *out_stop = instance->terminal_stop;
    return instance->terminal_stop.reason;
  }
  if (budget > UINT64_MAX - instance->ticks) {
    out_stop->reason = MACHINE_STATUS_CLOCK_OVERFLOW;
    out_stop->stage = MACHINE_STAGE_BUDGET;
    out_stop->tick = instance->ticks;
    out_stop->cpu_address = instance->pc;
    return MACHINE_STATUS_CLOCK_OVERFLOW;
  }

  while (used < budget) {
    uint32_t instruction_address = instance->pc;
    uint32_t instruction = UINT32_C(0);
    uint64_t tick = instance->ticks;
    machine_status status;
    machine_stage stage = MACHINE_STAGE_FETCH;
    if (!aligned_word(instruction_address)) {
      status = MACHINE_STATUS_FETCH_UNALIGNED;
      emit_event(observer, observer_context, MACHINE_EVENT_FETCH, tick,
                 instruction_address, instruction_address, UINT32_C(0),
                 MACHINE_BUS_UNALIGNED, instance->mapping, instance->mapping);
    } else {
      status = read_word_at(instance, instruction_address, &instruction);
      emit_event(observer, observer_context, MACHINE_EVENT_FETCH, tick,
                 instruction_address, instruction_address,
                 status == MACHINE_STATUS_OK ? instruction : UINT32_C(0),
                 status == MACHINE_STATUS_OK
                     ? MACHINE_BUS_OK
                     : MACHINE_BUS_UNMAPPED,
                 instance->mapping, instance->mapping);
      if (status != MACHINE_STATUS_OK) {
        status = MACHINE_STATUS_FETCH_UNMAPPED;
      } else {
        status = execute_instruction(instance, instruction,
                                     instruction_address, tick, observer,
                                     observer_context, &stage);
      }
    }
    instance->ticks += UINT64_C(1);
    used += UINT64_C(1);
    if (status != MACHINE_STATUS_OK) {
      if (stage == MACHINE_STAGE_FETCH &&
          status == MACHINE_STATUS_FETCH_UNMAPPED) {
        set_terminal(instance, status, stage, tick, instruction_address);
      } else {
        set_terminal(instance, status, stage, tick, instruction_address);
      }
      *out_stop = instance->terminal_stop;
      return status;
    }
  }

  out_stop->reason = MACHINE_STATUS_BUDGET;
  out_stop->stage = MACHINE_STAGE_BUDGET;
  out_stop->tick = instance->ticks;
  out_stop->cpu_address = instance->pc;
  return MACHINE_STATUS_BUDGET;
}

machine_status machine_read_register(const machine *instance,
                                     unsigned register_index,
                                     uint32_t *out_value) {
  if (instance == NULL || out_value == NULL || register_index > 15U) {
    return MACHINE_STATUS_INVALID;
  }
  *out_value = register_index == 15U ? instance->pc
                                     : instance->registers[register_index];
  return MACHINE_STATUS_OK;
}

machine_status machine_inspect_word(const machine *instance, uint32_t address,
                                    uint32_t *out_value) {
  if (instance == NULL || out_value == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  if (!instance->loaded) {
    return MACHINE_STATUS_UNLOADED;
  }
  return read_word_at(instance, address, out_value);
}

uint64_t machine_ticks(const machine *instance) {
  return instance == NULL ? UINT64_C(0) : instance->ticks;
}

machine_mapping machine_current_mapping(const machine *instance) {
  return instance == NULL ? MACHINE_MAPPING_LOW_ROM : instance->mapping;
}

const char *machine_status_name(machine_status status) {
  switch (status) {
  case MACHINE_STATUS_OK:
    return "ok";
  case MACHINE_STATUS_ABSENT:
    return "absent";
  case MACHINE_STATUS_INVALID:
    return "invalid";
  case MACHINE_STATUS_NO_MEMORY:
    return "no-memory";
  case MACHINE_STATUS_UNLOADED:
    return "unloaded";
  case MACHINE_STATUS_UNSUPPORTED:
    return "unsupported";
  case MACHINE_STATUS_FETCH_UNMAPPED:
    return "fetch-unmapped";
  case MACHINE_STATUS_FETCH_UNALIGNED:
    return "fetch-unaligned";
  case MACHINE_STATUS_DATA_UNMAPPED:
    return "data-unmapped";
  case MACHINE_STATUS_DATA_UNALIGNED:
    return "data-unaligned";
  case MACHINE_STATUS_READ_ONLY:
    return "read-only";
  case MACHINE_STATUS_BUDGET:
    return "budget";
  case MACHINE_STATUS_CLOCK_OVERFLOW:
    return "clock-overflow";
  default:
    return "unknown";
  }
}

const char *machine_stage_name(machine_stage stage) {
  switch (stage) {
  case MACHINE_STAGE_NONE:
    return "none";
  case MACHINE_STAGE_FETCH:
    return "fetch";
  case MACHINE_STAGE_DECODE:
    return "decode";
  case MACHINE_STAGE_DATA_READ:
    return "data-read";
  case MACHINE_STAGE_DATA_WRITE:
    return "data-write";
  case MACHINE_STAGE_BUDGET:
    return "budget";
  default:
    return "unknown";
  }
}
