#ifndef THREEDUECE_STOCK_IMAGE_H
#define THREEDUECE_STOCK_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Original project-authored 1 MiB guest. It builds a three-entry display list
   with a colour table over a line-pair bitmap. Every address, colour and pixel
   is this project's own; only the control bit meanings are public. */
#define STOCK_IMAGE_SIZE ((size_t)1048576)

#define STOCK_ENTRY_FIRST UINT32_C(0x00250000)
#define STOCK_ENTRY_PICTURE UINT32_C(0x00250100)
#define STOCK_ENTRY_LAST UINT32_C(0x00250200)
#define STOCK_BITMAP UINT32_C(0x00260000)

/* Control word fields. */
#define STOCK_WORDS(count) ((uint32_t)(count) << 9U)
#define STOCK_LOAD_PREVIOUS UINT32_C(0x00008000)
#define STOCK_LOAD_CURRENT UINT32_C(0x00010000)
#define STOCK_LOADS (STOCK_LOAD_CURRENT | STOCK_LOAD_PREVIOUS)
#define STOCK_VIDEO_DMA UINT32_C(0x00200000)

#define STOCK_PICTURE_CONTROL \
  (STOCK_VIDEO_DMA | STOCK_LOADS | STOCK_WORDS(33) | UINT32_C(240))

/* The first delay leaves three fields drawn before the guest ends. */
#define STOCK_DEFAULT_DELAY UINT32_C(360000)

#define STOCK_CODE_LITERALS ((size_t)0x200)
#define STOCK_CODE_TABLE ((size_t)0x1000)
#define STOCK_BASE_WORDS ((size_t)51)

typedef struct stock_image_word {
  uint32_t address;
  uint32_t value;
} stock_image_word;

typedef struct stock_image_options {
  /* VRAM words written after the base table, in order. */
  const stock_image_word *overrides;
  size_t override_count;
  uint32_t list_start;
  /* Delay loop passes before and after the late write; 0 skips the loop. */
  uint32_t first_delay;
  uint32_t second_delay;
  /* One word written between the delays; address 0 writes none. */
  uint32_t late_address;
  uint32_t late_value;
  /* Nonzero ends in an unmapped store, zero in a branch to itself. */
  int end_in_stop;
} stock_image_options;

static inline stock_image_options stock_image_default_options(void) {
  stock_image_options options;
  (void)memset(&options, 0, sizeof(options));
  options.list_start = STOCK_ENTRY_FIRST;
  options.first_delay = STOCK_DEFAULT_DELAY;
  options.end_in_stop = 1;
  return options;
}

static inline void stock_image_put(uint8_t *bytes, size_t offset,
                                   uint32_t value) {
  bytes[offset] = (uint8_t)(value >> 24U);
  bytes[offset + (size_t)1] = (uint8_t)(value >> 16U);
  bytes[offset + (size_t)2] = (uint8_t)(value >> 8U);
  bytes[offset + (size_t)3] = (uint8_t)value;
}

static inline void stock_image_emit(uint8_t *bytes, size_t *pc,
                                    uint32_t word) {
  stock_image_put(bytes, *pc, word);
  *pc += (size_t)4;
}

/* LDR rd,[pc,#offset] with the value placed in the literal pool. */
static inline void stock_image_load(uint8_t *bytes, size_t *pc, size_t *literal,
                                    unsigned rd, uint32_t value) {
  stock_image_put(bytes, *literal, value);
  stock_image_emit(bytes, pc,
                   UINT32_C(0xe59f0000) | ((uint32_t)rd << 12U) |
                       (uint32_t)(*literal - (*pc + (size_t)8)));
  *literal += (size_t)4;
}

static inline void stock_image_delay(uint8_t *bytes, size_t *pc,
                                     size_t *literal, uint32_t passes) {
  if (passes != UINT32_C(0)) {
    stock_image_load(bytes, pc, literal, 5U, passes);
    stock_image_emit(bytes, pc, UINT32_C(0xe2555001)); /* SUBS r5,r5,#1 */
    stock_image_emit(bytes, pc, UINT32_C(0x1afffffd)); /* BNE back */
  }
}

static inline void stock_image_table(uint8_t *bytes, size_t *at,
                                     uint32_t address, uint32_t value) {
  stock_image_put(bytes, *at, address);
  stock_image_put(bytes, *at + (size_t)4, value);
  *at += (size_t)8;
}

static inline void stock_image_header(uint8_t *bytes, size_t *at,
                                      uint32_t entry, uint32_t control,
                                      uint32_t next) {
  stock_image_table(bytes, at, entry, control);
  stock_image_table(bytes, at, entry + UINT32_C(4), STOCK_BITMAP);
  stock_image_table(bytes, at, entry + UINT32_C(8), STOCK_BITMAP);
  stock_image_table(bytes, at, entry + UINT32_C(12), next);
}

static inline uint32_t stock_image_colour(uint32_t index) {
  uint32_t red = UINT32_C(16) + UINT32_C(7) * index;
  uint32_t green = UINT32_C(255) - UINT32_C(5) * index;
  uint32_t blue = (UINT32_C(3) + UINT32_C(11) * index) & UINT32_C(255);
  return (index << 24U) | (red << 16U) | (green << 8U) | blue;
}

static inline uint32_t stock_image_pixel(uint32_t red, uint32_t green,
                                         uint32_t blue) {
  return (red << 10U) | (green << 5U) | blue;
}

