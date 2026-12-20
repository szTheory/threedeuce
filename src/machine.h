#ifndef THREEDUECE_MACHINE_H
#define THREEDUECE_MACHINE_H

#include <stddef.h>
#include <stdint.h>

#define MACHINE_ROM_SIZE ((size_t)524288) /* Authored fixture extent. */
#define MACHINE_FZ1_ROM_SIZE UINT32_C(1048576)
#define MACHINE_DRAM_SIZE ((size_t)2097152)
#define MACHINE_VRAM_SIZE ((size_t)1048576)
#define MACHINE_ROM_BASE UINT32_C(0x03000000)
#define MACHINE_VRAM_BASE UINT32_C(0x00200000)
#define MACHINE_FRAME_WIDTH UINT32_C(320)
#define MACHINE_FRAME_HEIGHT UINT32_C(240)
#define MACHINE_AUDIO_RATE UINT32_C(44100)
#define MACHINE_SECTOR_SIZE ((size_t)2048)
/* The expansion bus control register and its CPU-has-XBus bit, from the public
   1994 Portfolio OS header. The bit-7 value is an assumption from that public
   header, not measured hardware. */
#define MACHINE_XBUS_CONTROL UINT32_C(0x03400400)
#define MACHINE_XBUS_CPUHASXBUS UINT32_C(0x00000080)
/* The expansion bus select, poll and command windows, sixteen words each.
   MACHINE_XBUS_END is the first word after the command window. */
#define MACHINE_XBUS_SELECT UINT32_C(0x03400500)
#define MACHINE_XBUS_POLL UINT32_C(0x03400540)
#define MACHINE_XBUS_COMMAND UINT32_C(0x03400580)
#define MACHINE_XBUS_END UINT32_C(0x034005c0)

typedef struct machine machine;

typedef enum machine_status {
  MACHINE_STATUS_OK = 0,
  MACHINE_STATUS_ABSENT,
  MACHINE_STATUS_INVALID,
  MACHINE_STATUS_NO_MEMORY,
  MACHINE_STATUS_UNLOADED,
  MACHINE_STATUS_UNSUPPORTED,
  MACHINE_STATUS_FETCH_UNMAPPED,
  MACHINE_STATUS_DATA_UNMAPPED,
  MACHINE_STATUS_DATA_UNALIGNED,
  MACHINE_STATUS_READ_ONLY,
  MACHINE_STATUS_BUDGET,
  MACHINE_STATUS_CLOCK_OVERFLOW,
  MACHINE_STATUS_DATA_ABORT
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
  MACHINE_EVENT_WRITE,
  MACHINE_EVENT_EXCEPTION
} machine_event_kind;

/* The exception an event reports. NONE on every non-exception event. RETURN
   marks the SUBS pc, lr, #imm return; MOVS pc, lr and LDM ... ^ keep their
   fetch-keyed lines and emit no return event. */
typedef enum machine_exception_kind {
  MACHINE_EXCEPTION_NONE = 0,
  MACHINE_EXCEPTION_SWI,
  MACHINE_EXCEPTION_DATA_ABORT,
  MACHINE_EXCEPTION_FIQ,
  MACHINE_EXCEPTION_RETURN
} machine_exception_kind;

typedef enum machine_bus_status {
  MACHINE_BUS_OK = 0,
  MACHINE_BUS_UNMAPPED,
  MACHINE_BUS_UNALIGNED,
  MACHINE_BUS_READ_ONLY,
  MACHINE_BUS_ABORT
} machine_bus_status;

/* The width of a refused data access. */
typedef enum machine_access {
  MACHINE_ACCESS_NONE = 0,
  MACHINE_ACCESS_WORD,
  MACHINE_ACCESS_BYTE,
  MACHINE_ACCESS_BLOCK
} machine_access;

typedef struct machine_event {
  machine_event_kind kind;
  uint64_t tick;
  uint32_t instruction_address;
  uint32_t address;
  uint32_t value;
  machine_bus_status bus_status;
  machine_mapping mapping_before;
  machine_mapping mapping_after;
  /* Nonzero on a successful fetch whose word came from DRAM. Zero on every
     other fetch and on all other events. */
  int fetch_from_dram;
  /* Set only on a refused data read or write. */
  machine_access access;
  /* The processor mode, CPSR bits 4:0, when the event was emitted. */
  uint32_t mode;
  /* Set only on an exception event. NONE on every other event. */
  machine_exception_kind exception;
  /* The mode the exception was taken from and the mode it entered (entry) or
     restored (return). Zero on every other event. */
  uint32_t from_mode;
  uint32_t to_mode;
  /* The exception vector; zero for a return. */
  uint32_t vector;
  /* The link address saved on entry, or the return target on return. */
  uint32_t saved_address;
} machine_event;

typedef void (*machine_observer_fn)(void *context,
                                    const machine_event *event);

/* Pixels are opaque 0xFFRRGGBB values. The frame pointer is valid only for
   the duration of the synchronous callback and is reused by this instance.
   Stride is measured in pixels. The callback must not re-enter the machine. */
typedef void (*machine_frame_fn)(void *context, uint64_t tick,
                                 const uint32_t *pixels, uint32_t width,
                                 uint32_t height, size_t stride_pixels);
/* One signed 16-bit left/right sample pair at the fixed 44.1 kHz guest rate.
   The callback is synchronous and must not re-enter the machine. */
typedef void (*machine_pcm_fn)(void *context, uint64_t tick, int16_t left,
                               int16_t right, uint32_t sample_rate);

