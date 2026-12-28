#include "machine.h"

#include <stdlib.h>
#include <string.h>

#define MACHINE_MIB UINT32_C(0x00100000)
/* The CPU window shared by the DRAM sets and VRAM. */
#define MACHINE_RAM_WINDOW UINT32_C(0x01000000)
#define MACHINE_CPSR_FLAGS UINT32_C(0xf0000000)
#define MACHINE_CPSR_RESET_CONTROL UINT32_C(0x000000d3)
#define MACHINE_PSR_DEFINED_BITS UINT32_C(0xf00000df)
#define MACHINE_PSR_CONTROL UINT32_C(0x000000ff)
#define MACHINE_PSR_MODE UINT32_C(0x0000001f)
#define MACHINE_PSR_IRQ_DISABLE UINT32_C(0x00000080)
/* Bit 6 masks FIQ. Phase 27 gates delivery on it; status_source_accepted
   already accepts it because only the reserved bit below is refused. */
#define MACHINE_PSR_FIQ_DISABLE UINT32_C(0x00000040)
/* Bit 5 of the control byte is reserved. */
#define MACHINE_PSR_RESERVED_CONTROL UINT32_C(0x00000020)
#define MACHINE_PSR_MODE_USR UINT32_C(0x10)
#define MACHINE_PSR_MODE_FIQ UINT32_C(0x11)
#define MACHINE_PSR_MODE_IRQ UINT32_C(0x12)
#define MACHINE_PSR_MODE_SVC UINT32_C(0x13)
#define MACHINE_PSR_MODE_ABT UINT32_C(0x17)
#define MACHINE_PSR_MODE_UND UINT32_C(0x1b)
/* MSR field masks, instruction bits 19:16. */
#define MACHINE_PSR_FIELD_CONTROL UINT32_C(0x1)
#define MACHINE_PSR_FIELD_FLAGS UINT32_C(0x8)
#define MACHINE_PSR_FIELD_BOTH UINT32_C(0x9)
/* Register bank slots: usr, fiq, irq, svc, abt, und. */
#define MACHINE_PSR_BANKS 6U
#define MACHINE_PSR_BANK_FIQ 1U
#define MACHINE_MADAM_REVISION UINT32_C(0x03300000)
/* Green MADAM, so configuration lives in MSYSBits rather than MCTL. */
#define MACHINE_MADAM_REVISION_VALUE UINT32_C(0x01020000)
#define MACHINE_MADAM_MSYSBITS UINT32_C(0x03300004)
/* VRAM size in bits 2:0, the two DRAM set sizes in bits 6:5 and 4:3. */
#define MACHINE_MADAM_MSYSBITS_FIELDS UINT32_C(0x0000007f)
/* The fitted FZ-1 map: 1 MiB + 1 MiB DRAM and 1 MiB VRAM. */
#define MACHINE_MADAM_MSYSBITS_RESET UINT32_C(0x00000029)
/* MADAM control. Bits 13 and 14 enable the display and bit 16 the fences.
   Bit 16 is stored only and no fence is enforced. */
#define MACHINE_MADAM_MCTL UINT32_C(0x03300008)
#define MACHINE_MADAM_MCTL_FIELDS UINT32_C(0x00016000)
#define MACHINE_MADAM_SLTIME UINT32_C(0x0330000c)
#define MACHINE_MADAM_SLTIME_FIELDS UINT32_C(0x007fffff)
/* MADAM abort bits. Write-to-clear behaviour is unknown, so only zero is
   accepted. Bit 2 is the CLIO timeout cause this model latches on the
   absent-unit data abort; the bit value is a labelled assumption. */
#define MACHINE_MADAM_ABORT_BITS UINT32_C(0x03300020)
#define MACHINE_MADAM_ABORT_CLIOT UINT32_C(0x00000004)
/* Device words that are stored and read back and do nothing else. Their zero
   reset value, their field widths, the quiet Uncle word and the CLIO revision
   are assumptions. */
#define MACHINE_CLIO_REVISION UINT32_C(0x03400000)
#define MACHINE_CLIO_REVISION_VALUE UINT32_C(0x02020000)
#define MACHINE_CLIO_CSYSBITS UINT32_C(0x03400004)
#define MACHINE_CLIO_CSYSBITS_FIELDS UINT32_C(0x00ffffff)
#define MACHINE_CLIO_VINT1 UINT32_C(0x0340000c)
#define MACHINE_CLIO_VINT1_FIELDS UINT32_C(0x000007ff)
/* Sixteen count and reload pairs. */
#define MACHINE_CLIO_TIMERS UINT32_C(0x03400100)
#define MACHINE_CLIO_TIMER_WORDS 32U
#define MACHINE_CLIO_TIMER_FIELDS UINT32_C(0x0000ffff)
#define MACHINE_CLIO_SLACK UINT32_C(0x03400220)
#define MACHINE_CLIO_SLACK_FIELDS UINT32_C(0x000003ff)
/* The word below the Uncle word, which public sources name as its card ID.
   Zero means no card. This is an assumption: no board was measured. Read
   only. */
#define MACHINE_CLIO_UNCLE_ID UINT32_C(0x0340c000)
/* The FMV card's Uncle word. No card is fitted, so only zero is accepted. */
#define MACHINE_CLIO_UNCLE_BITS UINT32_C(0x0340c004)
/* Stored and read back only: no memory protection is enforced. */
#define MACHINE_MADAM_FENCE_0L UINT32_C(0x03300218)
#define MACHINE_MADAM_FENCE_0R UINT32_C(0x0330021c)
#define MACHINE_MADAM_FENCE_1L UINT32_C(0x03300238)
#define MACHINE_MADAM_FENCE_1R UINT32_C(0x0330023c)
#define MACHINE_STORED_SINGLE_WORDS 8U
#define MACHINE_STORED_WORDS                                                   \
  (MACHINE_STORED_SINGLE_WORDS + MACHINE_CLIO_TIMER_WORDS)
#define MACHINE_MADAM_XBUS_ADDR UINT32_C(0x03300540)
#define MACHINE_MADAM_XBUS_LENGTH UINT32_C(0x03300544)
#define MACHINE_MADAM_PBUS_DEST UINT32_C(0x03300570)
#define MACHINE_MADAM_PBUS_LENGTH UINT32_C(0x03300574)
#define MACHINE_MADAM_VDL_START UINT32_C(0x03300580)
/* The two VRAM refresh addresses that accept a word read. */
#define MACHINE_VRAM_REFRESH_0 UINT32_C(0x03206100)
#define MACHINE_VRAM_REFRESH_1 UINT32_C(0x03206900)
/* SlowBus range 0 is wired to the Brooktree video encoder. */
#define MACHINE_BROOKTREE_BASE UINT32_C(0x03100000)
#define MACHINE_CLIO_AUDOUT UINT32_C(0x03400024)
/* Enable, word-select polarity, bit-clock edge, and three timing fields. */
#define MACHINE_CLIO_AUDOUT_FIELDS UINT32_C(0xe00fffff)
#define MACHINE_CLIO_CSTATBITS UINT32_C(0x03400028)
#define MACHINE_CLIO_POWER_ON UINT32_C(0x00000001)
#define MACHINE_CLIO_VCNT UINT32_C(0x03400034)
#define MACHINE_CLIO_VCNT_FIELD_PARITY UINT32_C(0x00000800)
#define MACHINE_FIELD_LINES UINT64_C(263)
/* Interrupt mask and timer control banks, each with a set and a clear
   address. Nothing is delivered and no timer counts. */
#define MACHINE_CLIO_MASK0_SET UINT32_C(0x03400048)
#define MACHINE_CLIO_MASK0_CLEAR UINT32_C(0x0340004c)
#define MACHINE_CLIO_MASK1_SET UINT32_C(0x03400068)
#define MACHINE_CLIO_MASK1_CLEAR UINT32_C(0x0340006c)
#define MACHINE_CLIO_TIMER_LOW_SET UINT32_C(0x03400200)
#define MACHINE_CLIO_TIMER_LOW_CLEAR UINT32_C(0x03400204)
#define MACHINE_CLIO_TIMER_HIGH_SET UINT32_C(0x03400208)
#define MACHINE_CLIO_TIMER_HIGH_CLEAR UINT32_C(0x0340020c)
#define MACHINE_CLIO_SET_CLEAR_BANKS 4U
#define MACHINE_CLIO_IRQ UINT32_C(0x03400040)
#define MACHINE_CLIO_IRQ_CLEAR UINT32_C(0x03400044)
#define MACHINE_CLIO_ADBIO UINT32_C(0x03400084)
/* Pins 0 and 1. Each direction bit sits four bits above its pin. */
#define MACHINE_CLIO_ADBIO_PINS UINT32_C(0x00000003)
#define MACHINE_CLIO_ADBIO_DIRS UINT32_C(0x00000030)
#define MACHINE_CLIO_ADBCTL UINT32_C(0x03400088)
/* The expansion bus type register (timing fields) of the public CLIO header.
   A word write is accepted and dropped. */
#define MACHINE_CLIO_EXPANSION_TYPE UINT32_C(0x03400408)
#define MACHINE_CLIO_HDELAY UINT32_C(0x03400080)
#define MACHINE_CLIO_HDELAY_FIELDS UINT32_C(0x000000ff)
/* Byte-wide NVRAM: one byte in each word of the window. */
#define MACHINE_NVRAM_BASE UINT32_C(0x03140000)
#define MACHINE_NVRAM_SIZE UINT32_C(32768)
/* SPORT page operations. Each word of a range selects one VRAM page. */
#define MACHINE_SPORT_LATCH UINT32_C(0x03200000)
#define MACHINE_SPORT_COLOR UINT32_C(0x03202000)
#define MACHINE_SPORT_FLASH UINT32_C(0x03204000)
#define MACHINE_SPORT_PAGE_SIZE UINT32_C(2048)
#define MACHINE_SPORT_PAGES UINT32_C(512)
/* Only the whole-word store mask is modeled. */
#define MACHINE_SPORT_MASK UINT32_C(0xffffffff)
/* The expansion bus windows are in machine.h. */
#define MACHINE_DSP_N_BASE UINT32_C(0x03301800)
#define MACHINE_DSP_EI_BASE UINT32_C(0x03301c00)
#define MACHINE_DSP_SAMPLE_COUNT UINT32_C(0x03301c04)
#define MACHINE_CLIO_XBUS_IRQ UINT32_C(0x20000000)
/* Expansion-bus interrupt 2: raised when an identify response is queued. It is
   a FIQ source once its mask bank 0 bit is set and CPSR F is clear. */
#define MACHINE_CLIO_XBUS_BUS_IRQ UINT32_C(0x00000004)
/* Only pending bits 2 (expansion bus) and 29 (expansion DMA) are FIQ sources.
   Exact bit equality: no other pending bit is delivered. */
#define MACHINE_CLIO_FIQ_SOURCES                                               \
  (MACHINE_CLIO_XBUS_BUS_IRQ | MACHINE_CLIO_XBUS_IRQ)
#define MACHINE_WORK_HZ UINT64_C(12500000)
#define MACHINE_FIELD_DENOM UINT64_C(60000)
#define MACHINE_FIELD_NUMERATOR (MACHINE_WORK_HZ * UINT64_C(1001))
#define MACHINE_AUDIO_DENOM UINT64_C(44100)
#define MACHINE_PLAYER_PACKET_SIZE ((size_t)4)
#define MACHINE_PLAY_PACKET_ADDR UINT32_C(0x00001000)
#define MACHINE_VDL_ADDR UINT32_C(0x00200000)
#define MACHINE_PIXEL_COUNT ((size_t)76800)
#define MACHINE_SECTOR_COMMAND_SIZE ((size_t)7)
#define MACHINE_SECTOR_DEST_LIMIT UINT32_C(0x001fffff)

typedef struct device_deadline {
  uint64_t next;
  uint64_t remainder;
} device_deadline;

