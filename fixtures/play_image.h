#ifndef THREEDUECE_PLAY_IMAGE_H
#define THREEDUECE_PLAY_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PLAY_IMAGE_SIZE ((size_t)524288)

typedef struct play_fixture_word {
  size_t offset;
  uint32_t value;
} play_fixture_word;

/* Original project-authored ARM guest, represented as big-endian instruction
   and literal words. The sparse image is zero-filled and portable C generates
   every byte; no assembled binary is required to build or export it. */
static const play_fixture_word play_image_words[] = {
    /* Reset: LDR pc,[pc] -> permanent ROM entry, then the 0x03000010 literal. */
    {(size_t)0x000, UINT32_C(0xe59ff000)},
    {(size_t)0x004, UINT32_C(0xe1a00000)},
    {(size_t)0x008, UINT32_C(0x03000010)},
    /* Enter permanent ROM, clear r0, and select DRAM with the tick-2 store. */
    {(size_t)0x010, UINT32_C(0xe3a00000)},
    {(size_t)0x014, UINT32_C(0xe5800000)},
    {(size_t)0x018, UINT32_C(0xe59f4154)},
    {(size_t)0x01c, UINT32_C(0xe59f5154)},
    {(size_t)0x020, UINT32_C(0xe59f6154)},
    {(size_t)0x024, UINT32_C(0xe3a07602)},
    {(size_t)0x028, UINT32_C(0xe59f8150)},
    {(size_t)0x02c, UINT32_C(0xe59f9150)},
    {(size_t)0x030, UINT32_C(0xe59fa150)},
    {(size_t)0x034, UINT32_C(0xe59fb150)},
    {(size_t)0x038, UINT32_C(0xe59fc150)},
    {(size_t)0x03c, UINT32_C(0xe59f1150)},
    /* One guest VDL entry, 320x240 scanout base, and absolute link. */
    {(size_t)0x040, UINT32_C(0xe5871000)},
    {(size_t)0x044, UINT32_C(0xe5878004)},
    {(size_t)0x048, UINT32_C(0xe5878008)},
    {(size_t)0x04c, UINT32_C(0xe587700c)},
    {(size_t)0x050, UINT32_C(0xe3a01103)},
    {(size_t)0x054, UINT32_C(0xe5871010)},
    {(size_t)0x058, UINT32_C(0xe5867000)},
    /* Guest DSP program: right channel first, then left, then SLEEP. */
    {(size_t)0x05c, UINT32_C(0xe59f1134)},
    {(size_t)0x060, UINT32_C(0xe5891000)},
    {(size_t)0x064, UINT32_C(0xe59f1130)},
    {(size_t)0x068, UINT32_C(0xe5891004)},
    {(size_t)0x06c, UINT32_C(0xe59f112c)},
    {(size_t)0x070, UINT32_C(0xe5891008)},
    {(size_t)0x074, UINT32_C(0xe3a01000)},
    {(size_t)0x078, UINT32_C(0xe58a1000)},
    {(size_t)0x07c, UINT32_C(0xe58b1000)},
    /* Retained guest canary directly after the four-byte packet. */
    {(size_t)0x080, UINT32_C(0xe3a02a01)},
    {(size_t)0x084, UINT32_C(0xe3a0105a)},
    {(size_t)0x088, UINT32_C(0xe5821004)},
    /* Initial 32-pixel blue startup marker: the upper halfword of each word is
       the even line of a line pair, so only line 0 is written. */
    {(size_t)0x08c, UINT32_C(0xe59f80ec)},
    {(size_t)0x090, UINT32_C(0xe59f210c)},
    {(size_t)0x094, UINT32_C(0xe3a03010)},
    {(size_t)0x098, UINT32_C(0xe4882004)},
    {(size_t)0x09c, UINT32_C(0xe4882004)},
    {(size_t)0x0a0, UINT32_C(0xe2533001)},
    {(size_t)0x0a4, UINT32_C(0x1afffffb)},
    /* Poll the field-latched four-byte pad packet and count a bounded cue. */
    {(size_t)0x0a8, UINT32_C(0xe3a01a01)},
    {(size_t)0x0ac, UINT32_C(0xe5841000)},
    {(size_t)0x0b0, UINT32_C(0xe3a01004)},
    {(size_t)0x0b4, UINT32_C(0xe5851000)},
    {(size_t)0x0b8, UINT32_C(0xe3a02a01)},
    {(size_t)0x0bc, UINT32_C(0xe5920000)},
    {(size_t)0x0c0, UINT32_C(0xe3100401)},
    {(size_t)0x0c4, UINT32_C(0x0a00001c)},
    {(size_t)0x0c8, UINT32_C(0xe28dd001)},
    {(size_t)0x0cc, UINT32_C(0xe35d0a02)},
    {(size_t)0x0d0, UINT32_C(0x8a00000c)},
    {(size_t)0x0d4, UINT32_C(0xe59c2000)},
    {(size_t)0x0d8, UINT32_C(0xe3120020)},
    {(size_t)0x0dc, UINT32_C(0x1a000004)},
    /* Negative polarity cue: -4096 left, +2048 right. */
    {(size_t)0x0e0, UINT32_C(0xe59f20c0)},
    {(size_t)0x0e4, UINT32_C(0xe58a2000)},
    {(size_t)0x0e8, UINT32_C(0xe3a02b02)},
    {(size_t)0x0ec, UINT32_C(0xe58b2000)},
    {(size_t)0x0f0, UINT32_C(0xea000007)},
    /* Positive polarity cue: +4096 left, -2048 right. */
    {(size_t)0x0f4, UINT32_C(0xe3a02a01)},
    {(size_t)0x0f8, UINT32_C(0xe58a2000)},
    {(size_t)0x0fc, UINT32_C(0xe59f20a8)},
    {(size_t)0x100, UINT32_C(0xe58b2000)},
    {(size_t)0x104, UINT32_C(0xea000002)},
    /* The cue expires while A remains held; the red marker remains. */
    {(size_t)0x108, UINT32_C(0xe3a02000)},
    {(size_t)0x10c, UINT32_C(0xe58a2000)},
    {(size_t)0x110, UINT32_C(0xe58b2000)},
    /* Red guest marker is written only after the packet was read. */
    {(size_t)0x114, UINT32_C(0xe59f8064)},
    {(size_t)0x118, UINT32_C(0xe59f2090)},
    {(size_t)0x11c, UINT32_C(0xe3a03010)},
    {(size_t)0x120, UINT32_C(0xe4882004)},
    {(size_t)0x124, UINT32_C(0xe4882004)},
    {(size_t)0x128, UINT32_C(0xe2533001)},
    {(size_t)0x12c, UINT32_C(0x1afffffb)},
    {(size_t)0x130, UINT32_C(0xe3a02c11)},
    {(size_t)0x134, UINT32_C(0xe5820000)},
    {(size_t)0x138, UINT32_C(0xeaffffda)},
    /* Idle/release clears coefficients and restores the blue marker. */
    {(size_t)0x13c, UINT32_C(0xe3a0d000)},
    {(size_t)0x140, UINT32_C(0xe3a02000)},
    {(size_t)0x144, UINT32_C(0xe58a2000)},
    {(size_t)0x148, UINT32_C(0xe58b2000)},
    {(size_t)0x14c, UINT32_C(0xe59f802c)},
    {(size_t)0x150, UINT32_C(0xe59f204c)},
    {(size_t)0x154, UINT32_C(0xe3a03010)},
    {(size_t)0x158, UINT32_C(0xe4882004)},
    {(size_t)0x15c, UINT32_C(0xe4882004)},
    {(size_t)0x160, UINT32_C(0xe2533001)},
    {(size_t)0x164, UINT32_C(0x1afffffb)},
    {(size_t)0x168, UINT32_C(0xe3a02c11)},
    {(size_t)0x16c, UINT32_C(0xe5820000)},
    {(size_t)0x170, UINT32_C(0xeaffffcc)},
    /* Original, portable big-endian literal pool. */
    {(size_t)0x174, UINT32_C(0x03300570)},
    {(size_t)0x178, UINT32_C(0x03300574)},
    {(size_t)0x17c, UINT32_C(0x03300580)},
    {(size_t)0x180, UINT32_C(0x00201000)},
    {(size_t)0x184, UINT32_C(0x03301800)},
    {(size_t)0x188, UINT32_C(0x03301c88)},
    {(size_t)0x18c, UINT32_C(0x03301c8c)},
    {(size_t)0x190, UINT32_C(0x03301c04)},
    {(size_t)0x194, UINT32_C(0x002182f0)},
    {(size_t)0x198, UINT32_C(0x9bff8023)},
    {(size_t)0x19c, UINT32_C(0x9bfe8022)},
    {(size_t)0x1a0, UINT32_C(0x81c00000)},
    {(size_t)0x1a4, UINT32_C(0x001f0000)},
    {(size_t)0x1a8, UINT32_C(0xfffff000)},
    {(size_t)0x1ac, UINT32_C(0xfffff800)},
    {(size_t)0x1b0, UINT32_C(0x7c000000)},
};

static void play_image_build(uint8_t *out_bytes, size_t capacity) {
  size_t index;
  if (out_bytes == NULL || capacity < PLAY_IMAGE_SIZE) {
    return;
  }
  (void)memset(out_bytes, 0, PLAY_IMAGE_SIZE);
  for (index = 0U;
       index < sizeof(play_image_words) / sizeof(play_image_words[0]);
       index += (size_t)1) {
    size_t offset = play_image_words[index].offset;
    uint32_t value = play_image_words[index].value;
    out_bytes[offset] = (uint8_t)(value >> 24U);
    out_bytes[offset + (size_t)1] = (uint8_t)(value >> 16U);
    out_bytes[offset + (size_t)2] = (uint8_t)(value >> 8U);
    out_bytes[offset + (size_t)3] = (uint8_t)value;
  }
}

#endif