typedef struct machine_sinks {
  machine_frame_fn frame;
  machine_pcm_fn pcm;
  void *context;
} machine_sinks;

typedef int (*machine_sector_provider_fn)(void *context, uint32_t lba,
                                          uint8_t *scratch,
                                          size_t capacity,
                                          size_t *out_actual);

typedef enum machine_sector_result {
  MACHINE_SECTOR_IDLE = 0,
  MACHINE_SECTOR_INCOMPLETE,
  MACHINE_SECTOR_REJECTED,
  MACHINE_SECTOR_IN_FLIGHT,
  MACHINE_SECTOR_COMPLETE,
  MACHINE_SECTOR_MEDIA_REFUSED,
  MACHINE_SECTOR_PROVIDER_FAILED,
  MACHINE_SECTOR_DMA_REJECTED
} machine_sector_result;

typedef enum machine_dsp_result {
  MACHINE_DSP_UNARMED = 0,
  MACHINE_DSP_SILENT,
  MACHINE_DSP_OUTPUT,
  MACHINE_DSP_INVALID
} machine_dsp_result;

/* What the last field's display list walk found. NONE means no field yet. */
typedef enum machine_video_result {
  MACHINE_VIDEO_NONE = 0,
  MACHINE_VIDEO_DRAWN,
  MACHINE_VIDEO_LIST_RANGE,
  MACHINE_VIDEO_WORD_COUNT,
  MACHINE_VIDEO_CONTROL_BITS,
  MACHINE_VIDEO_COLOUR_SELECTOR,
  MACHINE_VIDEO_CONTROL_CODE,
  MACHINE_VIDEO_ENTRY_LIMIT,
  MACHINE_VIDEO_CURRENT_LOAD,
  MACHINE_VIDEO_LINE_COUNT,
  MACHINE_VIDEO_PREVIOUS_BUFFER,
  MACHINE_VIDEO_BITMAP_ALIGNMENT,
  MACHINE_VIDEO_BITMAP_RANGE
} machine_video_result;

typedef struct machine_stop {
  machine_status reason;
  machine_stage stage;
  uint64_t tick;
  uint32_t cpu_address;
} machine_stop;

machine_status machine_create(machine **out_machine);
void machine_destroy(machine *instance);

/* Admission accepts exactly 512 KiB for the authored profile or 1 MiB
   for the full FZ-1 ROM map. A successful load owns a copy and starts a
   cold-reset session. Failed loads preserve the active session.
   NULL plus zero length means absent firmware. */
machine_status machine_load_firmware(machine *instance, const uint8_t *bytes,
                                     size_t length);
machine_status machine_reset(machine *instance);

/* One tick is one attempted instruction, including failed fetch/decode/data
   attempts. Observer callbacks are synchronous, bounded by guest work, and
   must not re-enter this instance. Budget exhaustion is resumable. Every guest
   fault is sticky until reset or a successful firmware load, except the poll
   read of a selected absent expansion unit: that raises a data abort and the
   run continues in the abort handler. Exception entry consumes no extra tick;
   the vector fetch is the next tick. A fetch from that poll window is still a
   terminal fetch stop, not an exception. */
machine_status machine_advance(machine *instance, uint64_t budget,
                               machine_observer_fn observer,
                               void *observer_context,
                               machine_stop *out_stop);

/* Same guest work and stop semantics as machine_advance, with optional
   synchronous frame and PCM sinks. A/V output is derived only from guest
   state. Device work advances on successful instruction boundaries. */
machine_status machine_advance_observed(machine *instance, uint64_t budget,
                                        machine_observer_fn observer,
                                        void *observer_context,
                                        const machine_sinks *sinks,
                                        machine_stop *out_stop);

/* Replaces pending logical A state; the Player Bus packet changes only at a
   subsequent field latch. */
machine_status machine_set_logical_a(machine *instance, int pressed);

/* Overrides the fitted expansion-unit map for one unit. `present` must be 0 or
   1. The map is a labelled assumption: unit 0, 0x0F and 0x8F are fitted and
   every other unit is absent; 0xFF (no selection) reads as present and idle. */
machine_status machine_set_xbus_unit(machine *instance, uint8_t unit,
                                     int present);

/* Provider context and callback code remain caller-owned and must stay valid
   while attached. The provider is synchronous, non-reentrant, and may not
   retain the private scratch span. Invalid attachment preserves prior media. */
machine_status machine_attach_media(machine *instance,
                                    uint64_t cooked_byte_extent,
                                    machine_sector_provider_fn provider,
                                    void *context);
machine_sector_result machine_sector_status(const machine *instance);
machine_dsp_result machine_dsp_status(const machine *instance);
machine_video_result machine_video_status(const machine *instance);
const char *machine_video_result_name(machine_video_result result);

machine_status machine_read_register(const machine *instance,
                                     unsigned register_index,
                                     uint32_t *out_value);
machine_status machine_inspect_word(const machine *instance, uint32_t address,
                                    uint32_t *out_value);
uint64_t machine_ticks(const machine *instance);
/* Writes the model accepted and dropped since the last reset. 0 for a null
   instance. */
uint64_t machine_inert_accesses(const machine *instance);
/* Every CLIO pending bit raised since the last reset, kept after the guest
   clears it. Raised is not delivered. 0 for a null instance. */
uint32_t machine_raised_interrupts(const machine *instance);
machine_mapping machine_current_mapping(const machine *instance);

const char *machine_status_name(machine_status status);
const char *machine_stage_name(machine_stage stage);

#endif
