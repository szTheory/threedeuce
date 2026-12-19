#ifndef THREEDUECE_GAME_IMAGE_H
#define THREEDUECE_GAME_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define GAME_IMAGE_SIZE ((size_t)524288)

/* The authored reaction game's state words. The score and streak live in DRAM
   so the seeded builder in the next plan can replace exactly the two startup
   literals that hold them. */
#define GAME_STATE_OFFSET ((size_t)0x00)
#define GAME_SCORE_OFFSET ((size_t)0x04)
#define GAME_STREAK_OFFSET ((size_t)0x08)
#define GAME_PREVIOUS_OFFSET ((size_t)0x0c)
#define GAME_RESTART_OFFSET ((size_t)0x10)

typedef struct game_fixture_word {
  size_t offset;
  uint32_t value;
} game_fixture_word;

/* Original project-authored ARM guest, represented as big-endian instruction
   and literal words. The sparse image is zero-filled and portable C generates
   every byte; no assembled binary is required to build or export it. */
static const game_fixture_word game_image_words[] = {
    {(size_t)0x000, UINT32_C(0xe59ff000)},
    {(size_t)0x004, UINT32_C(0xe1a00000)},
    {(size_t)0x008, UINT32_C(0x03000010)},
    {(size_t)0x010, UINT32_C(0xe3a00000)},
    {(size_t)0x014, UINT32_C(0xe5800000)},
    {(size_t)0x018, UINT32_C(0xe59f3220)},
    {(size_t)0x01c, UINT32_C(0xe59f4220)},
    {(size_t)0x020, UINT32_C(0xe59f5220)},
    {(size_t)0x024, UINT32_C(0xe3a06a01)},
    {(size_t)0x028, UINT32_C(0xe3a07602)},
    {(size_t)0x02c, UINT32_C(0xe59f8218)},
    {(size_t)0x030, UINT32_C(0xe59f9218)},
    {(size_t)0x034, UINT32_C(0xe59fa218)},
    {(size_t)0x038, UINT32_C(0xe59fb218)},
    {(size_t)0x03c, UINT32_C(0xe59fc218)},
    {(size_t)0x040, UINT32_C(0xe59f0218)},
    {(size_t)0x044, UINT32_C(0xe5870000)},
    {(size_t)0x048, UINT32_C(0xe59f01fc)},
    {(size_t)0x04c, UINT32_C(0xe5870004)},
    {(size_t)0x050, UINT32_C(0xe5870008)},
    {(size_t)0x054, UINT32_C(0xe3a00000)},
    {(size_t)0x058, UINT32_C(0xe587000c)},
    {(size_t)0x05c, UINT32_C(0xe59f0200)},
    {(size_t)0x060, UINT32_C(0xe5870010)},
    {(size_t)0x064, UINT32_C(0xe59f01fc)},
    {(size_t)0x068, UINT32_C(0xe5870014)},
    {(size_t)0x06c, UINT32_C(0xe59f11f8)},
    {(size_t)0x070, UINT32_C(0xe5817000)},
    {(size_t)0x074, UINT32_C(0xe59f01f4)},
    {(size_t)0x078, UINT32_C(0xe5890000)},
    {(size_t)0x07c, UINT32_C(0xe59f01f0)},
    {(size_t)0x080, UINT32_C(0xe5890004)},
    {(size_t)0x084, UINT32_C(0xe59f01ec)},
    {(size_t)0x088, UINT32_C(0xe5890008)},
    {(size_t)0x08c, UINT32_C(0xe3a00000)},
    {(size_t)0x090, UINT32_C(0xe58a0000)},
    {(size_t)0x094, UINT32_C(0xe58b0000)},
    {(size_t)0x098, UINT32_C(0xe3a0105a)},
    {(size_t)0x09c, UINT32_C(0xe5861004)},
    {(size_t)0x0a0, UINT32_C(0xe3a00000)},
    {(size_t)0x0a4, UINT32_C(0xe5830000)},
    {(size_t)0x0a8, UINT32_C(0xe5830004)},
    {(size_t)0x0ac, UINT32_C(0xe5830008)},
    {(size_t)0x0b0, UINT32_C(0xe583000c)},
    {(size_t)0x0b4, UINT32_C(0xe5830010)},
    {(size_t)0x0b8, UINT32_C(0xe5830014)},
    {(size_t)0x0bc, UINT32_C(0xe5830018)},
    {(size_t)0x0c0, UINT32_C(0xe583001c)},
    {(size_t)0x0c4, UINT32_C(0xe5830020)},
    {(size_t)0x0c8, UINT32_C(0xe5830024)},
    {(size_t)0x0cc, UINT32_C(0xe5830028)},
    {(size_t)0x0d0, UINT32_C(0xe583002c)},
    {(size_t)0x0d4, UINT32_C(0xe5830030)},
    {(size_t)0x0d8, UINT32_C(0xe5830034)},
    {(size_t)0x0dc, UINT32_C(0xe5830038)},
    {(size_t)0x0e0, UINT32_C(0xe583003c)},
    {(size_t)0x0e4, UINT32_C(0xe5830040)},
    {(size_t)0x0e8, UINT32_C(0xe59f018c)},
    {(size_t)0x0ec, UINT32_C(0xe5830004)},
    {(size_t)0x0f0, UINT32_C(0xe59f0188)},
    {(size_t)0x0f4, UINT32_C(0xe5830008)},
    {(size_t)0x0f8, UINT32_C(0xe59f2184)},
    {(size_t)0x0fc, UINT32_C(0xe59f8184)},
    {(size_t)0x100, UINT32_C(0xe3a00010)},
    {(size_t)0x104, UINT32_C(0xe3a01020)},
    {(size_t)0x108, UINT32_C(0xe4882004)},
    {(size_t)0x10c, UINT32_C(0xe2511001)},
    {(size_t)0x110, UINT32_C(0x1afffffc)},
    {(size_t)0x114, UINT32_C(0xe2888d12)},
    {(size_t)0x118, UINT32_C(0xe2500001)},
    {(size_t)0x11c, UINT32_C(0x1afffff8)},
    {(size_t)0x120, UINT32_C(0xe59f8124)},
    {(size_t)0x124, UINT32_C(0xe3a01000)},
    {(size_t)0x128, UINT32_C(0xe59f215c)},
    {(size_t)0x12c, UINT32_C(0xe3a08003)},
    {(size_t)0x130, UINT32_C(0xe3a00010)},
    {(size_t)0x134, UINT32_C(0xe4821004)},
    {(size_t)0x138, UINT32_C(0xe2500001)},
    {(size_t)0x13c, UINT32_C(0x1afffffc)},
    {(size_t)0x140, UINT32_C(0xe2822d13)},
    {(size_t)0x144, UINT32_C(0xe2588001)},
    {(size_t)0x148, UINT32_C(0x1afffff8)},
    {(size_t)0x14c, UINT32_C(0xe59f213c)},
    {(size_t)0x150, UINT32_C(0xe3a08003)},
    {(size_t)0x154, UINT32_C(0xe3a00008)},
    {(size_t)0x158, UINT32_C(0xe4821004)},
    {(size_t)0x15c, UINT32_C(0xe2500001)},
    {(size_t)0x160, UINT32_C(0x1afffffc)},
    {(size_t)0x164, UINT32_C(0xe2822e4e)},
    {(size_t)0x168, UINT32_C(0xe2588001)},
    {(size_t)0x16c, UINT32_C(0x1afffff8)},
    {(size_t)0x170, UINT32_C(0xe59f0124)},
    {(size_t)0x174, UINT32_C(0xe59f1124)},
    {(size_t)0x178, UINT32_C(0xe59f2124)},
    {(size_t)0x17c, UINT32_C(0xe59f8110)},
    {(size_t)0x180, UINT32_C(0xe5880000)},
    {(size_t)0x184, UINT32_C(0xe5881004)},
    {(size_t)0x188, UINT32_C(0xe5880008)},
    {(size_t)0x18c, UINT32_C(0xe5880500)},
    {(size_t)0x190, UINT32_C(0xe5882504)},
    {(size_t)0x194, UINT32_C(0xe5880508)},
    {(size_t)0x198, UINT32_C(0xe5881a00)},
    {(size_t)0x19c, UINT32_C(0xe5881a04)},
    {(size_t)0x1a0, UINT32_C(0xe5881a08)},
    {(size_t)0x1a4, UINT32_C(0xe59f80ec)},
    {(size_t)0x1a8, UINT32_C(0xe5880000)},
    {(size_t)0x1ac, UINT32_C(0xe5881004)},
    {(size_t)0x1b0, UINT32_C(0xe5880008)},
    {(size_t)0x1b4, UINT32_C(0xe5880500)},
    {(size_t)0x1b8, UINT32_C(0xe5882504)},
    {(size_t)0x1bc, UINT32_C(0xe5880508)},
    {(size_t)0x1c0, UINT32_C(0xe5881a00)},
    {(size_t)0x1c4, UINT32_C(0xe5881a04)},
    {(size_t)0x1c8, UINT32_C(0xe5881a08)},
    {(size_t)0x1cc, UINT32_C(0xe59f8078)},
    {(size_t)0x1d0, UINT32_C(0xe5846000)},
    {(size_t)0x1d4, UINT32_C(0xe3a01004)},
    {(size_t)0x1d8, UINT32_C(0xe5851000)},
    {(size_t)0x1dc, UINT32_C(0xe5846000)},
    {(size_t)0x1e0, UINT32_C(0xe3a01004)},
    {(size_t)0x1e4, UINT32_C(0xe5851000)},
    {(size_t)0x1e8, UINT32_C(0xe59c0000)},
    {(size_t)0x1ec, UINT32_C(0xe2000b02)},
    {(size_t)0x1f0, UINT32_C(0xe5931018)},
    {(size_t)0x1f4, UINT32_C(0xe1510000)},
    {(size_t)0x1f8, UINT32_C(0x0a00000f)},
    {(size_t)0x1fc, UINT32_C(0xe5830018)},
    {(size_t)0x200, UINT32_C(0xe5931014)},
    {(size_t)0x204, UINT32_C(0xe2811001)},
    {(size_t)0x208, UINT32_C(0xe5831014)},
    {(size_t)0x20c, UINT32_C(0xe5960000)},
    {(size_t)0x210, UINT32_C(0xe2001401)},
    {(size_t)0x214, UINT32_C(0xe3a02000)},
    {(size_t)0x218, UINT32_C(0xe3510000)},
    {(size_t)0x21c, UINT32_C(0x13a02001)},
    {(size_t)0x220, UINT32_C(0xe5832044)},
    {(size_t)0x224, UINT32_C(0xe593000c)},
    {(size_t)0x228, UINT32_C(0xe1c21000)},
    {(size_t)0x22c, UINT32_C(0xe5831048)},
    {(size_t)0x230, UINT32_C(0xe1c01002)},
    {(size_t)0x234, UINT32_C(0xe583104c)},
    {(size_t)0x238, UINT32_C(0xe583200c)},
    {(size_t)0x23c, UINT32_C(0xeaffffe6)},
    {(size_t)0x240, UINT32_C(0x00001100)},
    {(size_t)0x244, UINT32_C(0x03300570)},
    {(size_t)0x248, UINT32_C(0x03300574)},
    {(size_t)0x24c, UINT32_C(0x00201000)},
    {(size_t)0x250, UINT32_C(0x03301800)},
    {(size_t)0x254, UINT32_C(0x03301c88)},
    {(size_t)0x258, UINT32_C(0x03301c8c)},
    {(size_t)0x25c, UINT32_C(0x03400034)},
    {(size_t)0x260, UINT32_C(0x002104f0)},
    {(size_t)0x264, UINT32_C(0x01ffffff)},
    {(size_t)0x268, UINT32_C(0x024080ff)},
    {(size_t)0x26c, UINT32_C(0x03300580)},
    {(size_t)0x270, UINT32_C(0x9bff8023)},
    {(size_t)0x274, UINT32_C(0x9bfe8022)},
    {(size_t)0x278, UINT32_C(0x81c00000)},
    {(size_t)0x27c, UINT32_C(0x00000000)},
    {(size_t)0x280, UINT32_C(0x00000000)},
    {(size_t)0x284, UINT32_C(0x08420842)},
    {(size_t)0x288, UINT32_C(0x00211640)},
    {(size_t)0x28c, UINT32_C(0x00203840)},
    {(size_t)0x290, UINT32_C(0x00203ca0)},
    {(size_t)0x294, UINT32_C(0x00203870)},
    {(size_t)0x298, UINT32_C(0x00203cb0)},
    {(size_t)0x29c, UINT32_C(0x04210421)},
    {(size_t)0x2a0, UINT32_C(0x04210000)},
    {(size_t)0x2a4, UINT32_C(0x00000000)},
};

/* Offsets of the two literal-pool words that carry the startup score and
   streak. The seeded builder in the next plan overwrites exactly these. */
#define GAME_INITIAL_SCORE_OFFSET ((size_t)0x27c)
#define GAME_INITIAL_STREAK_OFFSET ((size_t)0x280)

static void game_image_build(uint8_t *out_bytes, size_t capacity) {
  size_t index;
  if (out_bytes == NULL || capacity < GAME_IMAGE_SIZE) {
    return;
  }
  (void)memset(out_bytes, 0, GAME_IMAGE_SIZE);
  for (index = 0U;
       index < sizeof(game_image_words) / sizeof(game_image_words[0]);
       index += (size_t)1) {
    size_t offset = game_image_words[index].offset;
    uint32_t value = game_image_words[index].value;
    out_bytes[offset] = (uint8_t)(value >> 24U);
    out_bytes[offset + (size_t)1] = (uint8_t)(value >> 16U);
    out_bytes[offset + (size_t)2] = (uint8_t)(value >> 8U);
    out_bytes[offset + (size_t)3] = (uint8_t)value;
  }
}

#endif
