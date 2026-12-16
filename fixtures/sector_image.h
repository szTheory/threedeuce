#ifndef THREEDUECE_SECTOR_IMAGE_H
#define THREEDUECE_SECTOR_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define SECTOR_IMAGE_SIZE ((size_t)524288)

typedef struct sector_fixture_word {
  size_t offset;
  uint32_t value;
} sector_fixture_word;

/* Original project-authored reset guest. It selects XBus device zero, writes
   the seven-byte LBA READ command before programming MADAM DMA, records the
   pre-completion CLIO state, then polls, reads RAM, records success and acks. */
static const sector_fixture_word sector_image_words[] = {
    /* Reset fetch and permanent-ROM entry. */
    {(size_t)0x000, UINT32_C(0xe59ff000)},
    {(size_t)0x004, UINT32_C(0xe1a00000)},
    {(size_t)0x008, UINT32_C(0x03000010)},
    {(size_t)0x010, UINT32_C(0xe3a00000)},
    {(size_t)0x014, UINT32_C(0xe5800000)},
    /* XBus select, MADAM DMA, CLIO status/ack and guest RAM pointers. */
    {(size_t)0x018, UINT32_C(0xe59f40a8)},
    {(size_t)0x01c, UINT32_C(0xe59f50a8)},
    {(size_t)0x020, UINT32_C(0xe59f60a8)},
    {(size_t)0x024, UINT32_C(0xe59f70a8)},
    {(size_t)0x028, UINT32_C(0xe59f80a8)},
    {(size_t)0x02c, UINT32_C(0xe59f90a8)},
    {(size_t)0x030, UINT32_C(0xe3a0aa02)},
    {(size_t)0x034, UINT32_C(0xe59fb0a4)},
    {(size_t)0x038, UINT32_C(0xe59fc0a4)},
    /* Independent destination, leading and trailing guest sentinels. */
    {(size_t)0x03c, UINT32_C(0xe58bc000)},
    {(size_t)0x040, UINT32_C(0xe3a0bb0a)},
    {(size_t)0x044, UINT32_C(0xe58bc000)},
    {(size_t)0x048, UINT32_C(0xe3a0005a)},
    {(size_t)0x04c, UINT32_C(0xe58a0000)},
    /* Select device zero, then send 10 00 00 01 01 00 01. */
    {(size_t)0x050, UINT32_C(0xe3a00000)},
    {(size_t)0x054, UINT32_C(0xe5c40000)},
    {(size_t)0x058, UINT32_C(0xe3a00010)},
    {(size_t)0x05c, UINT32_C(0xe5c70000)},
    {(size_t)0x060, UINT32_C(0xe3a00000)},
    {(size_t)0x064, UINT32_C(0xe5c70001)},
    {(size_t)0x068, UINT32_C(0xe5c70002)},
    {(size_t)0x06c, UINT32_C(0xe3a00001)},
    {(size_t)0x070, UINT32_C(0xe5c70003)},
    {(size_t)0x074, UINT32_C(0xe3a00001)},
    {(size_t)0x078, UINT32_C(0xe5c70004)},
    {(size_t)0x07c, UINT32_C(0xe3a00000)},
    {(size_t)0x080, UINT32_C(0xe5c70005)},
    {(size_t)0x084, UINT32_C(0xe3a00001)},
    {(size_t)0x088, UINT32_C(0xe5c70006)},
    /* Program one aligned cooked-sector DMA after command admission. */
    {(size_t)0x08c, UINT32_C(0xe3a00a02)},
    {(size_t)0x090, UINT32_C(0xe5850000)},
    {(size_t)0x094, UINT32_C(0xe3a00b02)},
    {(size_t)0x098, UINT32_C(0xe5860000)},
    /* Record an early poll, then read and acknowledge only real completion. */
    {(size_t)0x09c, UINT32_C(0xe3a0bb06)},
    {(size_t)0x0a0, UINT32_C(0xe5980000)},
    {(size_t)0x0a4, UINT32_C(0xe58b0000)},
    {(size_t)0x0a8, UINT32_C(0xe5980000)},
    {(size_t)0x0ac, UINT32_C(0xe3500000)},
    {(size_t)0x0b0, UINT32_C(0x0afffffc)},
    {(size_t)0x0b4, UINT32_C(0xe59a1000)},
    {(size_t)0x0b8, UINT32_C(0xe58b1004)},
    {(size_t)0x0bc, UINT32_C(0xe3a00202)},
    {(size_t)0x0c0, UINT32_C(0xe5890000)},
    {(size_t)0x0c4, UINT32_C(0xeafffffe)},
    /* Original big-endian address and data literals. */
    {(size_t)0x0c8, UINT32_C(0x03400500)},
    {(size_t)0x0cc, UINT32_C(0x03300540)},
    {(size_t)0x0d0, UINT32_C(0x03300544)},
    {(size_t)0x0d4, UINT32_C(0x03400580)},
    {(size_t)0x0d8, UINT32_C(0x03400040)},
    {(size_t)0x0dc, UINT32_C(0x03400044)},
    {(size_t)0x0e0, UINT32_C(0x00001ffc)},
    {(size_t)0x0e4, UINT32_C(0xdeadbeef)},
    /* Negative-control path: after a test redirects the terminal branch, the
       guest reselects and resends a command without programming fresh DMA. */
    {(size_t)0x200, UINT32_C(0xe3a00000)},
    {(size_t)0x204, UINT32_C(0xe5c40000)},
    {(size_t)0x208, UINT32_C(0xe3a00010)},
    {(size_t)0x20c, UINT32_C(0xe5c70000)},
    {(size_t)0x210, UINT32_C(0xe3a00000)},
    {(size_t)0x214, UINT32_C(0xe5c70001)},
    {(size_t)0x218, UINT32_C(0xe5c70002)},
    {(size_t)0x21c, UINT32_C(0xe3a00001)},
    {(size_t)0x220, UINT32_C(0xe5c70003)},
    {(size_t)0x224, UINT32_C(0xe3a00001)},
    {(size_t)0x228, UINT32_C(0xe5c70004)},
    {(size_t)0x22c, UINT32_C(0xe3a00000)},
    {(size_t)0x230, UINT32_C(0xe5c70005)},
    {(size_t)0x234, UINT32_C(0xe3a00001)},
    {(size_t)0x238, UINT32_C(0xe5c70006)},
    {(size_t)0x23c, UINT32_C(0xe5980000)},
    {(size_t)0x240, UINT32_C(0xe3500000)},
    {(size_t)0x244, UINT32_C(0x0afffffc)},
};

static void sector_image_build(uint8_t *out_bytes, size_t capacity) {
  size_t index;
  if (out_bytes == NULL || capacity < SECTOR_IMAGE_SIZE) {
    return;
  }
  (void)memset(out_bytes, 0, SECTOR_IMAGE_SIZE);
  for (index = 0U;
       index < sizeof(sector_image_words) / sizeof(sector_image_words[0]);
       index += (size_t)1) {
    size_t offset = sector_image_words[index].offset;
    uint32_t value = sector_image_words[index].value;
    out_bytes[offset] = (uint8_t)(value >> 24U);
    out_bytes[offset + (size_t)1] = (uint8_t)(value >> 16U);
    out_bytes[offset + (size_t)2] = (uint8_t)(value >> 8U);
    out_bytes[offset + (size_t)3] = (uint8_t)value;
  }
}

#endif