struct machine {
  uint32_t registers[15];
  uint32_t pc;
  uint64_t ticks;
  uint8_t *firmware;
  uint32_t firmware_extent;
  uint8_t *dram;
  uint8_t *vram;
  uint32_t *frame;
  machine_mapping mapping;
  machine_stop terminal_stop;
  uint32_t cpsr_flags;
  /* CPSR bits 7:0. registers[] is always the current mode's view; the banks
     hold what the other modes see. r8 to r12 index 1 is the FIQ set. */
  uint32_t cpsr_control;
  uint32_t bank_sp_lr[MACHINE_PSR_BANKS][2];
  uint32_t bank_r8_r12[2][5];
  /* One saved status per exception mode, by bank slot. User mode has none,
     so slot 0 stays unused. ARM60 leaves them undefined at reset. */
  uint32_t spsr[MACHINE_PSR_BANKS];
  int spsr_written[MACHINE_PSR_BANKS];
  uint32_t pbus_destination;
  int pbus_destination_written;
  uint32_t pbus_length;
  int pbus_armed;
  int pending_a;
  int latched_a;
  uint32_t vdl_start;
  int vdl_start_written;
  machine_video_result video_status;
  /* MSYSBits selects the DRAM and VRAM map. MCTL and SLTime are stored for
     readback only and change no DMA, scanout or timing. */
  uint32_t madam_msysbits;
  uint32_t madam_sltime;
  uint32_t madam_mctl;
  /* The latched expansion-abort cause (bit 2 is the CLIO timeout). A zero
     write clears it; a nonzero write keeps its refusal. */
  uint32_t madam_abort_bits;
  uint32_t stored_words[MACHINE_STORED_WORDS];
  uint32_t clio_set_clear[MACHINE_CLIO_SET_CLEAR_BANKS];
  /* Volatile. There is no persistence or save-memory export. */
  uint8_t nvram[MACHINE_NVRAM_SIZE];
  /* A copy of one VRAM page, taken when it was latched. */
  uint8_t sport_latch[MACHINE_SPORT_PAGE_SIZE];
  int sport_latched;
  uint32_t sport_color;
  int sport_color_written;
  uint16_t dsp_nmem[512];
  uint16_t dsp_ei[128];
  uint64_t dsp_samples;
  machine_dsp_result dsp_result;
  uint32_t clio_audout;
  uint32_t clio_cstatbits;
  uint32_t clio_irq_pending;
  /* Every pending bit raised since reset. Raised is not delivered. */
  uint32_t clio_irq_raised;
  /* Word writes accepted and dropped since reset. */
  uint64_t inert_accesses;
  uint32_t clio_adbio;
  uint32_t clio_adbctl;
  uint32_t xbus_dma_address;
  uint32_t xbus_dma_length;
  int xbus_dma_address_written;
  int xbus_dma_programmed;
  uint8_t xbus_selected;
  /* Per-unit presence override. 0xFF means no override, so the fitted map
     below decides; a stored 0 or 1 overrides it. */
  int8_t xbus_presence[256];
  uint8_t xbus_command[7];
  size_t xbus_command_length;
  /* Authored poll/status model: the low nibble of the poll byte is the stored
     enables, and a queued identify response drains one byte per read. */
  uint8_t xbus_poll_enables;
  uint8_t xbus_status[12];
  size_t xbus_status_length;
  size_t xbus_status_cursor;
  uint32_t sector_lba;
  uint32_t sector_destination;
  uint32_t sector_length;
  uint64_t sector_deadline;
  machine_sector_result sector_result;
  uint8_t sector_scratch[MACHINE_SECTOR_SIZE];
  uint64_t media_extent;
  machine_sector_provider_fn sector_provider;
  void *sector_context;
  device_deadline next_field;
  device_deadline next_audio;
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

typedef enum ram_region {
  RAM_NONE = 0,
  RAM_DRAM,
  RAM_VRAM,
  RAM_VRAM_UNFITTED
} ram_region;

typedef struct ram_location {
  ram_region region;
  uint32_t offset;
} ram_location;

/* The one MSYSBits decode. DRAM sets come first and VRAM follows, all within
   16 MiB. Each fitted DRAM set repeats every MiB of its window, and only the
   first VRAM MiB is fitted. Offsets are bounded by the two host buffers. */
static ram_location translate_ram(uint32_t msysbits, uint32_t address) {
  static const uint32_t first_mib[4] = {0U, 1U, 4U, 0U};
  static const uint32_t second_mib[4] = {0U, 1U, 4U, 16U};
  uint32_t first = first_mib[(msysbits >> 5U) & UINT32_C(3)] * MACHINE_MIB;
  uint32_t second = second_mib[(msysbits >> 3U) & UINT32_C(3)] * MACHINE_MIB;
  uint32_t vram = (msysbits & UINT32_C(7)) * MACHINE_MIB;
  uint32_t window = first + second;
  ram_location location = {RAM_NONE, UINT32_C(0)};
  if (window > MACHINE_RAM_WINDOW - vram) {
    window = MACHINE_RAM_WINDOW - vram;
  }
  if (address < window) {
    location.region = RAM_DRAM;
    location.offset =
        address < first
            ? address & (MACHINE_MIB - UINT32_C(1))
            : MACHINE_MIB + ((address - first) & (MACHINE_MIB - UINT32_C(1)));
  } else if (address - window < vram) {
    if (address - window < MACHINE_MIB) {
      location.region = RAM_VRAM;
      location.offset = address - window;
    } else {
      location.region = RAM_VRAM_UNFITTED;
    }
  }
  return location;
}

/* A multi-byte range is usable only when its first and last bytes are backed
   by the same region at contiguous offsets. Every caller's length is below
   one MiB, so no alias can hide inside the range. */
static int ram_span(uint32_t msysbits, uint32_t address, size_t length,
                    ram_region region, uint32_t *out_offset) {
  ram_location first;
  ram_location last;
  uint32_t extra;
  if (length == (size_t)0 || length > (size_t)MACHINE_MIB) {
    return 0;
  }
  extra = (uint32_t)(length - (size_t)1);
  if (address > UINT32_MAX - extra) {
    return 0;
  }
  first = translate_ram(msysbits, address);
  last = translate_ram(msysbits, address + extra);
  if (first.region != region || last.region != region ||
      last.offset < first.offset || last.offset - first.offset != extra) {
    return 0;
  }
  *out_offset = first.offset;
  return 1;
}

static void init_deadline(device_deadline *deadline, uint64_t numerator,
                          uint64_t denominator) {
  uint64_t quotient = numerator / denominator;
  uint64_t remainder = numerator % denominator;
  deadline->next = quotient + (remainder != UINT64_C(0) ? UINT64_C(1)
                                                         : UINT64_C(0));
  deadline->remainder = remainder;
}

static void step_deadline(device_deadline *deadline, uint64_t numerator,
                          uint64_t denominator) {
  uint64_t quotient = numerator / denominator;
  uint64_t fractional_step = numerator % denominator;
  uint64_t accumulated = deadline->remainder + fractional_step;
  deadline->next += quotient;
  if ((deadline->remainder == UINT64_C(0) &&
       fractional_step != UINT64_C(0)) || accumulated > denominator) {
    deadline->remainder = accumulated >= denominator
                              ? accumulated - denominator
                              : accumulated;
    deadline->next += UINT64_C(1);
  } else {
    deadline->remainder = accumulated;
  }
}

static void reset_device_state(machine *instance) {
  instance->cpsr_flags = UINT32_C(0);
  instance->cpsr_control = MACHINE_CPSR_RESET_CONTROL;
  (void)memset(instance->bank_sp_lr, 0, sizeof(instance->bank_sp_lr));
  (void)memset(instance->bank_r8_r12, 0, sizeof(instance->bank_r8_r12));
  (void)memset(instance->spsr, 0, sizeof(instance->spsr));
  (void)memset(instance->spsr_written, 0, sizeof(instance->spsr_written));
  instance->pbus_destination = UINT32_C(0);
  instance->pbus_destination_written = 0;
  instance->pbus_length = UINT32_C(0);
  instance->pbus_armed = 0;
  instance->pending_a = 0;
  instance->latched_a = 0;
  instance->vdl_start = UINT32_C(0);
  instance->vdl_start_written = 0;
  instance->video_status = MACHINE_VIDEO_NONE;
  instance->madam_msysbits = MACHINE_MADAM_MSYSBITS_RESET;
  instance->madam_sltime = MACHINE_MADAM_SLTIME_FIELDS;
  instance->madam_mctl = UINT32_C(0);
  instance->madam_abort_bits = UINT32_C(0);
  (void)memset(instance->stored_words, 0, sizeof(instance->stored_words));
  (void)memset(instance->clio_set_clear, 0, sizeof(instance->clio_set_clear));
  (void)memset(instance->nvram, 0, sizeof(instance->nvram));
  (void)memset(instance->sport_latch, 0, sizeof(instance->sport_latch));
  instance->sport_latched = 0;
  instance->sport_color = UINT32_C(0);
  instance->sport_color_written = 0;
  (void)memset(instance->dsp_nmem, 0, sizeof(instance->dsp_nmem));
  (void)memset(instance->dsp_ei, 0, sizeof(instance->dsp_ei));
  instance->dsp_samples = UINT64_C(0);
  instance->dsp_result = MACHINE_DSP_UNARMED;
  instance->clio_audout = UINT32_C(0);
  instance->clio_cstatbits = MACHINE_CLIO_POWER_ON;
  instance->clio_irq_pending = UINT32_C(0);
  instance->clio_irq_raised = UINT32_C(0);
  instance->inert_accesses = UINT64_C(0);
  instance->clio_adbio = UINT32_C(0);
  instance->clio_adbctl = UINT32_C(0);
  instance->xbus_dma_address = UINT32_C(0);
  instance->xbus_dma_length = UINT32_C(0);
  instance->xbus_dma_address_written = 0;
  instance->xbus_dma_programmed = 0;
  instance->xbus_selected = UINT8_C(0xff);
  (void)memset(instance->xbus_presence, 0xff, sizeof(instance->xbus_presence));
  (void)memset(instance->xbus_command, 0, sizeof(instance->xbus_command));
  instance->xbus_command_length = (size_t)0;
  instance->xbus_poll_enables = UINT8_C(0);
  (void)memset(instance->xbus_status, 0, sizeof(instance->xbus_status));
  instance->xbus_status_length = (size_t)0;
  instance->xbus_status_cursor = (size_t)0;
  instance->sector_lba = UINT32_C(0);
  instance->sector_destination = UINT32_C(0);
  instance->sector_length = UINT32_C(0);
  instance->sector_deadline = UINT64_C(0);
  instance->sector_result = MACHINE_SECTOR_IDLE;
  (void)memset(instance->sector_scratch, 0, sizeof(instance->sector_scratch));
  init_deadline(&instance->next_field, MACHINE_FIELD_NUMERATOR,
                MACHINE_FIELD_DENOM);
  init_deadline(&instance->next_audio, MACHINE_WORK_HZ,
                MACHINE_AUDIO_DENOM);
}

/* RAM as the CPU sees it. Before the remap the low MiB belongs to the ROM
   overlay and DRAM is hidden everywhere; VRAM above that MiB stays visible. */
static ram_location cpu_ram(const machine *instance, machine_mapping mapping,
                            uint32_t address) {
  ram_location location = translate_ram(instance->madam_msysbits, address);
  if (mapping == MACHINE_MAPPING_LOW_ROM &&
      (address < MACHINE_FZ1_ROM_SIZE || location.region == RAM_DRAM)) {
    location.region = RAM_NONE;
  }
  return location;
}

static void process_deadlines(machine *instance, uint64_t tick,
                              const machine_sinks *sinks);
static machine_status read_byte_at(const machine *instance, uint32_t address,
                                   uint8_t *out_value);
static machine_status write_byte_at(machine *instance, uint32_t address,
                                    uint8_t value);
static void try_start_sector(machine *instance);
static void parse_sector_command(machine *instance);
static void switch_mode(machine *instance, uint32_t control);
static int saved_status_slot(const machine *instance, unsigned *out_index);
static machine_bus_status failed_bus_status(machine_status status);
static void enter_exception(machine *instance, uint32_t mode, uint32_t vector,
                            uint32_t link, uint32_t extra_mask,
                            machine_exception_kind kind, uint32_t address,
                            uint64_t tick, uint32_t instruction_address,
                            machine_observer_fn observer,
                            void *observer_context);

/* A data access of the given width, which the event keeps only when it was
   refused. */
static void emit_access(machine_observer_fn observer, void *context,
                        machine_event_kind kind, uint64_t tick,
                        uint32_t instruction_address, uint32_t address,
                        uint32_t value, machine_bus_status bus_status,
                        machine_mapping before, machine_mapping after,
                        machine_access width) {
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
  event.fetch_from_dram = 0;
  event.access = bus_status == MACHINE_BUS_OK ? MACHINE_ACCESS_NONE : width;
  event.mode = UINT32_C(0); /* Set by tag_mode. */
  event.exception = MACHINE_EXCEPTION_NONE;
  event.from_mode = UINT32_C(0);
  event.to_mode = UINT32_C(0);
  event.vector = UINT32_C(0);
  event.saved_address = UINT32_C(0);
  observer(context, &event);
}

/* Events that are never refused. */
static void emit_event(machine_observer_fn observer, void *context,
                       machine_event_kind kind, uint64_t tick,
                       uint32_t instruction_address, uint32_t address,
                       uint32_t value, machine_bus_status bus_status,
                       machine_mapping before, machine_mapping after) {
  emit_access(observer, context, kind, tick, instruction_address, address,
              value, bus_status, before, after, MACHINE_ACCESS_NONE);
}

/* A fetch leaves the mapping alone. Its backing region uses the same decode
   as the read that supplied the word. */
static void emit_fetch(const machine *instance, machine_observer_fn observer,
                       void *context, uint64_t tick, uint32_t address,
                       uint32_t value, machine_bus_status bus_status) {
  machine_event event;
  if (observer == NULL) {
    return;
  }
  event.kind = MACHINE_EVENT_FETCH;
  event.tick = tick;
  event.instruction_address = address;
  event.address = address;
  event.value = value;
  event.bus_status = bus_status;
  event.mapping_before = instance->mapping;
  event.mapping_after = instance->mapping;
  event.fetch_from_dram =
      bus_status == MACHINE_BUS_OK &&
      cpu_ram(instance, instance->mapping, address).region == RAM_DRAM;
  event.access = MACHINE_ACCESS_NONE;
  event.mode = UINT32_C(0); /* Set by tag_mode. */
  event.exception = MACHINE_EXCEPTION_NONE;
  event.from_mode = UINT32_C(0);
  event.to_mode = UINT32_C(0);
  event.vector = UINT32_C(0);
  event.saved_address = UINT32_C(0);
  observer(context, &event);
}

/* An exception entry or return. The mode is tagged by tag_mode after the
   switch, so `mode` is the target (entry) or restored (return) mode and
   from_mode/to_mode are authoritative. */
static void emit_exception(const machine *instance, machine_observer_fn observer,
                           void *context, machine_exception_kind kind,
                           uint64_t tick, uint32_t instruction_address,
                           uint32_t address, uint32_t from_mode,
                           uint32_t to_mode, uint32_t vector,
                           uint32_t saved_address) {
  machine_event event;
  if (observer == NULL) {
    return;
  }
  event.kind = MACHINE_EVENT_EXCEPTION;
  event.tick = tick;
  event.instruction_address = instruction_address;
  event.address = address;
  event.value = UINT32_C(0);
  event.bus_status = MACHINE_BUS_OK;
  event.mapping_before = instance->mapping;
  event.mapping_after = instance->mapping;
  event.fetch_from_dram = 0;
  event.access = MACHINE_ACCESS_NONE;
  event.mode = UINT32_C(0); /* Set by tag_mode. */
  event.exception = kind;
  event.from_mode = from_mode;
  event.to_mode = to_mode;
  event.vector = vector;
  event.saved_address = saved_address;
  observer(context, &event);
}

/* The video line in bits 10:0 and the field parity in bit 11. It counts
   attempted guest work only and is not hardware timing. Line 0 of field 0 at
   reset is an assumption. Reducing by the numerator first cannot overflow,
   and keeps the parity because the denominator is even. */
static uint32_t video_line(uint64_t ticks) {
  uint64_t phase = (ticks % MACHINE_FIELD_NUMERATOR) * MACHINE_FIELD_DENOM;
  uint64_t field = phase / MACHINE_FIELD_NUMERATOR;
  uint64_t line = (phase % MACHINE_FIELD_NUMERATOR) * MACHINE_FIELD_LINES /
                  MACHINE_FIELD_NUMERATOR;
  return (uint32_t)line |
         ((field & UINT64_C(1)) != UINT64_C(0)
              ? MACHINE_CLIO_VCNT_FIELD_PARITY
              : UINT32_C(0));
}

/* One NVRAM byte per word. The range is checked before the subtraction is
   used as an index. */
static int nvram_index(uint32_t address, uint32_t *out_index) {
  if (!contained_word(address, MACHINE_NVRAM_BASE,
                      MACHINE_NVRAM_SIZE * UINT32_C(4))) {
    return 0;
  }
  *out_index = (address - MACHINE_NVRAM_BASE) >> 2U;
  return 1;
}

/* The VRAM offset of the page that an aligned address selects in one SPORT
   range. The pages cover the fitted VRAM whatever MSYSBits says. */
static int sport_page(uint32_t address, uint32_t base, uint32_t *out_offset) {
  if (!contained_word(address, base, MACHINE_SPORT_PAGES * UINT32_C(4))) {
    return 0;
  }
  *out_offset = ((address - base) >> 2U) * MACHINE_SPORT_PAGE_SIZE;
  return 1;
}

/* Returns 1 for an added device word, with its storage slot and the bits a
   write may set. */
static int stored_word(uint32_t address, size_t *out_slot,
                       uint32_t *out_writable) {
  static const struct {
    uint32_t address;
    uint32_t writable;
  } singles[MACHINE_STORED_SINGLE_WORDS] = {
      {MACHINE_CLIO_CSYSBITS, MACHINE_CLIO_CSYSBITS_FIELDS},
      {MACHINE_CLIO_VINT1, MACHINE_CLIO_VINT1_FIELDS},
      {MACHINE_CLIO_SLACK, MACHINE_CLIO_SLACK_FIELDS},
      {MACHINE_CLIO_UNCLE_BITS, UINT32_C(0)},
      {MACHINE_MADAM_FENCE_0L, UINT32_C(0xffffffff)},
      {MACHINE_MADAM_FENCE_0R, UINT32_C(0xffffffff)},
      {MACHINE_MADAM_FENCE_1L, UINT32_C(0xffffffff)},
      {MACHINE_MADAM_FENCE_1R, UINT32_C(0xffffffff)},
  };
  size_t index;
  for (index = 0U; index < MACHINE_STORED_SINGLE_WORDS; index += 1U) {
    if (address == singles[index].address) {
      *out_slot = index;
      *out_writable = singles[index].writable;
      return 1;
    }
  }
  if (contained_word(address, MACHINE_CLIO_TIMERS,
                     MACHINE_CLIO_TIMER_WORDS * UINT32_C(4))) {
    *out_slot = (size_t)MACHINE_STORED_SINGLE_WORDS +
                (size_t)((address - MACHINE_CLIO_TIMERS) / UINT32_C(4));
    *out_writable = MACHINE_CLIO_TIMER_FIELDS;
    return 1;
  }
  return 0;
}

/* Returns 1 for a set or clear address, with its bank and which of the two
   it is. */
static int set_clear_word(uint32_t address, size_t *out_slot, int *out_clear) {
  static const uint32_t banks[MACHINE_CLIO_SET_CLEAR_BANKS][2] = {
      {MACHINE_CLIO_MASK0_SET, MACHINE_CLIO_MASK0_CLEAR},
      {MACHINE_CLIO_MASK1_SET, MACHINE_CLIO_MASK1_CLEAR},
      {MACHINE_CLIO_TIMER_LOW_SET, MACHINE_CLIO_TIMER_LOW_CLEAR},
      {MACHINE_CLIO_TIMER_HIGH_SET, MACHINE_CLIO_TIMER_HIGH_CLEAR},
  };
  size_t index;
  for (index = 0U; index < MACHINE_CLIO_SET_CLEAR_BANKS; index += 1U) {
    if (address == banks[index][0] || address == banks[index][1]) {
      *out_slot = index;
      *out_clear = address == banks[index][1];
      return 1;
    }
  }
  return 0;
}

/* Authored model (public 1994 Portfolio OS header, 2026-12-18): the low nibble
   of the poll byte carries the stored enables and the high nibble the status.
   STAT_VALID is set while the queued identify response has bytes left;
   READ_VALID, WRIT_VALID and MEDIA_ACCESS stay clear because there is no data
   FIFO and no disc. The bit positions are facts from that header; the exact
   composer value is a labelled assumption. */
static uint8_t xbus_poll_byte(const machine *instance) {
  uint8_t value = instance->xbus_poll_enables & UINT8_C(0x0f);
  if (instance->xbus_status_cursor < instance->xbus_status_length) {
    value |= UINT8_C(0x10); /* STAT_VALID: response bytes remain. */
  }
  return value;
}

/* Side-effect-free: the bus read, the execution-layer commit and inspection
   all peek here; only the execution layer moves the cursor. */
static uint8_t xbus_status_peek(const machine *instance) {
  return instance->xbus_status_cursor < instance->xbus_status_length
             ? instance->xbus_status[instance->xbus_status_cursor]
             : UINT8_C(0);
}

/* Any address in the command window reads the queued status byte. */
static int in_xbus_command_window(uint32_t address) {
  return address >= MACHINE_XBUS_COMMAND && address < MACHINE_XBUS_END;
}

/* The fitted-unit map is a labelled assumption: unit 0, 0x0F and 0x8F are
   present and every other unit is absent. 0xFF means no selection, so the bus
   is idle and reads normally. A stored override wins. */
static int xbus_unit_present(const machine *instance, uint8_t unit) {
  int override;
  if (unit == UINT8_C(0xff)) {
    return 1;
  }
  override = (int)instance->xbus_presence[unit];
  if (override >= 0) {
    return override;
  }
  return unit == UINT8_C(0) || unit == UINT8_C(0x0f) || unit == UINT8_C(0x8f);
}

static machine_status read_word_at(const machine *instance, uint32_t address,
                                   uint32_t *out_value) {
  uint32_t offset;
  int clear = 0;
  size_t slot = (size_t)0;
  uint32_t writable = UINT32_C(0);
  if (!aligned_word(address)) {
    return MACHINE_STATUS_DATA_UNALIGNED;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_ROM &&
      contained_word(address, UINT32_C(0), instance->firmware_extent)) {
    offset = address;
    *out_value = assemble_be32(&instance->firmware[(size_t)offset]);
    return MACHINE_STATUS_OK;
  }
  {
    ram_location ram = cpu_ram(instance, instance->mapping, address);
    if (ram.region == RAM_DRAM) {
      *out_value = assemble_be32(&instance->dram[(size_t)ram.offset]);
      return MACHINE_STATUS_OK;
    }
    if (ram.region != RAM_NONE) {
      *out_value = ram.region == RAM_VRAM
                       ? assemble_be32(&instance->vram[(size_t)ram.offset])
                       : UINT32_C(0);
      return MACHINE_STATUS_OK;
    }
  }
  if (contained_word(address, MACHINE_ROM_BASE, instance->firmware_extent)) {
    offset = address - MACHINE_ROM_BASE;
    *out_value = assemble_be32(&instance->firmware[(size_t)offset]);
    return MACHINE_STATUS_OK;
  }
  if (nvram_index(address, &offset)) {
    *out_value = (uint32_t)instance->nvram[(size_t)offset];
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_DSP_N_BASE &&
      address - MACHINE_DSP_N_BASE < UINT32_C(1024)) {
    size_t word_index = (size_t)((address - MACHINE_DSP_N_BASE) / UINT32_C(2));
    *out_value = ((uint32_t)instance->dsp_nmem[word_index] << 16U) |
                 (uint32_t)instance->dsp_nmem[word_index + (size_t)1];
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_DSP_SAMPLE_COUNT) {
    *out_value = (uint32_t)instance->dsp_samples;
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_DSP_EI_BASE &&
      address - MACHINE_DSP_EI_BASE < UINT32_C(512)) {
    size_t index = (size_t)((address - MACHINE_DSP_EI_BASE) / UINT32_C(4));
    *out_value = (uint32_t)instance->dsp_ei[index];
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_VRAM_REFRESH_0 ||
      address == MACHINE_VRAM_REFRESH_1) {
    *out_value = UINT32_C(0);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_REVISION) {
    *out_value = MACHINE_MADAM_REVISION_VALUE;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_MSYSBITS) {
    *out_value = instance->madam_msysbits;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_MCTL) {
    *out_value = instance->madam_mctl;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_SLTIME) {
    *out_value = instance->madam_sltime;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_REVISION) {
    *out_value = MACHINE_CLIO_REVISION_VALUE;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_UNCLE_ID) {
    *out_value = UINT32_C(0);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_AUDOUT) {
    *out_value = instance->clio_audout;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_CSTATBITS) {
    *out_value = instance->clio_cstatbits;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_VCNT) {
    *out_value = video_line(instance->ticks);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_IRQ) {
    *out_value = instance->clio_irq_pending;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_ADBIO) {
    /* Unconnected inputs are pulled low: a pin reads its level only when
       it is an output. The direction bits read back. */
    uint32_t latch = instance->clio_adbio;
    *out_value = (latch & MACHINE_CLIO_ADBIO_DIRS) |
                 (latch & (latch >> 4U) & MACHINE_CLIO_ADBIO_PINS);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_ADBCTL) {
    *out_value = instance->clio_adbctl;
    return MACHINE_STATUS_OK;
  }
  /* Assumption (from the public 1994 Portfolio OS header, 2026-12-18): a word
     read of the expansion bus control register answers the CPU-has-XBus bit.
     The value is from that public header, not measured hardware. Byte reads,
     writes of any width and the neighbouring words stay refused. */
  if (address == MACHINE_XBUS_CONTROL) {
    *out_value = MACHINE_XBUS_CPUHASXBUS;
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_XBUS_POLL) {
    if (!xbus_unit_present(instance, instance->xbus_selected)) {
      return MACHINE_STATUS_DATA_ABORT;
    }
    *out_value = (uint32_t)xbus_poll_byte(instance);
    return MACHINE_STATUS_OK;
  }
  /* The command aperture is dual-ported: a read peeks the queued status byte.
     The execution layer commits the cursor, so a word read and a byte read
     both consume one byte and inspection consumes none. */
  if (in_xbus_command_window(address)) {
    *out_value = (uint32_t)xbus_status_peek(instance);
    return MACHINE_STATUS_OK;
  }
  /* The abort cause is a plain field: only the execution layer latches it. */
  if (address == MACHINE_MADAM_ABORT_BITS) {
    *out_value = instance->madam_abort_bits;
    return MACHINE_STATUS_OK;
  }
  if (set_clear_word(address, &slot, &clear)) {
    *out_value = instance->clio_set_clear[slot];
    return MACHINE_STATUS_OK;
  }
  if (stored_word(address, &slot, &writable)) {
    *out_value = instance->stored_words[slot];
    return MACHINE_STATUS_OK;
  }
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static int valid_msysbits(uint32_t value) {
  uint32_t vram = value & UINT32_C(7);
  return (value & ~MACHINE_MADAM_MSYSBITS_FIELDS) == UINT32_C(0) &&
         (vram == UINT32_C(1) || vram == UINT32_C(2)) &&
         ((value >> 5U) & UINT32_C(3)) != UINT32_C(3);
}

static void raise_interrupt(machine *instance, uint32_t bits) {
  instance->clio_irq_pending |= bits;
  instance->clio_irq_raised |= bits;
}

/* Unguarded: the 10,000,000-instruction guest cap bounds the count far below
   UINT64_MAX, so it cannot wrap. */
static void count_inert(machine *instance) {
  instance->inert_accesses += UINT64_C(1);
}

static machine_status write_word_at(machine *instance, uint32_t address,
                                    uint32_t value,
                                    machine_observer_fn observer,
                                    void *observer_context, uint64_t tick,
                                    uint32_t instruction_address) {
  ram_location ram;
  uint32_t offset = UINT32_C(0);
  size_t slot = (size_t)0;
  uint32_t writable = UINT32_C(0);
  int clear = 0;
  if (!aligned_word(address)) {
    emit_access(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_UNALIGNED,
               instance->mapping, instance->mapping, MACHINE_ACCESS_WORD);
    return MACHINE_STATUS_DATA_UNALIGNED;
  }
  ram = cpu_ram(instance, instance->mapping, address);
  if (ram.region != RAM_NONE) {
    if (ram.region == RAM_DRAM) {
      disassemble_be32(&instance->dram[(size_t)ram.offset], value);
    } else if (ram.region == RAM_VRAM) {
      disassemble_be32(&instance->vram[(size_t)ram.offset], value);
    }
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (nvram_index(address, &offset)) {
    instance->nvram[(size_t)offset] = (uint8_t)value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* The horizontal delay has no modeled effect. */
  if (address == MACHINE_CLIO_HDELAY &&
      (value & ~MACHINE_CLIO_HDELAY_FIELDS) == 0U) {
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (value == MACHINE_SPORT_MASK && instance->sport_latched &&
      sport_page(address, MACHINE_SPORT_LATCH, &offset)) {
    (void)memcpy(&instance->vram[(size_t)offset], instance->sport_latch,
                 sizeof(instance->sport_latch));
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_SPORT_COLOR) {
    instance->sport_color = value;
    instance->sport_color_written = 1;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (value == MACHINE_SPORT_MASK && instance->sport_color_written &&
      sport_page(address, MACHINE_SPORT_FLASH, &offset)) {
    uint32_t word;
    for (word = UINT32_C(0); word < MACHINE_SPORT_PAGE_SIZE;
         word += UINT32_C(4)) {
      disassemble_be32(&instance->vram[(size_t)(offset + word)],
                       instance->sport_color);
    }
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_DSP_N_BASE &&
      address - MACHINE_DSP_N_BASE < UINT32_C(1024)) {
    size_t word_index = (size_t)((address - MACHINE_DSP_N_BASE) / UINT32_C(2));
    instance->dsp_nmem[word_index] = (uint16_t)(value >> 16U);
    instance->dsp_nmem[word_index + (size_t)1] = (uint16_t)value;
    instance->dsp_result = MACHINE_DSP_SILENT;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_DSP_EI_BASE &&
      address - MACHINE_DSP_EI_BASE < UINT32_C(512)) {
    size_t index = (size_t)((address - MACHINE_DSP_EI_BASE) / UINT32_C(4));
    instance->dsp_ei[index] = (uint16_t)value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_PBUS_DEST) {
    instance->pbus_destination = value;
    instance->pbus_destination_written = 1;
    instance->pbus_armed = 0;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Supervisor word writes to the revision register are diagnostic strobes. */
  if (address == MACHINE_MADAM_REVISION) {
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_MSYSBITS && valid_msysbits(value)) {
    instance->madam_msysbits = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_MCTL &&
      (value & ~MACHINE_MADAM_MCTL_FIELDS) == 0U) {
    instance->madam_mctl = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_SLTIME &&
      (value & ~MACHINE_MADAM_SLTIME_FIELDS) == 0U) {
    instance->madam_sltime = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_VDL_START) {
    instance->vdl_start = value;
    instance->vdl_start_written = 1;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_PBUS_LENGTH) {
    instance->pbus_length = value;
    instance->pbus_armed = value == UINT32_C(4) &&
                           instance->pbus_destination_written != 0 &&
                           aligned_word(instance->pbus_destination) &&
                           ram_span(instance->madam_msysbits,
                                    instance->pbus_destination,
                                    MACHINE_PLAYER_PACKET_SIZE, RAM_DRAM,
                                    &offset);
    instance->pbus_destination_written = 0;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_XBUS_ADDR) {
    instance->xbus_dma_address = value;
    instance->xbus_dma_address_written = 1;
    instance->xbus_dma_programmed = 0;
    instance->sector_deadline = UINT64_C(0);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_MADAM_XBUS_LENGTH) {
    instance->xbus_dma_length = value;
    instance->xbus_dma_programmed = 1;
    try_start_sector(instance);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Encoder register functions are undocumented: accept the offsets the
   * stock setup uses with no video effect and keep reads refused. */
  if (address == MACHINE_BROOKTREE_BASE ||
      address == MACHINE_BROOKTREE_BASE + UINT32_C(0x04) ||
      address == MACHINE_BROOKTREE_BASE + UINT32_C(0x08) ||
      address == MACHINE_BROOKTREE_BASE + UINT32_C(0x18)) {
    count_inert(instance);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Assumption (owner decision, 2026-12-17): a word write of any value to the
     expansion bus type register has no effect here. No board was measured and
     whether hardware needs the timing fields is not known. Reads, byte and
     block stores and the neighbouring words stay refused. */
  if (address == MACHINE_CLIO_EXPANSION_TYPE) {
    count_inert(instance);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_AUDOUT &&
      (value & ~MACHINE_CLIO_AUDOUT_FIELDS) == 0U) {
    instance->clio_audout = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Only the cold power-on latch is modeled. Its bit clears on zero. */
  if (address == MACHINE_CLIO_CSTATBITS &&
      (value & ~MACHINE_CLIO_POWER_ON) == 0U) {
    instance->clio_cstatbits &= value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_IRQ_CLEAR) {
    instance->clio_irq_pending &= ~value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_CLIO_ADBIO &&
      (value & ~(MACHINE_CLIO_ADBIO_PINS | MACHINE_CLIO_ADBIO_DIRS)) == 0U) {
    instance->clio_adbio = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* The documented ADB interface selectors are Philips (0) and Brooktree (1). */
  if (address == MACHINE_CLIO_ADBCTL && value <= UINT32_C(1)) {
    instance->clio_adbctl = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (address == MACHINE_XBUS_SELECT) {
    uint8_t selected = (uint8_t)value;
    /* XBUS-10: a re-select of the unit already selected retains only the
       queued identify response and its read cursor. Every other reset below
       still applies. A different unit drops the queued response. The enables
       and the bit-2 latch are deliberately left alone (labelled choices). */
    if (selected != instance->xbus_selected) {
      instance->xbus_status_length = (size_t)0;
      instance->xbus_status_cursor = (size_t)0;
    }
    instance->xbus_selected = selected;
    instance->xbus_command_length = (size_t)0;
    instance->xbus_dma_address = UINT32_C(0);
    instance->xbus_dma_length = UINT32_C(0);
    instance->xbus_dma_address_written = 0;
    instance->xbus_dma_programmed = 0;
    instance->sector_deadline = UINT64_C(0);
    instance->sector_destination = UINT32_C(0);
    instance->sector_length = UINT32_C(0);
    instance->clio_irq_pending &= ~MACHINE_CLIO_XBUS_IRQ;
    (void)memset(instance->xbus_command, 0, sizeof(instance->xbus_command));
    instance->sector_result = instance->xbus_selected == UINT8_C(0)
                                  ? MACHINE_SECTOR_IDLE
                                  : MACHINE_SECTOR_REJECTED;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Assumption (from the public 1994 Portfolio OS header, 2026-12-18): a word
     store to the poll word stores its low nibble as the enables. The status
     bits are read-only, and MEDIA_ACCESS is write-one-to-clear with nothing to
     clear, so a bit-7 write is not stored and reads back clear. The store is
     no longer counted inert. Byte, block and unaligned stores and the
     neighbouring words keep their typed refusals. */
  if (address == MACHINE_XBUS_POLL) {
    instance->xbus_poll_enables = (uint8_t)(value & UINT32_C(0x0f));
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* Assumption (from the public 1994 Portfolio OS header, 2026-12-18): a word
     store in the command window appends its low 8 bits as the next command
     byte in store order, mirroring the byte path. The cast drops the upper 24
     bits; that they carry no command data is an assumption from that public
     header, not measured hardware. A seventh byte parses the command, an
     eighth store sets the rejected result and appends nothing, and the bus
     answers OK in both cases. */
  if (address >= MACHINE_XBUS_COMMAND && address < MACHINE_XBUS_END) {
    if (instance->xbus_command_length >= MACHINE_SECTOR_COMMAND_SIZE) {
      instance->sector_result = MACHINE_SECTOR_REJECTED;
    } else {
      instance->xbus_command[instance->xbus_command_length] = (uint8_t)value;
      instance->xbus_command_length += (size_t)1;
      if (instance->xbus_command_length < MACHINE_SECTOR_COMMAND_SIZE) {
        instance->sector_result = MACHINE_SECTOR_INCOMPLETE;
      } else {
        parse_sector_command(instance);
      }
    }
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* A zero write clears the latched abort cause; a nonzero write keeps its
     existing unmapped refusal (the write-to-clear value is an assumption). */
  if (address == MACHINE_MADAM_ABORT_BITS && value == UINT32_C(0)) {
    instance->madam_abort_bits = UINT32_C(0);
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (set_clear_word(address, &slot, &clear)) {
    if (clear != 0) {
      instance->clio_set_clear[slot] &= ~value;
    } else {
      instance->clio_set_clear[slot] |= value;
    }
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  /* A value with a bit outside the mask falls through to the typed stop. */
  if (stored_word(address, &slot, &writable) && (value & ~writable) == 0U) {
    instance->stored_words[slot] = value;
    emit_event(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_OK,
               instance->mapping, instance->mapping);
    return MACHINE_STATUS_OK;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_ROM &&
      contained_word(address, UINT32_C(0), MACHINE_FZ1_ROM_SIZE)) {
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
  if (contained_word(address, MACHINE_ROM_BASE, instance->firmware_extent)) {
    emit_access(observer, observer_context, MACHINE_EVENT_WRITE, tick,
               instruction_address, address, value, MACHINE_BUS_READ_ONLY,
               instance->mapping, instance->mapping, MACHINE_ACCESS_WORD);
    return MACHINE_STATUS_READ_ONLY;
  }
  emit_access(observer, observer_context, MACHINE_EVENT_WRITE, tick,
             instruction_address, address, value, MACHINE_BUS_UNMAPPED,
             instance->mapping, instance->mapping, MACHINE_ACCESS_WORD);
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static void try_start_sector(machine *instance) {
  uint32_t offset = UINT32_C(0);
  if (instance->sector_result != MACHINE_SECTOR_IN_FLIGHT ||
      instance->xbus_command_length != MACHINE_SECTOR_COMMAND_SIZE ||
      !instance->xbus_dma_address_written ||
      !instance->xbus_dma_programmed || instance->sector_deadline != 0U) {
    return;
  }
  if (instance->xbus_dma_length != (uint32_t)MACHINE_SECTOR_SIZE ||
      (instance->xbus_dma_address & UINT32_C(3)) != UINT32_C(0) ||
      !ram_span(instance->madam_msysbits, instance->xbus_dma_address,
                MACHINE_SECTOR_SIZE, RAM_DRAM, &offset)) {
    instance->sector_result = MACHINE_SECTOR_DMA_REJECTED;
    return;
  }
  instance->sector_destination = instance->xbus_dma_address;
  instance->sector_length = instance->xbus_dma_length;
  if (instance->ticks > UINT64_MAX - UINT64_C(17)) {
    instance->sector_result = MACHINE_SECTOR_DMA_REJECTED;
    return;
  }
  /* The final setup write commits at ticks+1; completion is scheduled sixteen
     committed work boundaries after that point. */
  instance->sector_deadline = instance->ticks + UINT64_C(17);
}

/* The authored identify response, from the 1994 xbusdevice.c layout: tag,
   manufacturer, device, revision, flags, driver-table size and final status.
   The byte positions are facts from that public layout; the values are a
   labelled assumption, not measured hardware. Identify proper is unclaimed. */
static const uint8_t xbus_identify_response[12] = {
    UINT8_C(0x83), UINT8_C(0x00), UINT8_C(0x10), UINT8_C(0x00),
    UINT8_C(0x01), UINT8_C(0x00), UINT8_C(0x00), UINT8_C(0x00),
    UINT8_C(0x00), UINT8_C(0x00), UINT8_C(0x00), UINT8_C(0xe1)};

/* A complete seven-byte 0x83 identify. It completes for selected unit zero
   only (an authored choice: the response describes a CD-ROM and 0x0F/0x8F are
   the special buffer); any other selected unit is rejected. The response is
   queued immediately and expansion-bus interrupt 2 is raised. */
static void complete_identify(machine *instance) {
  if (instance->xbus_selected != UINT8_C(0)) {
    instance->sector_result = MACHINE_SECTOR_REJECTED;
    return;
  }
  (void)memcpy(instance->xbus_status, xbus_identify_response,
               sizeof(xbus_identify_response));
  instance->xbus_status_length = (size_t)12;
  instance->xbus_status_cursor = (size_t)0;
  instance->sector_result = MACHINE_SECTOR_IDLE;
  raise_interrupt(instance, MACHINE_CLIO_XBUS_BUS_IRQ);
}

static void parse_sector_command(machine *instance) {
  const uint8_t *command = instance->xbus_command;
  uint32_t lba;
  uint32_t count;
  /* The 0x83 identify is dispatched separately; the 0x10 READ path below stays
     byte-for-byte unchanged. */
  if (command[0] == UINT8_C(0x83) &&
      instance->xbus_command_length == MACHINE_SECTOR_COMMAND_SIZE) {
    complete_identify(instance);
    return;
  }
  if (instance->xbus_selected != UINT8_C(0) ||
      instance->xbus_command_length != MACHINE_SECTOR_COMMAND_SIZE ||
      command[0] != UINT8_C(0x10) || command[4] != UINT8_C(1)) {
    instance->sector_result = MACHINE_SECTOR_REJECTED;
    return;
  }
  lba = ((uint32_t)command[1] << 16U) |
        ((uint32_t)command[2] << 8U) | (uint32_t)command[3];
  count = ((uint32_t)command[5] << 8U) | (uint32_t)command[6];
  if (count != UINT32_C(1)) {
    instance->sector_result = MACHINE_SECTOR_REJECTED;
    return;
  }
  instance->sector_lba = lba;
  instance->sector_result = MACHINE_SECTOR_IN_FLIGHT;
  try_start_sector(instance);
}

static machine_status read_byte_at(const machine *instance, uint32_t address,
                                   uint8_t *out_value) {
  if (out_value == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  if (address < instance->firmware_extent &&
      instance->mapping == MACHINE_MAPPING_LOW_ROM) {
    *out_value = instance->firmware[(size_t)address];
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_ROM_BASE &&
      address - MACHINE_ROM_BASE < instance->firmware_extent) {
    *out_value = instance->firmware[(size_t)(address - MACHINE_ROM_BASE)];
    return MACHINE_STATUS_OK;
  }
  {
    ram_location ram = cpu_ram(instance, instance->mapping, address);
    if (ram.region != RAM_NONE) {
      *out_value = ram.region == RAM_DRAM ? instance->dram[(size_t)ram.offset]
                   : ram.region == RAM_VRAM
                       ? instance->vram[(size_t)ram.offset]
                       : UINT8_C(0);
      return MACHINE_STATUS_OK;
    }
  }
  if (address >= MACHINE_XBUS_POLL &&
      address - MACHINE_XBUS_POLL < UINT32_C(4)) {
    unsigned shift;
    if (!xbus_unit_present(instance, instance->xbus_selected)) {
      return MACHINE_STATUS_DATA_ABORT;
    }
    shift = (unsigned)(UINT32_C(3) - (address - MACHINE_XBUS_POLL)) * 8U;
    *out_value = (uint8_t)((uint32_t)xbus_poll_byte(instance) >> shift);
    return MACHINE_STATUS_OK;
  }
  if (in_xbus_command_window(address)) {
    *out_value = xbus_status_peek(instance);
    return MACHINE_STATUS_OK;
  }
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static machine_status write_byte_at(machine *instance, uint32_t address,
                                    uint8_t value) {
  if (address == MACHINE_XBUS_SELECT) {
    /* XBUS-10: mirror the word path. A re-select of the unit already selected
       retains only the queued identify response and its read cursor; a
       different unit drops it. Every other reset below still applies. The
       enables and the bit-2 latch are deliberately left alone (labelled
       choices). */
    if (value != instance->xbus_selected) {
      instance->xbus_status_length = (size_t)0;
      instance->xbus_status_cursor = (size_t)0;
    }
    instance->xbus_selected = value;
    instance->xbus_command_length = (size_t)0;
    instance->xbus_dma_address = UINT32_C(0);
    instance->xbus_dma_length = UINT32_C(0);
    instance->xbus_dma_address_written = 0;
    instance->xbus_dma_programmed = 0;
    instance->sector_deadline = UINT64_C(0);
    instance->sector_destination = UINT32_C(0);
    instance->sector_length = UINT32_C(0);
    instance->clio_irq_pending &= ~MACHINE_CLIO_XBUS_IRQ;
    instance->sector_result = value == UINT8_C(0) ? MACHINE_SECTOR_IDLE
                                                  : MACHINE_SECTOR_REJECTED;
    return MACHINE_STATUS_OK;
  }
  if (address >= MACHINE_XBUS_COMMAND &&
      address < MACHINE_XBUS_END) {
    if (instance->xbus_command_length >= MACHINE_SECTOR_COMMAND_SIZE) {
      instance->sector_result = MACHINE_SECTOR_REJECTED;
      return MACHINE_STATUS_OK;
    }
    instance->xbus_command[instance->xbus_command_length] = value;
    instance->xbus_command_length += (size_t)1;
    if (instance->xbus_command_length < MACHINE_SECTOR_COMMAND_SIZE) {
      instance->sector_result = MACHINE_SECTOR_INCOMPLETE;
    } else {
      parse_sector_command(instance);
    }
    return MACHINE_STATUS_OK;
  }
  if (instance->mapping == MACHINE_MAPPING_LOW_ROM &&
      address < MACHINE_FZ1_ROM_SIZE) {
    instance->mapping = MACHINE_MAPPING_LOW_DRAM;
    return MACHINE_STATUS_OK;
  }
  {
    ram_location ram = cpu_ram(instance, instance->mapping, address);
    if (ram.region != RAM_NONE) {
      if (ram.region == RAM_DRAM) {
        instance->dram[(size_t)ram.offset] = value;
      } else if (ram.region == RAM_VRAM) {
        instance->vram[(size_t)ram.offset] = value;
      }
      return MACHINE_STATUS_OK;
    }
  }
  if (contained_word(address & ~UINT32_C(3), MACHINE_ROM_BASE,
                     instance->firmware_extent)) {
    return MACHINE_STATUS_READ_ONLY;
  }
  return MACHINE_STATUS_DATA_UNMAPPED;
}

/* Display list control word, from the public meaning of its bits. Any bit
   outside the mask, the relative link among them, is refused. */
#define MACHINE_VDL_LINES UINT32_C(0x000001ff)
#define MACHINE_VDL_WORDS_SHIFT 9U
#define MACHINE_VDL_WORDS UINT32_C(0x0000003f)
#define MACHINE_VDL_LOAD_PREVIOUS UINT32_C(0x00008000)
#define MACHINE_VDL_LOAD_CURRENT UINT32_C(0x00010000)
#define MACHINE_VDL_VIDEO_DMA UINT32_C(0x00200000)
#define MACHINE_VDL_ALLOWED UINT32_C(0x0021ffff)
#define MACHINE_VDL_HEADER ((size_t)16)
#define MACHINE_VDL_WORD_LIMIT 34U
#define MACHINE_VDL_ENTRY_LIMIT 4U
/* Two lines share one row of the bitmap. */
#define MACHINE_PAIR_ROW ((size_t)1280)
#define MACHINE_BITMAP_SIZE \
  ((size_t)(MACHINE_FRAME_HEIGHT / 2U) * MACHINE_PAIR_ROW)
#define MACHINE_COLOURS 32U

typedef struct colour_table {
  uint8_t red[MACHINE_COLOURS];
  uint8_t green[MACHINE_COLOURS];
  uint8_t blue[MACHINE_COLOURS];
} colour_table;

/* A colour word sets one table entry. A word with both top bits set (the
   background and display control words) is assumed to have no effect. */
static machine_video_result apply_vdl_word(uint32_t word,
                                           colour_table *table) {
  uint32_t index;
  if ((word >> 30U) == UINT32_C(3)) {
    return MACHINE_VIDEO_NONE;
  }
  if ((word >> 30U) == UINT32_C(2)) {
    return MACHINE_VIDEO_CONTROL_CODE;
  }
  if ((word & UINT32_C(0x60000000)) != UINT32_C(0)) {
    return MACHINE_VIDEO_COLOUR_SELECTOR;
  }
  index = (word >> 24U) & UINT32_C(0x1f);
  table->red[index] = (uint8_t)(word >> 16U);
  table->green[index] = (uint8_t)(word >> 8U);
  table->blue[index] = (uint8_t)word;
  return MACHINE_VIDEO_NONE;
}

/* Follows absolute links to the first entry with video DMA, which must hold
   the whole picture. DRAWN means out_bitmap is the VRAM offset of a complete
   bitmap; any other result is why there is no frame. */
static machine_video_result walk_vdl(const machine *instance,
                                     colour_table *table,
                                     uint32_t *out_bitmap) {
  uint32_t address = instance->vdl_start;
  unsigned entry;
  for (entry = 0U; entry < MACHINE_VDL_ENTRY_LIMIT; entry += 1U) {
    uint32_t offset = UINT32_C(0);
    uint32_t control;
    uint32_t current;
    uint32_t count;
    uint32_t word;
    if (!aligned_word(address) ||
        !ram_span(instance->madam_msysbits, address, MACHINE_VDL_HEADER,
                  RAM_VRAM, &offset)) {
      return MACHINE_VIDEO_LIST_RANGE;
    }
    control = assemble_be32(&instance->vram[offset]);
    count = (control >> MACHINE_VDL_WORDS_SHIFT) & MACHINE_VDL_WORDS;
    if (count > MACHINE_VDL_WORD_LIMIT) {
      return MACHINE_VIDEO_WORD_COUNT;
    }
    if ((control & ~MACHINE_VDL_ALLOWED) != UINT32_C(0)) {
      return MACHINE_VIDEO_CONTROL_BITS;
    }
    if (!ram_span(instance->madam_msysbits, address,
                  MACHINE_VDL_HEADER + (size_t)count * (size_t)4, RAM_VRAM,
                  &offset)) {
      return MACHINE_VIDEO_LIST_RANGE;
    }
    for (word = UINT32_C(0); word < count; word += UINT32_C(1)) {
      machine_video_result result = apply_vdl_word(
          assemble_be32(&instance->vram[(size_t)offset + MACHINE_VDL_HEADER +
                                        (size_t)word * (size_t)4]),
          table);
      if (result != MACHINE_VIDEO_NONE) {
        return result;
      }
    }
    if ((control & MACHINE_VDL_VIDEO_DMA) == UINT32_C(0)) {
      address = assemble_be32(&instance->vram[(size_t)offset + (size_t)12]);
      continue;
    }
    if ((control & MACHINE_VDL_LOAD_CURRENT) == UINT32_C(0)) {
      return MACHINE_VIDEO_CURRENT_LOAD;
    }
    if ((control & MACHINE_VDL_LINES) != MACHINE_FRAME_HEIGHT) {
      return MACHINE_VIDEO_LINE_COUNT;
    }
    current = assemble_be32(&instance->vram[(size_t)offset + (size_t)4]);
    if ((control & MACHINE_VDL_LOAD_PREVIOUS) != UINT32_C(0) &&
        assemble_be32(&instance->vram[(size_t)offset + (size_t)8]) != current) {
      return MACHINE_VIDEO_PREVIOUS_BUFFER;
    }
    if (!aligned_word(current)) {
      return MACHINE_VIDEO_BITMAP_ALIGNMENT;
    }
    if (!ram_span(instance->madam_msysbits, current, MACHINE_BITMAP_SIZE,
                  RAM_VRAM, out_bitmap)) {
      return MACHINE_VIDEO_BITMAP_RANGE;
    }
    return MACHINE_VIDEO_DRAWN;
  }
  return MACHINE_VIDEO_ENTRY_LIMIT;
}

static void scanout_frame(machine *instance, uint64_t tick,
                          const machine_sinks *sinks) {
  colour_table table;
  uint32_t bitmap = UINT32_C(0);
  uint32_t index;
  size_t x;
  size_t y;
  /* Every field starts from bit repetition, so a list without colour words
     shows the pixel values themselves. */
  for (index = UINT32_C(0); index < MACHINE_COLOURS; index += UINT32_C(1)) {
    uint8_t level = (uint8_t)((index << 3U) | (index >> 2U));
    table.red[index] = level;
    table.green[index] = level;
    table.blue[index] = level;
  }
  /* Until the guest names a list there is none to walk or to refuse. */
  instance->video_status = instance->vdl_start_written != 0
                               ? walk_vdl(instance, &table, &bitmap)
                               : MACHINE_VIDEO_NONE;
  if (instance->video_status != MACHINE_VIDEO_DRAWN) {
    return;
  }
  for (y = (size_t)0; y < (size_t)MACHINE_FRAME_HEIGHT; y += (size_t)1) {
    for (x = (size_t)0; x < (size_t)MACHINE_FRAME_WIDTH; x += (size_t)1) {
      size_t at = (size_t)bitmap + (y >> 1U) * MACHINE_PAIR_ROW +
                  x * (size_t)4 + (y & (size_t)1) * (size_t)2;
      uint32_t pixel = ((uint32_t)instance->vram[at] << 8U) |
                       (uint32_t)instance->vram[at + (size_t)1];
      instance->frame[y * (size_t)MACHINE_FRAME_WIDTH + x] =
          UINT32_C(0xff000000) |
          ((uint32_t)table.red[(pixel >> 10U) & UINT32_C(0x1f)] << 16U) |
          ((uint32_t)table.green[(pixel >> 5U) & UINT32_C(0x1f)] << 8U) |
          (uint32_t)table.blue[pixel & UINT32_C(0x1f)];
    }
  }
  if (sinks != NULL && sinks->frame != NULL) {
    sinks->frame(sinks->context, tick, instance->frame, MACHINE_FRAME_WIDTH,
                 MACHINE_FRAME_HEIGHT, (size_t)MACHINE_FRAME_WIDTH);
  }
}

static int16_t signed_sample(uint16_t value) {
  int32_t signed_value = (value & UINT16_C(0x8000)) != UINT16_C(0)
                             ? (int32_t)value - INT32_C(65536)
                             : (int32_t)value;
  if (signed_value > INT16_MAX) {
    signed_value = INT16_MAX;
  }
  if (signed_value < INT16_MIN) {
    signed_value = INT16_MIN;
  }
  return (int16_t)signed_value;
}

static void execute_dsp_sample(machine *instance, uint64_t tick,
                               const machine_sinks *sinks) {
  size_t pc = (size_t)0;
  size_t steps = (size_t)0;
  int valid = 0;
  int saw_left = 0;
  int saw_right = 0;
  int16_t left = 0;
  int16_t right = 0;
  instance->dsp_samples += UINT64_C(1);
  if (instance->dsp_nmem[0] == UINT16_C(0)) {
    instance->dsp_result = MACHINE_DSP_UNARMED;
    return;
  }
  while (pc < sizeof(instance->dsp_nmem) / sizeof(instance->dsp_nmem[0]) &&
         steps < (size_t)16) {
    uint16_t instruction = instance->dsp_nmem[pc];
    steps += (size_t)1;
    if ((instruction & UINT16_C(0xffc0)) == UINT16_C(0x81c0)) {
      valid = saw_left != 0 && saw_right != 0;
      break;
    }
    if ((instruction & UINT16_C(0xfc00)) != UINT16_C(0x9800) ||
        pc + (size_t)1 >=
            sizeof(instance->dsp_nmem) / sizeof(instance->dsp_nmem[0])) {
      break;
    }
    {
      uint16_t destination = instruction & UINT16_C(0x03ff);
      uint16_t operand = instance->dsp_nmem[pc + (size_t)1];
      uint16_t source;
      int16_t sample;
      if ((operand & UINT16_C(0xe000)) != UINT16_C(0x8000) ||
          (operand & UINT16_C(0x0c00)) != UINT16_C(0)) {
        break;
      }
      source = operand & UINT16_C(0x03ff);
      if (source >= UINT16_C(0x80)) {
        break;
      }
      sample = signed_sample(instance->dsp_ei[source]);
      if (destination == UINT16_C(0x03fe) && saw_left == 0) {
        left = sample;
        saw_left = 1;
      } else if (destination == UINT16_C(0x03ff) && saw_right == 0) {
        right = sample;
        saw_right = 1;
      } else {
        break;
      }
      pc += (size_t)2;
      steps += (size_t)1;
    }
  }
  if (!valid) {
    left = 0;
    right = 0;
    instance->dsp_result = MACHINE_DSP_INVALID;
  } else {
    instance->dsp_result = left == 0 && right == 0 ? MACHINE_DSP_SILENT
                                                   : MACHINE_DSP_OUTPUT;
  }
  if (sinks != NULL && sinks->pcm != NULL) {
    sinks->pcm(sinks->context, tick, left, right, MACHINE_AUDIO_RATE);
  }
}

static void complete_sector(machine *instance) {
  size_t actual = (size_t)0;
  int provider_ok;
  uint32_t offset = UINT32_C(0);
  if (instance->sector_result != MACHINE_SECTOR_IN_FLIGHT) {
    return;
  }
  if (instance->sector_provider == NULL || instance->media_extent == UINT64_C(0) ||
      (uint64_t)instance->sector_lba >=
          instance->media_extent / (uint64_t)MACHINE_SECTOR_SIZE) {
    instance->sector_result = MACHINE_SECTOR_MEDIA_REFUSED;
    return;
  }
  if (instance->sector_length != (uint32_t)MACHINE_SECTOR_SIZE ||
      !ram_span(instance->madam_msysbits, instance->sector_destination,
                MACHINE_SECTOR_SIZE, RAM_DRAM, &offset)) {
    instance->sector_result = MACHINE_SECTOR_DMA_REJECTED;
    return;
  }
  (void)memset(instance->sector_scratch, 0xa5, sizeof(instance->sector_scratch));
  provider_ok = instance->sector_provider(
      instance->sector_context, instance->sector_lba, instance->sector_scratch,
      sizeof(instance->sector_scratch), &actual);
  if (provider_ok == 0 || actual != MACHINE_SECTOR_SIZE) {
    instance->sector_result = MACHINE_SECTOR_PROVIDER_FAILED;
    return;
  }
  (void)memcpy(&instance->dram[(size_t)offset],
               instance->sector_scratch, MACHINE_SECTOR_SIZE);
  instance->sector_result = MACHINE_SECTOR_COMPLETE;
  raise_interrupt(instance, MACHINE_CLIO_XBUS_IRQ);
}

static void process_deadlines(machine *instance, uint64_t tick,
                              const machine_sinks *sinks) {
  if (instance->sector_result == MACHINE_SECTOR_IN_FLIGHT &&
      instance->sector_deadline != UINT64_C(0) &&
      tick >= instance->sector_deadline) {
    complete_sector(instance);
  }
  if (tick == instance->next_field.next) {
    uint32_t offset = UINT32_C(0);
    if (instance->pbus_armed && instance->pbus_length == UINT32_C(4) &&
        aligned_word(instance->pbus_destination) &&
        ram_span(instance->madam_msysbits, instance->pbus_destination,
                 MACHINE_PLAYER_PACKET_SIZE, RAM_DRAM, &offset)) {
      size_t destination = (size_t)offset;
      instance->dram[destination] = instance->pending_a ? UINT8_C(0x81)
                                                        : UINT8_C(0x80);
      instance->dram[destination + 1U] = UINT8_C(0);
      instance->dram[destination + 2U] = UINT8_C(0);
      instance->dram[destination + 3U] = UINT8_C(0);
      instance->latched_a = instance->pending_a;
      instance->pbus_armed = 0;
      instance->pbus_destination_written = 0;
    }
    scanout_frame(instance, tick, sinks);
    step_deadline(&instance->next_field, MACHINE_FIELD_NUMERATOR,
                  MACHINE_FIELD_DENOM);
  }
  if (tick == instance->next_audio.next) {
    execute_dsp_sample(instance, tick, sinks);
    step_deadline(&instance->next_audio, MACHINE_WORK_HZ,
                  MACHINE_AUDIO_DENOM);
  }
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

static int condition_passes(uint32_t condition, uint32_t flags) {
  int zero = (flags & UINT32_C(0x40000000)) != UINT32_C(0);
  int negative = (flags & UINT32_C(0x80000000)) != UINT32_C(0);
  int carry = (flags & UINT32_C(0x20000000)) != UINT32_C(0);
  int overflow = (flags & UINT32_C(0x10000000)) != UINT32_C(0);
  switch (condition) {
  case UINT32_C(0x0):
    return zero;
  case UINT32_C(0x1):
    return !zero;
  case UINT32_C(0x2):
    return carry;
  case UINT32_C(0x3):
    return !carry;
  case UINT32_C(0x4):
    return negative;
  case UINT32_C(0x5):
    return !negative;
  case UINT32_C(0x6):
    return overflow;
  case UINT32_C(0x7):
    return !overflow;
  case UINT32_C(0x8):
    return carry && !zero;
  case UINT32_C(0x9):
    return !carry || zero;
  case UINT32_C(0xa):
    return negative == overflow;
  case UINT32_C(0xb):
    return negative != overflow;
  case UINT32_C(0xc):
    return !zero && negative == overflow;
  case UINT32_C(0xd):
    return zero || negative != overflow;
  case UINT32_C(0xe):
    return 1;
  default:
    return 0;
  }
}

static uint32_t nz_flags(uint32_t value) {
  return (value == UINT32_C(0) ? UINT32_C(0x40000000) : UINT32_C(0)) |
         (value & UINT32_C(0x80000000));
}

/* Returns the shifted or rotated second operand. carry holds the CPSR carry
   on entry and the shifter carry on return. The caller has refused the
   register-shift forms that name R15. */
static uint32_t shifter_operand(const machine *instance, uint32_t word,
                                uint32_t instruction_address, int immediate,
                                uint32_t *carry) {
  uint32_t value;
  uint32_t type;
  uint32_t amount;
  if (immediate) {
    unsigned rotation = (unsigned)((word >> 8U) & UINT32_C(15)) * 2U;
    value = rotate_right(word & UINT32_C(0xff), rotation);
    if (rotation != 0U) {
      *carry = value >> 31U;
    }
    return value;
  }
  value = register_value(instance, (unsigned)(word & UINT32_C(15)),
                         instruction_address);
  type = (word >> 5U) & UINT32_C(3);
  if ((word & UINT32_C(0x10)) != UINT32_C(0)) {
    amount = instance->registers[(word >> 8U) & UINT32_C(15)] & UINT32_C(0xff);
    if (amount == UINT32_C(0)) {
      return value;
    }
  } else {
    amount = (word >> 7U) & UINT32_C(31);
    if (amount == UINT32_C(0)) {
      if (type == UINT32_C(0)) {
        return value; /* LSL #0. */
      }
      if (type == UINT32_C(3)) {
        uint32_t carry_in = *carry;
        *carry = value & UINT32_C(1);
        return (carry_in << 31U) | (value >> 1U); /* RRX. */
      }
      amount = UINT32_C(32); /* LSR #32 and ASR #32. */
    }
  }
  /* amount is at least one here, and may exceed the register width. */
  switch (type) {
  case UINT32_C(0):
    *carry = amount <= UINT32_C(32)
                 ? (value >> (UINT32_C(32) - amount)) & UINT32_C(1)
                 : UINT32_C(0);
    return amount < UINT32_C(32) ? value << amount : UINT32_C(0);
  case UINT32_C(1):
    *carry = amount <= UINT32_C(32)
                 ? (value >> (amount - UINT32_C(1))) & UINT32_C(1)
                 : UINT32_C(0);
    return amount < UINT32_C(32) ? value >> amount : UINT32_C(0);
  case UINT32_C(2): {
    uint32_t sign = value >> 31U;
    if (amount >= UINT32_C(32)) {
      *carry = sign;
      return sign != UINT32_C(0) ? UINT32_MAX : UINT32_C(0);
    }
    *carry = (value >> (amount - UINT32_C(1))) & UINT32_C(1);
    return (value >> amount) |
           (sign != UINT32_C(0) ? ~(UINT32_MAX >> amount) : UINT32_C(0));
  }
  default:
    value = rotate_right(value, (unsigned)(amount & UINT32_C(31)));
    *carry = value >> 31U;
    return value;
  }
}

/* One adder serves every arithmetic operation. Subtraction supplies ~b, so
   the carry out is the inverse of borrow. */
static uint32_t add_with_carry(uint32_t a, uint32_t b, uint32_t carry_in,
                               uint32_t *flags) {
  uint64_t sum = (uint64_t)a + (uint64_t)b + (uint64_t)carry_in;
  uint32_t result = (uint32_t)sum;
  *flags = ((sum >> 32U) != UINT64_C(0) ? UINT32_C(0x20000000) : UINT32_C(0)) |
           (((~(a ^ b) & (a ^ result)) >> 31U) != UINT32_C(0)
                ? UINT32_C(0x10000000)
                : UINT32_C(0));
  return result;
}

/* MUL and MLA. The destination is bits 19:16 and the accumulate register
   bits 15:12, unlike data processing. */
static machine_status execute_multiply(machine *instance, uint32_t word,
                                       uint32_t instruction_address) {
  unsigned destination = (unsigned)((word >> 16U) & UINT32_C(15));
  unsigned register_n = (unsigned)((word >> 12U) & UINT32_C(15));
  unsigned register_s = (unsigned)((word >> 8U) & UINT32_C(15));
  unsigned register_m = (unsigned)(word & UINT32_C(15));
  int accumulate = (word & UINT32_C(0x00200000)) != UINT32_C(0);
  int writes_flags = (word & UINT32_C(0x00100000)) != UINT32_C(0);
  uint32_t addend;
  uint32_t result;

  /* R15 is not an operand or destination, and Rd equal to Rm gives no
     usable result on hardware. */
  if (destination == 15U || register_m == 15U ||
      register_s == 15U || (accumulate && register_n == 15U) ||
      destination == register_m) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  addend = accumulate ? instance->registers[register_n] : UINT32_C(0);
  result = (uint32_t)((uint64_t)instance->registers[register_m] *
                          instance->registers[register_s] +
                      addend);
  instance->registers[destination] = result;
  if (writes_flags) {
    /* The data sheet leaves C meaningless, so C and V are kept. */
    instance->cpsr_flags =
        nz_flags(result) | (instance->cpsr_flags & UINT32_C(0x30000000));
  }
  instance->pc = instruction_address + UINT32_C(4);
  return MACHINE_STATUS_OK;
}

static machine_status execute_data_processing(machine *instance, uint32_t word,
                                              uint32_t instruction_address) {
  uint32_t next_pc = instruction_address + UINT32_C(4);
  uint32_t opcode = (word >> 21U) & UINT32_C(15);
  unsigned register_n = (unsigned)((word >> 16U) & UINT32_C(15));
  unsigned destination = (unsigned)((word >> 12U) & UINT32_C(15));
  int immediate = (word & UINT32_C(0x02000000)) != UINT32_C(0);
  int writes_flags = (word & UINT32_C(0x00100000)) != UINT32_C(0);
  int compare = opcode >= UINT32_C(8) && opcode <= UINT32_C(11);
  int move = opcode == UINT32_C(13) || opcode == UINT32_C(15);
  uint32_t old_carry =
      (instance->cpsr_flags & UINT32_C(0x20000000)) != UINT32_C(0)
          ? UINT32_C(1)
          : UINT32_C(0);
  uint32_t shifter_carry = old_carry;
  uint32_t arithmetic_flags = UINT32_C(0);
  int logical = 0;
  uint32_t operand2;
  uint32_t left;
  uint32_t result;

  /* Bits 7 and 4 together are the multiply, swap and halfword space. */
  if (!immediate && (word & UINT32_C(0x90)) == UINT32_C(0x90)) {
    if ((word & UINT32_C(0x0fc000f0)) != UINT32_C(0x00000090)) {
      return MACHINE_STATUS_UNSUPPORTED; /* Halfword and long forms. */
    }
    return execute_multiply(instance, word, instruction_address);
  }
  if (!immediate && (word & UINT32_C(0x10)) != UINT32_C(0) &&
      (register_n == 15U || destination == 15U ||
       (word & UINT32_C(15)) == UINT32_C(15) ||
       ((word >> 8U) & UINT32_C(15)) == UINT32_C(15))) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  if ((compare && (!writes_flags || destination != 0U)) ||
      (move && register_n != 0U) ||
      (writes_flags && destination == 15U)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }

  operand2 = shifter_operand(instance, word, instruction_address, immediate,
                             &shifter_carry);
  left = register_value(instance, register_n, instruction_address);
  switch (opcode) {
  case UINT32_C(0): /* AND */
  case UINT32_C(8): /* TST */
    result = left & operand2;
    logical = 1;
    break;
  case UINT32_C(1): /* EOR */
  case UINT32_C(9): /* TEQ */
    result = left ^ operand2;
    logical = 1;
    break;
  case UINT32_C(2):  /* SUB */
  case UINT32_C(10): /* CMP */
    result = add_with_carry(left, ~operand2, UINT32_C(1), &arithmetic_flags);
    break;
  case UINT32_C(3): /* RSB */
    result = add_with_carry(operand2, ~left, UINT32_C(1), &arithmetic_flags);
    break;
  case UINT32_C(4):  /* ADD */
  case UINT32_C(11): /* CMN */
    result = add_with_carry(left, operand2, UINT32_C(0), &arithmetic_flags);
    break;
  case UINT32_C(5): /* ADC */
    result = add_with_carry(left, operand2, old_carry, &arithmetic_flags);
    break;
  case UINT32_C(6): /* SBC */
    result = add_with_carry(left, ~operand2, old_carry, &arithmetic_flags);
    break;
  case UINT32_C(7): /* RSC */
    result = add_with_carry(operand2, ~left, old_carry, &arithmetic_flags);
    break;
  case UINT32_C(12): /* ORR */
    result = left | operand2;
    logical = 1;
    break;
  case UINT32_C(13): /* MOV */
    result = operand2;
    logical = 1;
    break;
  case UINT32_C(14): /* BIC */
    result = left & ~operand2;
    logical = 1;
    break;
  default: /* MVN */
    result = ~operand2;
    logical = 1;
    break;
  }
  if (writes_flags) {
    if (logical) {
      /* Logical operations take C from the shifter and keep V. */
      arithmetic_flags =
          (shifter_carry != UINT32_C(0) ? UINT32_C(0x20000000) : UINT32_C(0)) |
          (instance->cpsr_flags & UINT32_C(0x10000000));
    }
    instance->cpsr_flags = nz_flags(result) | arithmetic_flags;
  }
  if (!compare) {
    if (destination == 15U) {
      next_pc = result;
    } else {
      instance->registers[destination] = result;
    }
  }
  instance->pc = next_pc;
  return MACHINE_STATUS_OK;
}

/* LDR, STR, LDRB and STRB. Register state is committed only after the bus
   access succeeds. */
static machine_status execute_single_transfer(
    machine *instance, uint32_t word, uint32_t instruction_address,
    uint64_t tick, machine_observer_fn observer, void *observer_context,
    machine_stage *out_stage) {
  uint32_t next_pc = instruction_address + UINT32_C(4);
  unsigned register_offset = (unsigned)((word >> 25U) & UINT32_C(1));
  unsigned load = (unsigned)((word >> 20U) & UINT32_C(1));
  unsigned byte = (unsigned)((word >> 22U) & UINT32_C(1));
  unsigned pre = (unsigned)((word >> 24U) & UINT32_C(1));
  unsigned up = (unsigned)((word >> 23U) & UINT32_C(1));
  unsigned w_bit = (unsigned)((word >> 21U) & UINT32_C(1));
  unsigned writeback = (pre == 0U || w_bit != 0U) ? 1U : 0U;
  unsigned register_n = (unsigned)((word >> 16U) & UINT32_C(15));
  unsigned destination = (unsigned)((word >> 12U) & UINT32_C(15));
  unsigned register_m = (unsigned)(word & UINT32_C(15));
  uint32_t offset = word & UINT32_C(0xfff);
  uint32_t base;
  uint32_t indexed;
  uint32_t address;
  uint32_t value = UINT32_C(0);
  machine_status access_status;
  /* Refused: the undefined bit 4 space, the T forms, and the R15 and
     overlapping-register cases that ARM leaves unpredictable. */
  if ((register_offset != 0U &&
       ((word & UINT32_C(0x10)) != UINT32_C(0) || register_m == 15U ||
        (writeback != 0U && register_m == register_n))) ||
      (pre == 0U && w_bit != 0U) ||
      (writeback != 0U && (register_n == 15U || register_n == destination)) ||
      (byte != 0U && destination == 15U)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  if (register_offset != 0U) {
    uint32_t carry =
        (instance->cpsr_flags & UINT32_C(0x20000000)) != UINT32_C(0)
            ? UINT32_C(1)
            : UINT32_C(0);
    offset = shifter_operand(instance, word, instruction_address, 0, &carry);
  }
  base = register_value(instance, register_n, instruction_address);
  indexed = up != 0U ? base + offset : base - offset;
  address = pre != 0U ? indexed : base;
  *out_stage = load != 0U ? MACHINE_STAGE_DATA_READ : MACHINE_STAGE_DATA_WRITE;
  if (load != 0U) {
    uint32_t page = UINT32_C(0);
    if (byte != 0U) {
      uint8_t byte_value = UINT8_C(0);
      access_status = read_byte_at(instance, address, &byte_value);
      value = (uint32_t)byte_value;
    } else if (aligned_word(address) &&
               sport_page(address, MACHINE_SPORT_LATCH, &page)) {
      /* A page load changes the latch, so only this path performs it. Fetch,
         block load and inspection refuse the range. The latch holds the data
         as it was now, which is an assumption. */
      (void)memcpy(instance->sport_latch, &instance->vram[(size_t)page],
                   sizeof(instance->sport_latch));
      instance->sport_latched = 1;
      access_status = MACHINE_STATUS_OK;
    } else {
      access_status = read_word_at(instance, address, &value);
    }
    emit_access(observer, observer_context, MACHINE_EVENT_READ, tick,
               instruction_address, address,
               access_status == MACHINE_STATUS_OK ? value : UINT32_C(0),
               access_status == MACHINE_STATUS_OK
                   ? MACHINE_BUS_OK
                   : failed_bus_status(access_status),
               instance->mapping, instance->mapping, byte != 0U ? MACHINE_ACCESS_BYTE : MACHINE_ACCESS_WORD);
    if (access_status == MACHINE_STATUS_DATA_ABORT) {
      /* A poll read of a selected absent unit enters the data-abort exception
         before any destination write or writeback. */
      instance->madam_abort_bits |= MACHINE_MADAM_ABORT_CLIOT;
      enter_exception(instance, MACHINE_PSR_MODE_ABT, UINT32_C(0x10),
                      instruction_address + UINT32_C(8),
                      MACHINE_PSR_IRQ_DISABLE, MACHINE_EXCEPTION_DATA_ABORT,
                      address, tick, instruction_address, observer,
                      observer_context);
      return MACHINE_STATUS_OK;
    }
    if (access_status != MACHINE_STATUS_OK) {
      return access_status;
    }
    /* The command window is dual-ported: a successful load consumes one
       status byte, whatever the access width. */
    if (in_xbus_command_window(address) &&
        instance->xbus_status_cursor < instance->xbus_status_length) {
      instance->xbus_status_cursor += (size_t)1;
    }
    if (destination == 15U) {
      next_pc = value;
    } else {
      instance->registers[destination] = value;
    }
  } else {
    /* A stored R15 is the instruction address plus twelve. */
    value = destination == 15U ? instruction_address + UINT32_C(12)
                               : instance->registers[destination];
    if (byte != 0U) {
      machine_mapping previous = instance->mapping;
      access_status = write_byte_at(instance, address, (uint8_t)value);
      emit_access(observer, observer_context, MACHINE_EVENT_WRITE, tick,
                 instruction_address, address, value & UINT32_C(0xff),
                 access_status == MACHINE_STATUS_OK
                     ? MACHINE_BUS_OK
                     : (access_status == MACHINE_STATUS_READ_ONLY
                                ? MACHINE_BUS_READ_ONLY
                                : MACHINE_BUS_UNMAPPED),
                 previous, previous, MACHINE_ACCESS_BYTE);
      if (instance->mapping != previous) {
        emit_event(observer, observer_context, MACHINE_EVENT_MAPPING,
                   tick, instruction_address, address, value & UINT32_C(0xff),
                   MACHINE_BUS_OK, previous, instance->mapping);
      }
    } else {
      access_status = write_word_at(instance, address, value, observer,
                                    observer_context, tick,
                                    instruction_address);
    }
    if (access_status != MACHINE_STATUS_OK) {
      return access_status;
    }
  }
  if (writeback != 0U) {
    instance->registers[register_n] = indexed;
  }
  instance->pc = next_pc;
  return MACHINE_STATUS_OK;
}

/* A block store word is acceptable when it lands in RAM under the mapping in
   force when it would be written, in the low window that the first such word
   remaps, or in NVRAM. Everything else is refused, device registers
   included. */
static machine_status classify_block_store(const machine *instance,
                                           uint32_t address,
                                           machine_mapping *mapping) {
  uint32_t index = UINT32_C(0);
  if (cpu_ram(instance, *mapping, address).region != RAM_NONE) {
    return MACHINE_STATUS_OK;
  }
  if (*mapping == MACHINE_MAPPING_LOW_ROM &&
      contained_word(address, UINT32_C(0), MACHINE_FZ1_ROM_SIZE)) {
    *mapping = MACHINE_MAPPING_LOW_DRAM;
    return MACHINE_STATUS_OK;
  }
  if (nvram_index(address, &index)) {
    return MACHINE_STATUS_OK;
  }
  if (contained_word(address, MACHINE_ROM_BASE, instance->firmware_extent)) {
    return MACHINE_STATUS_READ_ONLY;
  }
  return MACHINE_STATUS_DATA_UNMAPPED;
}

static machine_bus_status failed_bus_status(machine_status status) {
  if (status == MACHINE_STATUS_DATA_UNALIGNED) {
    return MACHINE_BUS_UNALIGNED;
  }
  if (status == MACHINE_STATUS_DATA_ABORT) {
    return MACHINE_BUS_ABORT;
  }
  return status == MACHINE_STATUS_READ_ONLY ? MACHINE_BUS_READ_ONLY
                                            : MACHINE_BUS_UNMAPPED;
}

/* Returns whether mode is modelled, and writes its bank slot if it is. */
static int mode_index(uint32_t mode, unsigned *out_index) {
  switch (mode) {
  case MACHINE_PSR_MODE_USR:
    *out_index = 0U;
    return 1;
  case MACHINE_PSR_MODE_FIQ:
    *out_index = MACHINE_PSR_BANK_FIQ;
    return 1;
  case MACHINE_PSR_MODE_IRQ:
    *out_index = 2U;
    return 1;
  case MACHINE_PSR_MODE_SVC:
    *out_index = 3U;
    return 1;
  case MACHINE_PSR_MODE_ABT:
    *out_index = 4U;
    return 1;
  case MACHINE_PSR_MODE_UND:
    *out_index = 5U;
    return 1;
  default:
    return 0;
  }
}

static int user_mode(const machine *instance) {
  return (instance->cpsr_control & MACHINE_PSR_MODE) == MACHINE_PSR_MODE_USR;
}

/* The user bank's copy of a register, for a privileged mode. number is 0 to
   14: r13 and r14 are banked in slot 0, and r8 to r12 are banked away only
   while in FIQ. */
static uint32_t *user_register(machine *instance, unsigned number) {
  unsigned slot = 0U;
  (void)mode_index(instance->cpsr_control & MACHINE_PSR_MODE, &slot);
  if (number == 13U || number == 14U) {
    return &instance->bank_sp_lr[0][number - 13U];
  }
  if (slot == MACHINE_PSR_BANK_FIQ && number >= 8U && number <= 12U) {
    return &instance->bank_r8_r12[0][number - 8U];
  }
  return &instance->registers[number];
}

/* LDM and STM. Loads commit registers only after every word was read, and
   stores classify every target before the first write. */
static machine_status execute_block_transfer(
    machine *instance, uint32_t word, uint32_t instruction_address,
    uint64_t tick, machine_observer_fn observer, void *observer_context,
    machine_stage *out_stage) {
  uint32_t next_pc = instruction_address + UINT32_C(4);
  unsigned pre = (unsigned)((word >> 24U) & UINT32_C(1));
  unsigned up = (unsigned)((word >> 23U) & UINT32_C(1));
  unsigned psr = (unsigned)((word >> 22U) & UINT32_C(1));
  unsigned writeback = (unsigned)((word >> 21U) & UINT32_C(1));
  unsigned load = (unsigned)((word >> 20U) & UINT32_C(1));
  unsigned register_n = (unsigned)((word >> 16U) & UINT32_C(15));
  uint32_t list = word & UINT32_C(0xffff);
  unsigned registers[16];
  uint32_t values[16];
  uint32_t count = UINT32_C(0);
  uint32_t base;
  uint32_t lowest;
  uint32_t index;
  unsigned number;
  int returns =
      psr != 0U && load != 0U && (list & UINT32_C(0x8000)) != 0U;
  uint32_t saved = UINT32_C(0);
  size_t cursor0 = instance->xbus_status_cursor;

  /* The S bit is accepted only on a privileged load, in two forms. Without
     R15 it loads the user bank and takes no writeback. With R15 it is an
     exception return: the current bank is loaded and the saved status
     restored, so that status must have been written. */
  if (register_n == 15U || list == UINT32_C(0) ||
      (writeback != 0U && (list & (UINT32_C(1) << register_n)) != 0U) ||
      (psr != 0U && (load == 0U || user_mode(instance) ||
                     (writeback != 0U && !returns)))) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  if (returns) {
    unsigned slot;
    unsigned target;
    /* An unwritten status is zero after reset, which the mode test below also
       refuses, so no guest can control the written test on its own. */
    if (!saved_status_slot(instance, &slot) || !instance->spsr_written[slot]) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    saved = instance->spsr[slot];
    /* No authored control reaches this: every writer of a saved status
       already refuses a mode that is not modelled. */
    if (!mode_index(saved & MACHINE_PSR_MODE, &target)) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
  }
  for (number = 0U; number < 16U; number += 1U) {
    if ((list & (UINT32_C(1) << number)) != 0U) {
      registers[count] = number;
      count += UINT32_C(1);
    }
  }
  base = instance->registers[register_n];
  if (up != 0U) {
    lowest = pre != 0U ? base + UINT32_C(4) : base;
  } else {
    lowest = base - count * UINT32_C(4) +
             (pre != 0U ? UINT32_C(0) : UINT32_C(4));
  }
  *out_stage = load != 0U ? MACHINE_STAGE_DATA_READ : MACHINE_STAGE_DATA_WRITE;
  if (load == 0U) {
    for (index = UINT32_C(0); index < count; index += UINT32_C(1)) {
      /* A stored R15 is the instruction address plus twelve. */
      values[index] = registers[index] == 15U
                          ? instruction_address + UINT32_C(12)
                          : instance->registers[registers[index]];
    }
  }
  if (!aligned_word(lowest)) {
    emit_access(observer, observer_context,
               load != 0U ? MACHINE_EVENT_READ : MACHINE_EVENT_WRITE, tick,
               instruction_address, lowest,
               load != 0U ? UINT32_C(0) : values[0], MACHINE_BUS_UNALIGNED,
               instance->mapping, instance->mapping, MACHINE_ACCESS_BLOCK);
    return MACHINE_STATUS_DATA_UNALIGNED;
  }
  if (load != 0U) {
    for (index = UINT32_C(0); index < count; index += UINT32_C(1)) {
      uint32_t address = lowest + index * UINT32_C(4);
      uint32_t value = UINT32_C(0);
      machine_status status = read_word_at(instance, address, &value);
      emit_access(observer, observer_context, MACHINE_EVENT_READ, tick,
                 instruction_address, address,
                 status == MACHINE_STATUS_OK ? value : UINT32_C(0),
                 status == MACHINE_STATUS_OK ? MACHINE_BUS_OK
                                             : failed_bus_status(status),
                 instance->mapping, instance->mapping, MACHINE_ACCESS_BLOCK);
      if (status != MACHINE_STATUS_OK) {
        /* A failed block load consumes nothing: restore the pre-load cursor
           before the terminal stop or the abort. */
        instance->xbus_status_cursor = cursor0;
        if (status == MACHINE_STATUS_DATA_ABORT) {
          instance->madam_abort_bits |= MACHINE_MADAM_ABORT_CLIOT;
          enter_exception(instance, MACHINE_PSR_MODE_ABT, UINT32_C(0x10),
                          instruction_address + UINT32_C(8),
                          MACHINE_PSR_IRQ_DISABLE,
                          MACHINE_EXCEPTION_DATA_ABORT, address, tick,
                          instruction_address, observer, observer_context);
          return MACHINE_STATUS_OK;
        }
        return status;
      }
      if (in_xbus_command_window(address) &&
          instance->xbus_status_cursor < instance->xbus_status_length) {
        instance->xbus_status_cursor += (size_t)1;
      }
      values[index] = value;
    }
    for (index = UINT32_C(0); index < count; index += UINT32_C(1)) {
      if (registers[index] == 15U) {
        next_pc = values[index];
      } else if (psr != 0U && !returns) {
        *user_register(instance, registers[index]) = values[index];
      } else {
        instance->registers[registers[index]] = values[index];
      }
    }
  } else {
    machine_mapping mapping = instance->mapping;
    for (index = UINT32_C(0); index < count; index += UINT32_C(1)) {
      uint32_t address = lowest + index * UINT32_C(4);
      machine_status status =
          classify_block_store(instance, address, &mapping);
      if (status != MACHINE_STATUS_OK) {
        emit_access(observer, observer_context, MACHINE_EVENT_WRITE, tick,
                   instruction_address, address, values[index],
                   failed_bus_status(status), instance->mapping,
                   instance->mapping, MACHINE_ACCESS_BLOCK);
        return status;
      }
    }
    for (index = UINT32_C(0); index < count; index += UINT32_C(1)) {
      machine_status status = write_word_at(
          instance, lowest + index * UINT32_C(4), values[index], observer,
          observer_context, tick, instruction_address);
      if (status != MACHINE_STATUS_OK) {
        return status;
      }
    }
  }
  if (writeback != 0U) {
    instance->registers[register_n] =
        up != 0U ? base + count * UINT32_C(4) : base - count * UINT32_C(4);
  }
  /* After the writeback, which belongs to the mode being left. */
  if (returns) {
    instance->cpsr_flags = saved & MACHINE_CPSR_FLAGS;
    switch_mode(instance, saved);
  }
  instance->pc = next_pc;
  return MACHINE_STATUS_OK;
}

/* The callers accept only modelled modes before reaching here. */
static void switch_mode(machine *instance, uint32_t control) {
  unsigned from;
  unsigned to;
  unsigned from_fiq;
  unsigned to_fiq;
  unsigned index;
  if (!mode_index(instance->cpsr_control & MACHINE_PSR_MODE, &from) ||
      !mode_index(control & MACHINE_PSR_MODE, &to)) {
    return;
  }
  if (from != to) {
    instance->bank_sp_lr[from][0] = instance->registers[13];
    instance->bank_sp_lr[from][1] = instance->registers[14];
    instance->registers[13] = instance->bank_sp_lr[to][0];
    instance->registers[14] = instance->bank_sp_lr[to][1];
  }
  from_fiq = from == MACHINE_PSR_BANK_FIQ ? 1U : 0U;
  to_fiq = to == MACHINE_PSR_BANK_FIQ ? 1U : 0U;
  if (from_fiq != to_fiq) {
    for (index = 0U; index < 5U; index += 1U) {
      instance->bank_r8_r12[from_fiq][index] = instance->registers[8U + index];
      instance->registers[8U + index] = instance->bank_r8_r12[to_fiq][index];
    }
  }
  instance->cpsr_control = control & MACHINE_PSR_CONTROL;
}

/* The source rules CPSR and SPSR writes share: field both refuses reserved
   bits above the control byte, and a written control byte must name a
   modelled mode. */
static int status_source_accepted(uint32_t field, uint32_t value,
                                  int writes_control) {
  unsigned index;
  if (field == MACHINE_PSR_FIELD_BOTH &&
      (value & ~(MACHINE_PSR_DEFINED_BITS | MACHINE_PSR_CONTROL)) != 0U) {
    return 0;
  }
  return !writes_control ||
         ((value & MACHINE_PSR_RESERVED_CONTROL) == 0U &&
          mode_index(value & MACHINE_PSR_MODE, &index));
}

/* MSR CPSR with a validated field value. Nothing changes unless the whole
   write is accepted. */
static machine_status write_cpsr(machine *instance, uint32_t field,
                                 uint32_t value) {
  int flags = field != MACHINE_PSR_FIELD_CONTROL;
  /* ARM60 protects the control bits in user mode. */
  int control = field != MACHINE_PSR_FIELD_FLAGS && !user_mode(instance);
  if (!status_source_accepted(field, value, control)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  if (flags) {
    instance->cpsr_flags = value & MACHINE_CPSR_FLAGS;
  }
  if (control) {
    switch_mode(instance, value);
  }
  return MACHINE_STATUS_OK;
}

/* The current mode's saved status slot. User mode has none. */
static int saved_status_slot(const machine *instance, unsigned *out_index) {
  return !user_mode(instance) &&
         mode_index(instance->cpsr_control & MACHINE_PSR_MODE, out_index);
}

/* One exception entry for the software interrupt, the data abort and the
   future FIQ. The status is read before the bank switch; the link register
   and saved status are written after it, into the target bank. */
static void enter_exception(machine *instance, uint32_t mode, uint32_t vector,
                            uint32_t link, uint32_t extra_mask,
                            machine_exception_kind kind, uint32_t address,
                            uint64_t tick, uint32_t instruction_address,
                            machine_observer_fn observer,
                            void *observer_context) {
  uint32_t saved = instance->cpsr_flags | instance->cpsr_control;
  uint32_t from_mode = instance->cpsr_control & MACHINE_PSR_MODE;
  unsigned slot = 0U;
  switch_mode(instance, (instance->cpsr_control & ~MACHINE_PSR_MODE) | mode |
                            extra_mask);
  (void)saved_status_slot(instance, &slot);
  instance->registers[14] = link;
  instance->spsr[slot] = saved;
  instance->spsr_written[slot] = 1;
  instance->pc = vector;
  emit_exception(instance, observer, observer_context, kind, tick,
                 instruction_address, address, from_mode, mode, vector, link);
}

/* The matching return for SUBS pc, lr, #imm. The saved status is restored
   through the bank switch, so the banked registers follow it, and PC takes the
   target. */
static void leave_exception(machine *instance, uint32_t saved, uint32_t target,
                            uint64_t tick, uint32_t instruction_address,
                            machine_observer_fn observer,
                            void *observer_context) {
  uint32_t from_mode = instance->cpsr_control & MACHINE_PSR_MODE;
  instance->cpsr_flags = saved & MACHINE_CPSR_FLAGS;
  switch_mode(instance, saved);
  instance->pc = target;
  emit_exception(instance, observer, observer_context,
                 MACHINE_EXCEPTION_RETURN, tick, instruction_address,
                 UINT32_C(0), from_mode, saved & MACHINE_PSR_MODE, UINT32_C(0),
                 target);
}

/* MSR SPSR. A partial write needs an earlier full one. */
static machine_status write_spsr(machine *instance, uint32_t field,
                                 uint32_t value) {
  unsigned slot;
  uint32_t taken = MACHINE_CPSR_FLAGS | MACHINE_PSR_CONTROL;
  if (field == MACHINE_PSR_FIELD_FLAGS) {
    taken = MACHINE_CPSR_FLAGS;
  } else if (field == MACHINE_PSR_FIELD_CONTROL) {
    taken = MACHINE_PSR_CONTROL;
  }
  if (!saved_status_slot(instance, &slot) ||
      (field != MACHINE_PSR_FIELD_BOTH && !instance->spsr_written[slot]) ||
      !status_source_accepted(field, value,
                              field != MACHINE_PSR_FIELD_FLAGS)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  instance->spsr[slot] = (instance->spsr[slot] & ~taken) | (value & taken);
  instance->spsr_written[slot] = 1;
  return MACHINE_STATUS_OK;
}

/* Word SWP (ARM60 data sheet section 4.9): a read, then a write of Rm, then
   Rd takes the old word. Byte swap is not implemented. R15 is refused as any
   operand. */
static machine_status execute_swap(machine *instance, uint32_t word,
                                   uint32_t instruction_address, uint64_t tick,
                                   machine_observer_fn observer,
                                   void *observer_context,
                                   machine_stage *out_stage) {
  unsigned register_n = (unsigned)((word >> 16U) & UINT32_C(15));
  unsigned destination = (unsigned)((word >> 12U) & UINT32_C(15));
  unsigned register_m = (unsigned)(word & UINT32_C(15));
  uint32_t address;
  uint32_t stored;
  uint32_t loaded = UINT32_C(0);
  machine_status status;
  size_t cursor0 = instance->xbus_status_cursor;
  if (register_n == 15U || destination == 15U || register_m == 15U) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  address = instance->registers[register_n];
  stored = instance->registers[register_m];
  *out_stage = MACHINE_STAGE_DATA_READ;
  status = read_word_at(instance, address, &loaded);
  emit_access(observer, observer_context, MACHINE_EVENT_READ, tick,
              instruction_address, address,
              status == MACHINE_STATUS_OK ? loaded : UINT32_C(0),
              status == MACHINE_STATUS_OK ? MACHINE_BUS_OK
                                          : failed_bus_status(status),
              instance->mapping, instance->mapping, MACHINE_ACCESS_WORD);
  if (status != MACHINE_STATUS_OK) {
    if (status == MACHINE_STATUS_DATA_ABORT) {
      /* The read aborted: restore the cursor and enter the exception before
         the store and the destination write. */
      instance->xbus_status_cursor = cursor0;
      instance->madam_abort_bits |= MACHINE_MADAM_ABORT_CLIOT;
      enter_exception(instance, MACHINE_PSR_MODE_ABT, UINT32_C(0x10),
                      instruction_address + UINT32_C(8),
                      MACHINE_PSR_IRQ_DISABLE, MACHINE_EXCEPTION_DATA_ABORT,
                      address, tick, instruction_address, observer,
                      observer_context);
      return MACHINE_STATUS_OK;
    }
    return status;
  }
  /* A successful command-window read consumes one status byte; a failed write
     restores the pre-swap cursor so the swap consumes nothing. */
  if (in_xbus_command_window(address) &&
      instance->xbus_status_cursor < instance->xbus_status_length) {
    instance->xbus_status_cursor += (size_t)1;
  }
  *out_stage = MACHINE_STAGE_DATA_WRITE;
  status = write_word_at(instance, address, stored, observer, observer_context,
                         tick, instruction_address);
  if (status != MACHINE_STATUS_OK) {
    instance->xbus_status_cursor = cursor0;
    return status;
  }
  instance->registers[destination] = loaded;
  instance->pc = instruction_address + UINT32_C(4);
  return MACHINE_STATUS_OK;
}

static machine_status execute_instruction(machine *instance, uint32_t word,
                                          uint32_t instruction_address,
                                          uint64_t tick,
                                          machine_observer_fn observer,
                                          void *observer_context,
                                          machine_stage *out_stage) {
  uint32_t next_pc = instruction_address + UINT32_C(4);
  uint32_t condition = word >> 28U;
  unsigned destination;
  uint32_t result;
  uint32_t field;
  *out_stage = MACHINE_STAGE_DECODE;
  if (condition == UINT32_C(0xf)) {
    return MACHINE_STATUS_UNSUPPORTED;
  }
  /* A failed condition has no effect beyond advancing. */
  if (!condition_passes(condition, instance->cpsr_flags)) {
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* SWI. The shared entry reads the old status before the bank switch and
     writes the link register and saved status after it. */
  if ((word & UINT32_C(0x0f000000)) == UINT32_C(0x0f000000)) {
    enter_exception(instance, MACHINE_PSR_MODE_SVC, UINT32_C(0x00000008),
                    next_pc, MACHINE_PSR_IRQ_DISABLE, MACHINE_EXCEPTION_SWI,
                    UINT32_C(0x00000008), tick, instruction_address, observer,
                    observer_context);
    return MACHINE_STATUS_OK;
  }

  /* The PSR transfer forms overlap data processing and are matched first. */
  /* MOVS pc, lr restores the saved status and branches to the link address
     of the mode being left. */
  if ((word & UINT32_C(0x0fffffff)) == UINT32_C(0x01b0f00e)) {
    unsigned slot;
    uint32_t saved;
    if (!saved_status_slot(instance, &slot) || !instance->spsr_written[slot]) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    saved = instance->spsr[slot];
    next_pc = instance->registers[14];
    instance->cpsr_flags = saved & MACHINE_CPSR_FLAGS;
    switch_mode(instance, saved);
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* SUBS pc, lr, #imm: the data-abort retry (#8) and the FIQ return (#4). Only
     the immediate SUB form with Rn=14, Rd=15, S=1. The saved status must have
     been written for the current mode; every other S-bit PC write, including
     a shifted MOVS pc, lr, stays refused by the blanket rule below. */
  if ((word & UINT32_C(0x0ffff000)) == UINT32_C(0x025ef000)) {
    unsigned slot;
    uint32_t saved;
    uint32_t target;
    if (!saved_status_slot(instance, &slot) || !instance->spsr_written[slot]) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    saved = instance->spsr[slot];
    target = instance->registers[14] - (word & UINT32_C(0xfff));
    leave_exception(instance, saved, target, tick, instruction_address,
                    observer, observer_context);
    return MACHINE_STATUS_OK;
  }

  /* MRS Rd, CPSR. */
  if ((word & UINT32_C(0x0fbf0fff)) == UINT32_C(0x010f0000) &&
      (word & UINT32_C(0x00400000)) == UINT32_C(0)) {
    destination = (unsigned)((word >> 12U) & UINT32_C(0xf));
    if (destination == 15U) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    instance->registers[destination] =
        instance->cpsr_flags | instance->cpsr_control;
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* MSR, register or rotated immediate. Other field values fall through and
     are refused as data processing. */
  field = (word >> 16U) & UINT32_C(0xf);
  if (((word & UINT32_C(0x0fb0fff0)) == UINT32_C(0x0120f000) ||
       (word & UINT32_C(0x0fb0f000)) == UINT32_C(0x0320f000)) &&
      (field == MACHINE_PSR_FIELD_CONTROL || field == MACHINE_PSR_FIELD_FLAGS ||
       field == MACHINE_PSR_FIELD_BOTH)) {
    int immediate = (word & UINT32_C(0x02000000)) != UINT32_C(0);
    uint32_t scratch_carry = UINT32_C(0);
    machine_status status;
    if (!immediate && (word & UINT32_C(0xf)) == UINT32_C(15)) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    result = shifter_operand(instance, word, instruction_address, immediate,
                             &scratch_carry);
    status = (word & UINT32_C(0x00400000)) != 0U
                 ? write_spsr(instance, field, result)
                 : write_cpsr(instance, field, result);
    if (status != MACHINE_STATUS_OK) {
      return status;
    }
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  /* MRS Rd, SPSR. */
  if ((word & UINT32_C(0x0fff0fff)) == UINT32_C(0x014f0000)) {
    unsigned slot;
    destination = (unsigned)((word >> 12U) & UINT32_C(0xf));
    if (destination == 15U || !saved_status_slot(instance, &slot) ||
        !instance->spsr_written[slot]) {
      return MACHINE_STATUS_UNSUPPORTED;
    }
    instance->registers[destination] = instance->spsr[slot];
    instance->pc = next_pc;
    return MACHINE_STATUS_OK;
  }

  if ((word & UINT32_C(0x0ff00ff0)) == UINT32_C(0x01000090)) {
    return execute_swap(instance, word, instruction_address, tick, observer,
                        observer_context, out_stage);
  }

  if ((word & UINT32_C(0x0c000000)) == UINT32_C(0x00000000)) {
    return execute_data_processing(instance, word, instruction_address);
  }
  if ((word & UINT32_C(0x0c000000)) == UINT32_C(0x04000000)) {
    return execute_single_transfer(instance, word, instruction_address, tick,
                                   observer, observer_context, out_stage);
  }

  if ((word & UINT32_C(0x0e000000)) == UINT32_C(0x08000000)) {
    return execute_block_transfer(instance, word, instruction_address, tick,
                                  observer, observer_context, out_stage);
  }

  /* ARM branch with optional link. */
  if ((word & UINT32_C(0x0e000000)) == UINT32_C(0x0a000000)) {
    uint32_t immediate;
    int64_t signed_immediate;
    int64_t displacement;
    uint32_t branch_base;
    if ((word & UINT32_C(0x01000000)) != UINT32_C(0)) {
      instance->registers[14] = next_pc;
    }
    immediate = word & UINT32_C(0x00ffffff);
    signed_immediate = (int64_t)immediate;
    if ((immediate & UINT32_C(0x00800000)) != UINT32_C(0)) {
      signed_immediate -= INT64_C(0x01000000);
    }
    displacement = signed_immediate * INT64_C(4);
    branch_base = instruction_address + UINT32_C(8);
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
  instance->vram = (uint8_t *)calloc(MACHINE_VRAM_SIZE, (size_t)1);
  instance->frame = (uint32_t *)calloc(MACHINE_PIXEL_COUNT,
                                      sizeof(instance->frame[0]));
  if (instance->dram == NULL || instance->vram == NULL ||
      instance->frame == NULL) {
    (void)free(instance->dram);
    (void)free(instance->vram);
    (void)free(instance->frame);
    (void)free(instance);
    return MACHINE_STATUS_NO_MEMORY;
  }
  instance->mapping = MACHINE_MAPPING_LOW_ROM;
  reset_device_state(instance);
  *out_machine = instance;
  return MACHINE_STATUS_OK;
}

void machine_destroy(machine *instance) {
  if (instance == NULL) {
    return;
  }
  (void)free(instance->firmware);
  (void)free(instance->dram);
  (void)free(instance->vram);
  (void)free(instance->frame);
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
  if (bytes == NULL ||
      (length != MACHINE_ROM_SIZE && length != (size_t)MACHINE_FZ1_ROM_SIZE)) {
    return MACHINE_STATUS_INVALID;
  }
  copy = (uint8_t *)malloc(length);
  if (copy == NULL) {
    return MACHINE_STATUS_NO_MEMORY;
  }
  (void)memcpy(copy, bytes, length);
  (void)free(instance->firmware);
  instance->firmware = copy;
  instance->firmware_extent = (uint32_t)length;
  instance->loaded = 1;
  return machine_reset(instance);
}

machine_status machine_reset(machine *instance) {
  if (instance == NULL) {
    return MACHINE_STATUS_INVALID;
  }
  (void)memset(instance->registers, 0, sizeof(instance->registers));
  (void)memset(instance->dram, 0, MACHINE_DRAM_SIZE);
  (void)memset(instance->vram, 0, MACHINE_VRAM_SIZE);
  (void)memset(instance->frame, 0,
               MACHINE_PIXEL_COUNT * sizeof(instance->frame[0]));
  instance->pc = UINT32_C(0);
  instance->ticks = UINT64_C(0);
  instance->mapping = MACHINE_MAPPING_LOW_ROM;
  instance->terminal = 0;
  instance->terminal_stop.reason = MACHINE_STATUS_OK;
  instance->terminal_stop.stage = MACHINE_STAGE_NONE;
  instance->terminal_stop.tick = UINT64_C(0);
  instance->terminal_stop.cpu_address = UINT32_C(0);
  reset_device_state(instance);
  return MACHINE_STATUS_OK;
}

/* The emit helpers do not see the instance, so the mode is added here. No
   instruction changes mode before it emits an event, except an exception: that
   event is emitted after the switch, so its mode is the target (entry) or
   restored (return) mode and from_mode/to_mode are authoritative. */
typedef struct mode_tap {
  const machine *instance;
  machine_observer_fn observer;
  void *context;
} mode_tap;

static void tag_mode(void *context, const machine_event *event) {
  const mode_tap *tap = (const mode_tap *)context;
  machine_event tagged = *event;
  tagged.mode = tap->instance->cpsr_control & MACHINE_PSR_MODE;
  tap->observer(tap->context, &tagged);
}

/* A FIQ is deliverable only when a source bit is pending, unmasked in mask
   bank 0 (a set bit unmasks) and CPSR F is clear. The helper reads state only:
   entry does not acknowledge, so the pending word is never written here. */
static int fiq_deliverable(const machine *instance) {
  uint32_t pending = instance->clio_irq_pending & MACHINE_CLIO_FIQ_SOURCES;
  uint32_t unmasked = instance->clio_set_clear[0] & MACHINE_CLIO_FIQ_SOURCES;
  return (pending & unmasked) != UINT32_C(0) &&
         (instance->cpsr_control & MACHINE_PSR_FIQ_DISABLE) == UINT32_C(0);
}

machine_status machine_advance_observed(machine *instance, uint64_t budget,
                                       machine_observer_fn observer,
                                       void *observer_context,
                                       const machine_sinks *sinks,
                                       machine_stop *out_stop) {
  uint64_t used = UINT64_C(0);
  mode_tap tap;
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

  tap.instance = instance;
  tap.observer = observer;
  tap.context = observer_context;
  if (observer != NULL) {
    observer = tag_mode;
    observer_context = &tap;
  }

  while (used < budget) {
    uint32_t instruction_address;
    uint32_t instruction = UINT32_C(0);
    uint64_t tick = instance->ticks;
    machine_status status;
    machine_stage stage = MACHINE_STAGE_FETCH;
    /* The FIQ check runs once at the instruction boundary, before the next
       fetch. Entry consumes no tick; the vector fetch is the next tick. */
    if (fiq_deliverable(instance)) {
      enter_exception(instance, MACHINE_PSR_MODE_FIQ, UINT32_C(0x1c),
                      instance->pc + UINT32_C(4),
                      MACHINE_PSR_FIQ_DISABLE | MACHINE_PSR_IRQ_DISABLE,
                      MACHINE_EXCEPTION_FIQ, UINT32_C(0x1c), instance->ticks,
                      instance->pc, observer, observer_context);
    }
    instruction_address = instance->pc;
    status = read_word_at(instance, instruction_address, &instruction);
    emit_fetch(instance, observer, observer_context, tick, instruction_address,
               status == MACHINE_STATUS_OK ? instruction : UINT32_C(0),
               status == MACHINE_STATUS_OK ? MACHINE_BUS_OK
                                           : MACHINE_BUS_UNMAPPED);
    if (status != MACHINE_STATUS_OK) {
      status = MACHINE_STATUS_FETCH_UNMAPPED;
    } else {
      status = execute_instruction(instance, instruction, instruction_address,
                                   tick, observer, observer_context, &stage);
      /* Every PC write drops bits 1:0. */
      instance->pc &= ~UINT32_C(3);
    }
    instance->ticks += UINT64_C(1);
    used += UINT64_C(1);
    if (status != MACHINE_STATUS_OK) {
      set_terminal(instance, status, stage, tick, instruction_address);
      *out_stop = instance->terminal_stop;
      return status;
    }
    process_deadlines(instance, instance->ticks, sinks);
  }

  out_stop->reason = MACHINE_STATUS_BUDGET;
  out_stop->stage = MACHINE_STAGE_BUDGET;
  out_stop->tick = instance->ticks;
  out_stop->cpu_address = instance->pc;
  return MACHINE_STATUS_BUDGET;
}

machine_status machine_advance(machine *instance, uint64_t budget,
                               machine_observer_fn observer,
                               void *observer_context,
                               machine_stop *out_stop) {
  return machine_advance_observed(instance, budget, observer,
                                  observer_context, NULL, out_stop);
}

machine_status machine_set_logical_a(machine *instance, int pressed) {
  if (instance == NULL || (pressed != 0 && pressed != 1)) {
    return MACHINE_STATUS_INVALID;
  }
  instance->pending_a = pressed;
  return MACHINE_STATUS_OK;
}

machine_status machine_set_xbus_unit(machine *instance, uint8_t unit,
                                     int present) {
  if (instance == NULL || (present != 0 && present != 1)) {
    return MACHINE_STATUS_INVALID;
  }
  instance->xbus_presence[unit] = (int8_t)present;
  return MACHINE_STATUS_OK;
}

machine_status machine_attach_media(machine *instance,
                                    uint64_t cooked_byte_extent,
                                    machine_sector_provider_fn provider,
                                    void *context) {
  uint64_t sectors;
  if (instance == NULL || provider == NULL ||
      cooked_byte_extent == UINT64_C(0) ||
      cooked_byte_extent % (uint64_t)MACHINE_SECTOR_SIZE != UINT64_C(0) ||
      instance->sector_result == MACHINE_SECTOR_IN_FLIGHT) {
    return MACHINE_STATUS_INVALID;
  }
  sectors = cooked_byte_extent / (uint64_t)MACHINE_SECTOR_SIZE;
  if (sectors > UINT64_C(0x01000000)) {
    return MACHINE_STATUS_INVALID;
  }
  instance->media_extent = cooked_byte_extent;
  instance->sector_provider = provider;
  instance->sector_context = context;
  return MACHINE_STATUS_OK;
}

machine_sector_result machine_sector_status(const machine *instance) {
  return instance == NULL ? MACHINE_SECTOR_REJECTED : instance->sector_result;
}

machine_dsp_result machine_dsp_status(const machine *instance) {
  return instance == NULL ? MACHINE_DSP_INVALID : instance->dsp_result;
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

machine_video_result machine_video_status(const machine *instance) {
  return instance == NULL ? MACHINE_VIDEO_NONE : instance->video_status;
}

const char *machine_video_result_name(machine_video_result result) {
  static const char *const names[] = {
      "none",           "drawn",          "list-range",
      "word-count",     "control-bits",   "colour-selector",
      "control-code",   "entry-limit",    "current-load",
      "line-count",     "previous-buffer", "bitmap-alignment",
      "bitmap-range"};
  unsigned index = (unsigned)result;
  return index < sizeof(names) / sizeof(names[0]) ? names[index] : "unknown";
}

uint64_t machine_ticks(const machine *instance) {
  return instance == NULL ? UINT64_C(0) : instance->ticks;
}

uint32_t machine_raised_interrupts(const machine *instance) {
  return instance == NULL ? UINT32_C(0) : instance->clio_irq_raised;
}

uint64_t machine_inert_accesses(const machine *instance) {
  return instance == NULL ? UINT64_C(0) : instance->inert_accesses;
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
  case MACHINE_STATUS_DATA_ABORT:
    return "data-abort";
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