static inline void stock_image_build(uint8_t *out_bytes, size_t capacity,
                                     const stock_image_options *options) {
  size_t pc = (size_t)0x10;
  size_t literal = STOCK_CODE_LITERALS;
  size_t at = STOCK_CODE_TABLE;
  size_t index;
  uint32_t colour;
  if (out_bytes == NULL || options == NULL || capacity < STOCK_IMAGE_SIZE ||
      options->override_count >
          (STOCK_IMAGE_SIZE - STOCK_CODE_TABLE) / (size_t)8 -
              STOCK_BASE_WORDS) {
    return;
  }
  (void)memset(out_bytes, 0, STOCK_IMAGE_SIZE);

  /* Entry 1: eight lines without video DMA. */
  stock_image_header(out_bytes, &at, STOCK_ENTRY_FIRST,
                     STOCK_LOADS | STOCK_WORDS(1) | UINT32_C(8),
                     STOCK_ENTRY_PICTURE);
  stock_image_table(out_bytes, &at, STOCK_ENTRY_FIRST + UINT32_C(16),
                    UINT32_C(0xc0000000));
  /* Entry 2: the picture, 32 colour words and a background-class word. */
  stock_image_header(out_bytes, &at, STOCK_ENTRY_PICTURE, STOCK_PICTURE_CONTROL,
                     STOCK_ENTRY_LAST);
  for (colour = UINT32_C(0); colour < UINT32_C(32); colour += UINT32_C(1)) {
    stock_image_table(out_bytes, &at,
                      STOCK_ENTRY_PICTURE + UINT32_C(16) +
                          colour * UINT32_C(4),
                      stock_image_colour(colour));
  }
  stock_image_table(out_bytes, &at, STOCK_ENTRY_PICTURE + UINT32_C(144),
                    UINT32_C(0xe0102030));
  /* Entry 3: no lines, linked back to the start. */
  stock_image_header(out_bytes, &at, STOCK_ENTRY_LAST,
                     STOCK_LOADS | STOCK_WORDS(1), STOCK_ENTRY_FIRST);
  stock_image_table(out_bytes, &at, STOCK_ENTRY_LAST + UINT32_C(16),
                    UINT32_C(0xc0000000));
  /* Line pairs: an even line is the upper halfword, the odd line below it the
     lower one, and two lines share one 1280-byte row. */
  stock_image_table(out_bytes, &at, STOCK_BITMAP,
                    (stock_image_pixel(1U, 2U, 3U) << 16U) |
                        stock_image_pixel(7U, 8U, 9U));
  stock_image_table(out_bytes, &at, STOCK_BITMAP + UINT32_C(4),
                    stock_image_pixel(4U, 5U, 6U) << 16U);
  stock_image_table(out_bytes, &at, STOCK_BITMAP + UINT32_C(1280),
                    stock_image_pixel(10U, 11U, 12U) << 16U);
  stock_image_table(out_bytes, &at, STOCK_BITMAP + UINT32_C(153596),
                    stock_image_pixel(31U, 30U, 29U));
  for (index = (size_t)0; index < options->override_count;
       index += (size_t)1) {
    stock_image_table(out_bytes, &at, options->overrides[index].address,
                      options->overrides[index].value);
  }

  /* Reset: LDR pc,[pc] to the permanent ROM entry, then select DRAM. */
  stock_image_put(out_bytes, (size_t)0x000, UINT32_C(0xe59ff000));
  stock_image_put(out_bytes, (size_t)0x004, UINT32_C(0xe1a00000));
  stock_image_put(out_bytes, (size_t)0x008, UINT32_C(0x03000010));
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe3a00000)); /* MOV r0,#0 */
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe5800000)); /* STR r0,[r0] */
  /* Copy the address and word pairs from ROM. */
  stock_image_load(out_bytes, &pc, &literal, 1U,
                   UINT32_C(0x03000000) + (uint32_t)STOCK_CODE_TABLE);
  stock_image_load(out_bytes, &pc, &literal, 2U,
                   (uint32_t)(STOCK_BASE_WORDS + options->override_count));
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe4913004)); /* LDR r3,[r1],#4 */
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe4914004)); /* LDR r4,[r1],#4 */
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe5834000)); /* STR r4,[r3] */
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe2522001)); /* SUBS r2,r2,#1 */
  stock_image_emit(out_bytes, &pc, UINT32_C(0x1afffffa)); /* BNE copy */
  stock_image_load(out_bytes, &pc, &literal, 3U, UINT32_C(0x03300580));
  stock_image_load(out_bytes, &pc, &literal, 4U, options->list_start);
  stock_image_emit(out_bytes, &pc, UINT32_C(0xe5834000)); /* STR r4,[r3] */
  stock_image_delay(out_bytes, &pc, &literal, options->first_delay);
  if (options->late_address != UINT32_C(0)) {
    stock_image_load(out_bytes, &pc, &literal, 6U, options->late_address);
    stock_image_load(out_bytes, &pc, &literal, 7U, options->late_value);
    stock_image_emit(out_bytes, &pc, UINT32_C(0xe5867000)); /* STR r7,[r6] */
  }
  stock_image_delay(out_bytes, &pc, &literal, options->second_delay);
  if (options->end_in_stop != 0) {
    stock_image_load(out_bytes, &pc, &literal, 6U, UINT32_C(0x40000000));
    stock_image_emit(out_bytes, &pc, UINT32_C(0xe5860000)); /* STR r0,[r6] */
  } else {
    stock_image_emit(out_bytes, &pc, UINT32_C(0xeafffffe)); /* B . */
  }
}

#endif
