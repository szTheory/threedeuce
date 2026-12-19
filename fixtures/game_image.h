#ifndef THREEDUECE_GAME_IMAGE_H
#define THREEDUECE_GAME_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define GAME_IMAGE_SIZE ((size_t)524288)

/* Consecutive pressed field latches required to restart from eligible IDLE. */
#define GAME_RESTART_LATCHES UINT32_C(30)

/* The authored reaction game's state words. The score and streak live in DRAM
   so the seeded builder can replace exactly the two startup literals that hold
   them. */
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
    {(size_t)0x018, UINT32_C(0xe59f365c)},
    {(size_t)0x01c, UINT32_C(0xe59f465c)},
    {(size_t)0x020, UINT32_C(0xe59f565c)},
    {(size_t)0x024, UINT32_C(0xe3a06a01)},
    {(size_t)0x028, UINT32_C(0xe3a07602)},
    {(size_t)0x02c, UINT32_C(0xe59f8654)},
    {(size_t)0x030, UINT32_C(0xe59f9654)},
    {(size_t)0x034, UINT32_C(0xe59fa654)},
    {(size_t)0x038, UINT32_C(0xe59fb654)},
    {(size_t)0x03c, UINT32_C(0xe59fc654)},
    {(size_t)0x040, UINT32_C(0xe59f0654)},
    {(size_t)0x044, UINT32_C(0xe5870000)},
    {(size_t)0x048, UINT32_C(0xe59f0638)},
    {(size_t)0x04c, UINT32_C(0xe5870004)},
    {(size_t)0x050, UINT32_C(0xe5870008)},
    {(size_t)0x054, UINT32_C(0xe3a00000)},
    {(size_t)0x058, UINT32_C(0xe587000c)},
    {(size_t)0x05c, UINT32_C(0xe59f063c)},
    {(size_t)0x060, UINT32_C(0xe5870010)},
    {(size_t)0x064, UINT32_C(0xe59f0638)},
    {(size_t)0x068, UINT32_C(0xe5870014)},
    {(size_t)0x06c, UINT32_C(0xe59f1640)},
    {(size_t)0x070, UINT32_C(0xe5817000)},
    {(size_t)0x074, UINT32_C(0xe59f063c)},
    {(size_t)0x078, UINT32_C(0xe5890000)},
    {(size_t)0x07c, UINT32_C(0xe59f0638)},
    {(size_t)0x080, UINT32_C(0xe5890004)},
    {(size_t)0x084, UINT32_C(0xe59f0634)},
    {(size_t)0x088, UINT32_C(0xe5890008)},
    {(size_t)0x08c, UINT32_C(0xe59f9630)},
    {(size_t)0x090, UINT32_C(0xe3a00000)},
    {(size_t)0x094, UINT32_C(0xe58a0000)},
    {(size_t)0x098, UINT32_C(0xe58b0000)},
    {(size_t)0x09c, UINT32_C(0xe3a0105a)},
    {(size_t)0x0a0, UINT32_C(0xe5861004)},
    {(size_t)0x0a4, UINT32_C(0xe3a00000)},
    {(size_t)0x0a8, UINT32_C(0xe5830000)},
    {(size_t)0x0ac, UINT32_C(0xe5830004)},
    {(size_t)0x0b0, UINT32_C(0xe5830008)},
    {(size_t)0x0b4, UINT32_C(0xe583000c)},
    {(size_t)0x0b8, UINT32_C(0xe5830010)},
    {(size_t)0x0bc, UINT32_C(0xe5830014)},
    {(size_t)0x0c0, UINT32_C(0xe5830018)},
    {(size_t)0x0c4, UINT32_C(0xe583001c)},
    {(size_t)0x0c8, UINT32_C(0xe5830020)},
    {(size_t)0x0cc, UINT32_C(0xe5830024)},
    {(size_t)0x0d0, UINT32_C(0xe5830028)},
    {(size_t)0x0d4, UINT32_C(0xe583002c)},
    {(size_t)0x0d8, UINT32_C(0xe5830030)},
    {(size_t)0x0dc, UINT32_C(0xe5830034)},
    {(size_t)0x0e0, UINT32_C(0xe5830038)},
    {(size_t)0x0e4, UINT32_C(0xe583003c)},
    {(size_t)0x0e8, UINT32_C(0xe5830040)},
    {(size_t)0x0ec, UINT32_C(0xe5830044)},
    {(size_t)0x0f0, UINT32_C(0xe5830048)},
    {(size_t)0x0f4, UINT32_C(0xe583004c)},
    {(size_t)0x0f8, UINT32_C(0xe5830050)},
    {(size_t)0x0fc, UINT32_C(0xe5830054)},
    {(size_t)0x100, UINT32_C(0xe5830058)},
    {(size_t)0x104, UINT32_C(0xe583005c)},
    {(size_t)0x108, UINT32_C(0xe5830060)},
    {(size_t)0x10c, UINT32_C(0xe5830064)},
    {(size_t)0x110, UINT32_C(0xe5830068)},
    {(size_t)0x114, UINT32_C(0xe583006c)},
    {(size_t)0x118, UINT32_C(0xe59f05a8)},
    {(size_t)0x11c, UINT32_C(0xe5830004)},
    {(size_t)0x120, UINT32_C(0xe59f05a4)},
    {(size_t)0x124, UINT32_C(0xe5830008)},
    {(size_t)0x128, UINT32_C(0xe59f25a0)},
    {(size_t)0x12c, UINT32_C(0xe59f85a0)},
    {(size_t)0x130, UINT32_C(0xe3a00010)},
    {(size_t)0x134, UINT32_C(0xe3a01020)},
    {(size_t)0x138, UINT32_C(0xe4882004)},
    {(size_t)0x13c, UINT32_C(0xe2511001)},
    {(size_t)0x140, UINT32_C(0x1afffffc)},
    {(size_t)0x144, UINT32_C(0xe2888d12)},
    {(size_t)0x148, UINT32_C(0xe2500001)},
    {(size_t)0x14c, UINT32_C(0x1afffff8)},
    {(size_t)0x150, UINT32_C(0xe59f8530)},
    {(size_t)0x154, UINT32_C(0xe3a01000)},
    {(size_t)0x158, UINT32_C(0xe59f2578)},
    {(size_t)0x15c, UINT32_C(0xe3a08003)},
    {(size_t)0x160, UINT32_C(0xe3a00010)},
    {(size_t)0x164, UINT32_C(0xe4821004)},
    {(size_t)0x168, UINT32_C(0xe2500001)},
    {(size_t)0x16c, UINT32_C(0x1afffffc)},
    {(size_t)0x170, UINT32_C(0xe2822d13)},
    {(size_t)0x174, UINT32_C(0xe2588001)},
    {(size_t)0x178, UINT32_C(0x1afffff8)},
    {(size_t)0x17c, UINT32_C(0xe59f2558)},
    {(size_t)0x180, UINT32_C(0xe3a08003)},
    {(size_t)0x184, UINT32_C(0xe3a00008)},
    {(size_t)0x188, UINT32_C(0xe4821004)},
    {(size_t)0x18c, UINT32_C(0xe2500001)},
    {(size_t)0x190, UINT32_C(0x1afffffc)},
    {(size_t)0x194, UINT32_C(0xe2822e4e)},
    {(size_t)0x198, UINT32_C(0xe2588001)},
    {(size_t)0x19c, UINT32_C(0x1afffff8)},
    /* Reset HUD: render the score and streak from the state-block words so a
       seeded image shows its seeded digits. The rest of the former fixed-zero
       glyph block is padding; the renderers clear and redraw their fields. */
    {(size_t)0x1a0, UINT32_C(0xe5930004)},
    {(size_t)0x1a4, UINT32_C(0xeb0000e8)},
    {(size_t)0x1a8, UINT32_C(0xe5930008)},
    {(size_t)0x1ac, UINT32_C(0xeb000115)},
    {(size_t)0x1b0, UINT32_C(0xe1a00000)},
    {(size_t)0x1b4, UINT32_C(0xe1a00000)},
    {(size_t)0x1b8, UINT32_C(0xe1a00000)},
    {(size_t)0x1bc, UINT32_C(0xe1a00000)},
    {(size_t)0x1c0, UINT32_C(0xe1a00000)},
    {(size_t)0x1c4, UINT32_C(0xe1a00000)},
    {(size_t)0x1c8, UINT32_C(0xe1a00000)},
    {(size_t)0x1cc, UINT32_C(0xe1a00000)},
    {(size_t)0x1d0, UINT32_C(0xe1a00000)},
    {(size_t)0x1d4, UINT32_C(0xe1a00000)},
    {(size_t)0x1d8, UINT32_C(0xe1a00000)},
    {(size_t)0x1dc, UINT32_C(0xe1a00000)},
    {(size_t)0x1e0, UINT32_C(0xe1a00000)},
    {(size_t)0x1e4, UINT32_C(0xe1a00000)},
    {(size_t)0x1e8, UINT32_C(0xe1a00000)},
    {(size_t)0x1ec, UINT32_C(0xe1a00000)},
    {(size_t)0x1f0, UINT32_C(0xe1a00000)},
    {(size_t)0x1f4, UINT32_C(0xe1a00000)},
    {(size_t)0x1f8, UINT32_C(0xe1a00000)},
    {(size_t)0x1fc, UINT32_C(0xe59f8484)},
    {(size_t)0x200, UINT32_C(0xe5846000)},
    {(size_t)0x204, UINT32_C(0xe3a01004)},
    {(size_t)0x208, UINT32_C(0xe5851000)},
    {(size_t)0x20c, UINT32_C(0xe5846000)},
    {(size_t)0x210, UINT32_C(0xe3a01004)},
    {(size_t)0x214, UINT32_C(0xe5851000)},
    {(size_t)0x218, UINT32_C(0xe59c0000)},
    {(size_t)0x21c, UINT32_C(0xe2000b02)},
    {(size_t)0x220, UINT32_C(0xe5931018)},
    {(size_t)0x224, UINT32_C(0xe1510000)},
    {(size_t)0x228, UINT32_C(0x0a000073)},
    {(size_t)0x22c, UINT32_C(0xe5830018)},
    {(size_t)0x230, UINT32_C(0xe5931014)},
    {(size_t)0x234, UINT32_C(0xe2811001)},
    {(size_t)0x238, UINT32_C(0xe5831014)},
    {(size_t)0x23c, UINT32_C(0xe5960000)},
    {(size_t)0x240, UINT32_C(0xe2001401)},
    {(size_t)0x244, UINT32_C(0xe3a02000)},
    {(size_t)0x248, UINT32_C(0xe3510000)},
    {(size_t)0x24c, UINT32_C(0x13a02001)},
    {(size_t)0x250, UINT32_C(0xe5832044)},
    {(size_t)0x254, UINT32_C(0xe593000c)},
    {(size_t)0x258, UINT32_C(0xe1c21000)},
    {(size_t)0x25c, UINT32_C(0xe5831048)},
    {(size_t)0x260, UINT32_C(0xe1c00002)},
    {(size_t)0x264, UINT32_C(0xe583004c)},
    {(size_t)0x268, UINT32_C(0xe583200c)},
    /* Restart-run bookkeeping runs before the state dispatch. The subroutine
       leaves r0 = state and the flags for the caller's CMP r0,#0. */
    {(size_t)0x26c, UINT32_C(0xeb000183)},
    {(size_t)0x270, UINT32_C(0xe1a00000)},
    {(size_t)0x274, UINT32_C(0x0a000002)},
    {(size_t)0x278, UINT32_C(0xe3500001)},
    {(size_t)0x27c, UINT32_C(0x0a000019)},
    {(size_t)0x280, UINT32_C(0xea000050)},
    {(size_t)0x284, UINT32_C(0xe3510000)},
    {(size_t)0x288, UINT32_C(0x1a000034)},
    {(size_t)0x28c, UINT32_C(0xe3520000)},
    {(size_t)0x290, UINT32_C(0x1a000059)},
    {(size_t)0x294, UINT32_C(0xe5930038)},
    {(size_t)0x298, UINT32_C(0xe3500000)},
    {(size_t)0x29c, UINT32_C(0x1a000004)},
    {(size_t)0x2a0, UINT32_C(0xe3a00001)},
    {(size_t)0x2a4, UINT32_C(0xe5830038)},
    {(size_t)0x2a8, UINT32_C(0xe3a00000)},
    {(size_t)0x2ac, UINT32_C(0xe5830034)},
    {(size_t)0x2b0, UINT32_C(0xea000051)},
    {(size_t)0x2b4, UINT32_C(0xe5930034)},
    {(size_t)0x2b8, UINT32_C(0xe2800001)},
    {(size_t)0x2bc, UINT32_C(0xe5830034)},
    {(size_t)0x2c0, UINT32_C(0xe350001d)},
    {(size_t)0x2c4, UINT32_C(0xba00004c)},
    {(size_t)0x2c8, UINT32_C(0xeaffffff)},
    {(size_t)0x2cc, UINT32_C(0xe3a00001)},
    {(size_t)0x2d0, UINT32_C(0xe5830000)},
    {(size_t)0x2d4, UINT32_C(0xe59f03cc)},
    {(size_t)0x2d8, UINT32_C(0xe5870014)},
    {(size_t)0x2dc, UINT32_C(0xe3a00000)},
    {(size_t)0x2e0, UINT32_C(0xe583001c)},
    {(size_t)0x2e4, UINT32_C(0xea000044)},
    {(size_t)0x2e8, UINT32_C(0xe3510000)},
    {(size_t)0x2ec, UINT32_C(0x1a000005)},
    {(size_t)0x2f0, UINT32_C(0xe593001c)},
    {(size_t)0x2f4, UINT32_C(0xe2800001)},
    {(size_t)0x2f8, UINT32_C(0xe583001c)},
    {(size_t)0x2fc, UINT32_C(0xe350001e)},
    {(size_t)0x300, UINT32_C(0xba00003d)},
    {(size_t)0x304, UINT32_C(0xea000015)},
    {(size_t)0x308, UINT32_C(0xe3a00002)},
    {(size_t)0x30c, UINT32_C(0xe5830000)},
    {(size_t)0x310, UINT32_C(0xe5930004)},
    {(size_t)0x314, UINT32_C(0xe2800001)},
    {(size_t)0x318, UINT32_C(0xe59f23d4)},
    {(size_t)0x31c, UINT32_C(0xe1500002)},
    {(size_t)0x320, UINT32_C(0xc1a00002)},
    {(size_t)0x324, UINT32_C(0xe5830004)},
    {(size_t)0x328, UINT32_C(0xe5930008)},
    {(size_t)0x32c, UINT32_C(0xe2800001)},
    {(size_t)0x330, UINT32_C(0xe3500063)},
    {(size_t)0x334, UINT32_C(0xc3a00063)},
    {(size_t)0x338, UINT32_C(0xe5830008)},
    {(size_t)0x33c, UINT32_C(0xe5930004)},
    {(size_t)0x340, UINT32_C(0xeb000081)},
    {(size_t)0x344, UINT32_C(0xe5930008)},
    {(size_t)0x348, UINT32_C(0xeb0000ae)},
    {(size_t)0x34c, UINT32_C(0xe59f0358)},
    {(size_t)0x350, UINT32_C(0xe5870014)},
    {(size_t)0x354, UINT32_C(0xe3a00000)},
    {(size_t)0x358, UINT32_C(0xe583006c)},
    {(size_t)0x35c, UINT32_C(0xea000009)},
    {(size_t)0x360, UINT32_C(0xe3a00003)},
    {(size_t)0x364, UINT32_C(0xe5830000)},
    {(size_t)0x368, UINT32_C(0xe3a00000)},
    {(size_t)0x36c, UINT32_C(0xe5830008)},
    {(size_t)0x370, UINT32_C(0xeb0000a4)},
    {(size_t)0x374, UINT32_C(0xe59f0334)},
    {(size_t)0x378, UINT32_C(0xe5870014)},
    {(size_t)0x37c, UINT32_C(0xe3a00001)},
    {(size_t)0x380, UINT32_C(0xe583006c)},
    {(size_t)0x384, UINT32_C(0xeaffffff)},
    {(size_t)0x388, UINT32_C(0xe3a00001)},
    {(size_t)0x38c, UINT32_C(0xe5830024)},
    {(size_t)0x390, UINT32_C(0xe3a00001)},
    {(size_t)0x394, UINT32_C(0xe5830028)},
    {(size_t)0x398, UINT32_C(0xe3a00001)},
    {(size_t)0x39c, UINT32_C(0xe583003c)},
    {(size_t)0x3a0, UINT32_C(0xe3a00000)},
    {(size_t)0x3a4, UINT32_C(0xe5830020)},
    {(size_t)0x3a8, UINT32_C(0xe3a00001)},
    {(size_t)0x3ac, UINT32_C(0xe5830030)},
    {(size_t)0x3b0, UINT32_C(0xe59f0340)},
    {(size_t)0x3b4, UINT32_C(0xe58a0000)},
    {(size_t)0x3b8, UINT32_C(0xe58b0000)},
    {(size_t)0x3bc, UINT32_C(0xe5990000)},
    {(size_t)0x3c0, UINT32_C(0xe5830040)},
    {(size_t)0x3c4, UINT32_C(0xea00000c)},
    {(size_t)0x3c8, UINT32_C(0xe5930020)},
    {(size_t)0x3cc, UINT32_C(0xe2800001)},
    {(size_t)0x3d0, UINT32_C(0xe5830020)},
    {(size_t)0x3d4, UINT32_C(0xe350000c)},
    {(size_t)0x3d8, UINT32_C(0xba000007)},
    {(size_t)0x3dc, UINT32_C(0xe3a00000)},
    {(size_t)0x3e0, UINT32_C(0xe5830000)},
    {(size_t)0x3e4, UINT32_C(0xe59f02b8)},
    {(size_t)0x3e8, UINT32_C(0xe5870014)},
    {(size_t)0x3ec, UINT32_C(0xe3a00000)},
    {(size_t)0x3f0, UINT32_C(0xe5830034)},
    {(size_t)0x3f4, UINT32_C(0xe5830038)},
    {(size_t)0x3f8, UINT32_C(0xeaffffff)},
    {(size_t)0x3fc, UINT32_C(0xe5990000)},
    {(size_t)0x400, UINT32_C(0xe5931040)},
    {(size_t)0x404, UINT32_C(0xe1500001)},
    {(size_t)0x408, UINT32_C(0x0affff7f)},
    {(size_t)0x40c, UINT32_C(0xe5830040)},
    {(size_t)0x410, UINT32_C(0xe5930024)},
    {(size_t)0x414, UINT32_C(0xe3500000)},
    {(size_t)0x418, UINT32_C(0x0affff7b)},
    {(size_t)0x41c, UINT32_C(0xe3500efa)},
    {(size_t)0x420, UINT32_C(0xba000004)},
    {(size_t)0x424, UINT32_C(0xe3a01000)},
    {(size_t)0x428, UINT32_C(0xe58a1000)},
    {(size_t)0x42c, UINT32_C(0xe58b1000)},
    {(size_t)0x430, UINT32_C(0xe5831024)},
    {(size_t)0x434, UINT32_C(0xeaffff74)},
    {(size_t)0x438, UINT32_C(0xe593106c)},
    {(size_t)0x43c, UINT32_C(0xe3510000)},
    {(size_t)0x440, UINT32_C(0x1a000003)},
    {(size_t)0x444, UINT32_C(0xe3500e7d)},
    {(size_t)0x448, UINT32_C(0xe3a01019)},
    {(size_t)0x44c, UINT32_C(0xa3a0100a)},
    {(size_t)0x450, UINT32_C(0xea000002)},
    {(size_t)0x454, UINT32_C(0xe3500e7d)},
    {(size_t)0x458, UINT32_C(0xe3a01032)},
    {(size_t)0x45c, UINT32_C(0xa3a01064)},
    {(size_t)0x460, UINT32_C(0xe3500e7d)},
    {(size_t)0x464, UINT32_C(0x1a000004)},
    {(size_t)0x468, UINT32_C(0xe3a02000)},
    {(size_t)0x46c, UINT32_C(0xe5832028)},
    {(size_t)0x470, UINT32_C(0xe593203c)},
    {(size_t)0x474, UINT32_C(0xe2222001)},
    {(size_t)0x478, UINT32_C(0xe583203c)},
    {(size_t)0x47c, UINT32_C(0xe5930028)},
    {(size_t)0x480, UINT32_C(0xe1500001)},
    {(size_t)0x484, UINT32_C(0xba000004)},
    {(size_t)0x488, UINT32_C(0xe3a00000)},
    {(size_t)0x48c, UINT32_C(0xe5830028)},
    {(size_t)0x490, UINT32_C(0xe593203c)},
    {(size_t)0x494, UINT32_C(0xe2222001)},
    {(size_t)0x498, UINT32_C(0xe583203c)},
    {(size_t)0x49c, UINT32_C(0xe593203c)},
    {(size_t)0x4a0, UINT32_C(0xe3520000)},
    {(size_t)0x4a4, UINT32_C(0x1a000001)},
    {(size_t)0x4a8, UINT32_C(0xe59f224c)},
    {(size_t)0x4ac, UINT32_C(0xea000000)},
    {(size_t)0x4b0, UINT32_C(0xe59f2240)},
    {(size_t)0x4b4, UINT32_C(0xe58a2000)},
    {(size_t)0x4b8, UINT32_C(0xe58b2000)},
    {(size_t)0x4bc, UINT32_C(0xe5930028)},
    {(size_t)0x4c0, UINT32_C(0xe2800001)},
    {(size_t)0x4c4, UINT32_C(0xe5830028)},
    {(size_t)0x4c8, UINT32_C(0xe5930024)},
    {(size_t)0x4cc, UINT32_C(0xe2800001)},
    {(size_t)0x4d0, UINT32_C(0xe5830024)},
    {(size_t)0x4d4, UINT32_C(0xeaffff4c)},
    {(size_t)0x4d8, UINT32_C(0xe3a01000)},
    {(size_t)0x4dc, UINT32_C(0xe1500002)},
    {(size_t)0x4e0, UINT32_C(0xba000002)},
    {(size_t)0x4e4, UINT32_C(0xe0400002)},
    {(size_t)0x4e8, UINT32_C(0xe2811001)},
    {(size_t)0x4ec, UINT32_C(0xeafffffa)},
    {(size_t)0x4f0, UINT32_C(0xe1a0f00e)},
    {(size_t)0x4f4, UINT32_C(0xe59f836c)},
    {(size_t)0x4f8, UINT32_C(0xe0882280)},
    {(size_t)0x4fc, UINT32_C(0xe0822100)},
    {(size_t)0x500, UINT32_C(0xe5928000)},
    {(size_t)0x504, UINT32_C(0xe5818000)},
    {(size_t)0x508, UINT32_C(0xe5928004)},
    {(size_t)0x50c, UINT32_C(0xe5818004)},
    {(size_t)0x510, UINT32_C(0xe5928008)},
    {(size_t)0x514, UINT32_C(0xe5818008)},
    {(size_t)0x518, UINT32_C(0xe592800c)},
    {(size_t)0x51c, UINT32_C(0xe5818500)},
    {(size_t)0x520, UINT32_C(0xe5928010)},
    {(size_t)0x524, UINT32_C(0xe5818504)},
    {(size_t)0x528, UINT32_C(0xe5928014)},
    {(size_t)0x52c, UINT32_C(0xe5818508)},
    {(size_t)0x530, UINT32_C(0xe5928018)},
    {(size_t)0x534, UINT32_C(0xe5818a00)},
    {(size_t)0x538, UINT32_C(0xe592801c)},
    {(size_t)0x53c, UINT32_C(0xe5818a04)},
    {(size_t)0x540, UINT32_C(0xe5928020)},
    {(size_t)0x544, UINT32_C(0xe5818a08)},
    {(size_t)0x548, UINT32_C(0xe1a0f00e)},
    {(size_t)0x54c, UINT32_C(0xe583e064)},
    {(size_t)0x550, UINT32_C(0xe5830050)},
    {(size_t)0x554, UINT32_C(0xe59f117c)},
    {(size_t)0x558, UINT32_C(0xe3a02000)},
    {(size_t)0x55c, UINT32_C(0xe3a08003)},
    {(size_t)0x560, UINT32_C(0xe3a00010)},
    {(size_t)0x564, UINT32_C(0xe4812004)},
    {(size_t)0x568, UINT32_C(0xe2500001)},
    {(size_t)0x56c, UINT32_C(0x1afffffc)},
    {(size_t)0x570, UINT32_C(0xe2811d13)},
    {(size_t)0x574, UINT32_C(0xe2588001)},
    {(size_t)0x578, UINT32_C(0x1afffff8)},
    {(size_t)0x57c, UINT32_C(0xe5930050)},
    {(size_t)0x580, UINT32_C(0xe3a02ffa)},
    {(size_t)0x584, UINT32_C(0xebffffd3)},
    {(size_t)0x588, UINT32_C(0xe5831054)},
    {(size_t)0x58c, UINT32_C(0xe3a02064)},
    {(size_t)0x590, UINT32_C(0xebffffd0)},
    {(size_t)0x594, UINT32_C(0xe5831058)},
    {(size_t)0x598, UINT32_C(0xe3a0200a)},
    {(size_t)0x59c, UINT32_C(0xebffffcd)},
    {(size_t)0x5a0, UINT32_C(0xe583105c)},
    {(size_t)0x5a4, UINT32_C(0xe5830060)},
    {(size_t)0x5a8, UINT32_C(0xe59f1130)},
    {(size_t)0x5ac, UINT32_C(0xe5930060)},
    {(size_t)0x5b0, UINT32_C(0xebffffcf)},
    {(size_t)0x5b4, UINT32_C(0xe5932050)},
    {(size_t)0x5b8, UINT32_C(0xe352000a)},
    {(size_t)0x5bc, UINT32_C(0xba00000e)},
    {(size_t)0x5c0, UINT32_C(0xe2411010)},
    {(size_t)0x5c4, UINT32_C(0xe593005c)},
    {(size_t)0x5c8, UINT32_C(0xebffffc9)},
    {(size_t)0x5cc, UINT32_C(0xe5932050)},
    {(size_t)0x5d0, UINT32_C(0xe3520064)},
    {(size_t)0x5d4, UINT32_C(0xba000008)},
    {(size_t)0x5d8, UINT32_C(0xe2411010)},
    {(size_t)0x5dc, UINT32_C(0xe5930058)},
    {(size_t)0x5e0, UINT32_C(0xebffffc3)},
    {(size_t)0x5e4, UINT32_C(0xe5932050)},
    {(size_t)0x5e8, UINT32_C(0xe3520ffa)},
    {(size_t)0x5ec, UINT32_C(0xba000002)},
    {(size_t)0x5f0, UINT32_C(0xe2411010)},
    {(size_t)0x5f4, UINT32_C(0xe5930054)},
    {(size_t)0x5f8, UINT32_C(0xebffffbd)},
    {(size_t)0x5fc, UINT32_C(0xe59f8084)},
    {(size_t)0x600, UINT32_C(0xe593e064)},
    {(size_t)0x604, UINT32_C(0xe1a0f00e)},
    {(size_t)0x608, UINT32_C(0xe583e068)},
    {(size_t)0x60c, UINT32_C(0xe5830050)},
    {(size_t)0x610, UINT32_C(0xe59f10c4)},
    {(size_t)0x614, UINT32_C(0xe3a02000)},
    {(size_t)0x618, UINT32_C(0xe3a08003)},
    {(size_t)0x61c, UINT32_C(0xe3a00008)},
    {(size_t)0x620, UINT32_C(0xe4812004)},
    {(size_t)0x624, UINT32_C(0xe2500001)},
    {(size_t)0x628, UINT32_C(0x1afffffc)},
    {(size_t)0x62c, UINT32_C(0xe2811e4e)},
    {(size_t)0x630, UINT32_C(0xe2588001)},
    {(size_t)0x634, UINT32_C(0x1afffff8)},
    {(size_t)0x638, UINT32_C(0xe5930050)},
    {(size_t)0x63c, UINT32_C(0xe3a0200a)},
    {(size_t)0x640, UINT32_C(0xebffffa4)},
    {(size_t)0x644, UINT32_C(0xe583105c)},
    {(size_t)0x648, UINT32_C(0xe5830060)},
    {(size_t)0x64c, UINT32_C(0xe59f1090)},
    {(size_t)0x650, UINT32_C(0xe5930060)},
    {(size_t)0x654, UINT32_C(0xebffffa6)},
    {(size_t)0x658, UINT32_C(0xe5932050)},
    {(size_t)0x65c, UINT32_C(0xe352000a)},
    {(size_t)0x660, UINT32_C(0xba000002)},
    {(size_t)0x664, UINT32_C(0xe2411010)},
    {(size_t)0x668, UINT32_C(0xe593005c)},
    {(size_t)0x66c, UINT32_C(0xebffffa0)},
    {(size_t)0x670, UINT32_C(0xe59f8010)},
    {(size_t)0x674, UINT32_C(0xe593e068)},
    {(size_t)0x678, UINT32_C(0xe1a0f00e)},
    {(size_t)0x67c, UINT32_C(0x00001100)},
    {(size_t)0x680, UINT32_C(0x03300570)},
    {(size_t)0x684, UINT32_C(0x03300574)},
    {(size_t)0x688, UINT32_C(0x00201000)},
    {(size_t)0x68c, UINT32_C(0x03301800)},
    {(size_t)0x690, UINT32_C(0x03301c88)},
    {(size_t)0x694, UINT32_C(0x03301c8c)},
    {(size_t)0x698, UINT32_C(0x03400034)},
    {(size_t)0x69c, UINT32_C(0x002104f0)},
    {(size_t)0x6a0, UINT32_C(0x01ffffff)},
    {(size_t)0x6a4, UINT32_C(0x024080ff)},
    {(size_t)0x6a8, UINT32_C(0x02ffb000)},
    {(size_t)0x6ac, UINT32_C(0x0200e060)},
    {(size_t)0x6b0, UINT32_C(0x02ff3030)},
    {(size_t)0x6b4, UINT32_C(0x03300580)},
    {(size_t)0x6b8, UINT32_C(0x9bff8023)},
    {(size_t)0x6bc, UINT32_C(0x9bfe8022)},
    {(size_t)0x6c0, UINT32_C(0x81c00000)},
    {(size_t)0x6c4, UINT32_C(0x03301c04)},
    {(size_t)0x6c8, UINT32_C(0x00000000)},
    {(size_t)0x6cc, UINT32_C(0x00000000)},
    {(size_t)0x6d0, UINT32_C(0x08420842)},
    {(size_t)0x6d4, UINT32_C(0x00211640)},
    {(size_t)0x6d8, UINT32_C(0x00203840)},
    {(size_t)0x6dc, UINT32_C(0x00203ca0)},
    {(size_t)0x6e0, UINT32_C(0x00203870)},
    {(size_t)0x6e4, UINT32_C(0x00203cb0)},
    {(size_t)0x6e8, UINT32_C(0x04210421)},
    {(size_t)0x6ec, UINT32_C(0x04210000)},
    {(size_t)0x6f0, UINT32_C(0x00000000)},
    {(size_t)0x6f4, UINT32_C(0x0000270f)},
    {(size_t)0x6f8, UINT32_C(0x00001000)},
    {(size_t)0x6fc, UINT32_C(0xfffff000)},
    {(size_t)0x700, UINT32_C(0x04210421)},
    {(size_t)0x704, UINT32_C(0x04210000)},
    {(size_t)0x708, UINT32_C(0x04210421)},
    {(size_t)0x70c, UINT32_C(0x04210421)},
    {(size_t)0x710, UINT32_C(0x00000000)},
    {(size_t)0x714, UINT32_C(0x04210421)},
    {(size_t)0x718, UINT32_C(0x04210000)},
    {(size_t)0x71c, UINT32_C(0x04210000)},
    {(size_t)0x720, UINT32_C(0x04210000)},
    {(size_t)0x724, UINT32_C(0x00000421)},
    {(size_t)0x728, UINT32_C(0x04210421)},
    {(size_t)0x72c, UINT32_C(0x00000000)},
    {(size_t)0x730, UINT32_C(0x00000000)},
    {(size_t)0x734, UINT32_C(0x04210421)},
    {(size_t)0x738, UINT32_C(0x00000000)},
    {(size_t)0x73c, UINT32_C(0x04210000)},
    {(size_t)0x740, UINT32_C(0x04210000)},
    {(size_t)0x744, UINT32_C(0x04210000)},
    {(size_t)0x748, UINT32_C(0x04210000)},
    {(size_t)0x74c, UINT32_C(0x04210000)},
    {(size_t)0x750, UINT32_C(0x04210421)},
    {(size_t)0x754, UINT32_C(0x04210421)},
    {(size_t)0x758, UINT32_C(0x04210000)},
    {(size_t)0x75c, UINT32_C(0x04210000)},
    {(size_t)0x760, UINT32_C(0x04210000)},
    {(size_t)0x764, UINT32_C(0x04210000)},
    {(size_t)0x768, UINT32_C(0x04210000)},
    {(size_t)0x76c, UINT32_C(0x04210000)},
    {(size_t)0x770, UINT32_C(0x04210000)},
    {(size_t)0x774, UINT32_C(0x04210421)},
    {(size_t)0x778, UINT32_C(0x04210000)},
    {(size_t)0x77c, UINT32_C(0x04210000)},
    {(size_t)0x780, UINT32_C(0x04210421)},
    {(size_t)0x784, UINT32_C(0x04210000)},
    {(size_t)0x788, UINT32_C(0x04210000)},
    {(size_t)0x78c, UINT32_C(0x04210000)},
    {(size_t)0x790, UINT32_C(0x04210421)},
    {(size_t)0x794, UINT32_C(0x00000000)},
    {(size_t)0x798, UINT32_C(0x04210421)},
    {(size_t)0x79c, UINT32_C(0x04210000)},
    {(size_t)0x7a0, UINT32_C(0x04210000)},
    {(size_t)0x7a4, UINT32_C(0x04210421)},
    {(size_t)0x7a8, UINT32_C(0x00000000)},
    {(size_t)0x7ac, UINT32_C(0x00000000)},
    {(size_t)0x7b0, UINT32_C(0x04210000)},
    {(size_t)0x7b4, UINT32_C(0x04210421)},
    {(size_t)0x7b8, UINT32_C(0x04210000)},
    {(size_t)0x7bc, UINT32_C(0x04210000)},
    {(size_t)0x7c0, UINT32_C(0x04210000)},
    {(size_t)0x7c4, UINT32_C(0x04210000)},
    {(size_t)0x7c8, UINT32_C(0x04210421)},
    {(size_t)0x7cc, UINT32_C(0x04210000)},
    {(size_t)0x7d0, UINT32_C(0x04210000)},
    {(size_t)0x7d4, UINT32_C(0x04210000)},
    {(size_t)0x7d8, UINT32_C(0x04210421)},
    {(size_t)0x7dc, UINT32_C(0x04210000)},
    {(size_t)0x7e0, UINT32_C(0x04210000)},
    {(size_t)0x7e4, UINT32_C(0x04210421)},
    {(size_t)0x7e8, UINT32_C(0x04210000)},
    {(size_t)0x7ec, UINT32_C(0x04210421)},
    {(size_t)0x7f0, UINT32_C(0x04210000)},
    {(size_t)0x7f4, UINT32_C(0x04210000)},
    {(size_t)0x7f8, UINT32_C(0x04210000)},
    {(size_t)0x7fc, UINT32_C(0x04210000)},
    {(size_t)0x800, UINT32_C(0x04210000)},
    {(size_t)0x804, UINT32_C(0x04210421)},
    {(size_t)0x808, UINT32_C(0x00000000)},
    {(size_t)0x80c, UINT32_C(0x04210421)},
    {(size_t)0x810, UINT32_C(0x00000000)},
    {(size_t)0x814, UINT32_C(0x00000000)},
    {(size_t)0x818, UINT32_C(0x04210000)},
    {(size_t)0x81c, UINT32_C(0x00000000)},
    {(size_t)0x820, UINT32_C(0x04210421)},
    {(size_t)0x824, UINT32_C(0x04210000)},
    {(size_t)0x828, UINT32_C(0x04210421)},
    {(size_t)0x82c, UINT32_C(0x04210421)},
    {(size_t)0x830, UINT32_C(0x04210000)},
    {(size_t)0x834, UINT32_C(0x04210421)},
    {(size_t)0x838, UINT32_C(0x04210000)},
    {(size_t)0x83c, UINT32_C(0x04210000)},
    {(size_t)0x840, UINT32_C(0x04210000)},
    {(size_t)0x844, UINT32_C(0x04210421)},
    {(size_t)0x848, UINT32_C(0x04210000)},
    {(size_t)0x84c, UINT32_C(0x04210421)},
    {(size_t)0x850, UINT32_C(0x04210000)},
    {(size_t)0x854, UINT32_C(0x04210000)},
    {(size_t)0x858, UINT32_C(0x04210421)},
    {(size_t)0x85c, UINT32_C(0x04210000)},
    {(size_t)0x860, UINT32_C(0x04210000)},
    {(size_t)0x864, UINT32_C(0x04210000)},
    {(size_t)0x868, UINT32_C(0x03000700)},
    /* Restart-run subroutine. r1 = press edge, r2 = current pressed,
       r3 = state block. A run starts on an eligible IDLE press edge and
       continues over consecutive pressed latches across states; a released
       latch clears it. The 30th consecutive pressed latch resets the game. */
    {(size_t)0x880, UINT32_C(0xe3520000)}, /* CMP r2,#0 */
    {(size_t)0x884, UINT32_C(0x0a000010)}, /* BEQ release */
    {(size_t)0x888, UINT32_C(0xe3510000)}, /* CMP r1,#0 */
    {(size_t)0x88c, UINT32_C(0x0a000008)}, /* BEQ held */
    {(size_t)0x890, UINT32_C(0xe5930000)}, /* LDR r0,[r3] */
    {(size_t)0x894, UINT32_C(0xe3500000)}, /* CMP r0,#0 */
    {(size_t)0x898, UINT32_C(0x1a00002c)}, /* BNE done */
    {(size_t)0x89c, UINT32_C(0xe5930030)}, /* LDR r0,[r3,#0x30] */
    {(size_t)0x8a0, UINT32_C(0xe3500000)}, /* CMP r0,#0 */
    {(size_t)0x8a4, UINT32_C(0x0a000029)}, /* BEQ done */
    {(size_t)0x8a8, UINT32_C(0xe3a00001)}, /* MOV r0,#1 */
    {(size_t)0x8ac, UINT32_C(0xe583002c)}, /* STR r0,[r3,#0x2c] */
    {(size_t)0x8b0, UINT32_C(0xea000008)}, /* B check */
    {(size_t)0x8b4, UINT32_C(0xe593002c)}, /* held: LDR r0,[r3,#0x2c] */
    {(size_t)0x8b8, UINT32_C(0xe3500000)}, /* CMP r0,#0 */
    {(size_t)0x8bc, UINT32_C(0x0a000023)}, /* BEQ done */
    {(size_t)0x8c0, UINT32_C(0xe2800001)}, /* ADD r0,r0,#1 */
    {(size_t)0x8c4, UINT32_C(0xe583002c)}, /* STR r0,[r3,#0x2c] */
    {(size_t)0x8c8, UINT32_C(0xea000002)}, /* B check */
    {(size_t)0x8cc, UINT32_C(0xe3a00000)}, /* release: MOV r0,#0 */
    {(size_t)0x8d0, UINT32_C(0xe583002c)}, /* STR r0,[r3,#0x2c] */
    {(size_t)0x8d4, UINT32_C(0xea00001d)}, /* B done */
    {(size_t)0x8d8, UINT32_C(0xe593002c)}, /* check: LDR r0,[r3,#0x2c] */
    {(size_t)0x8dc, UINT32_C(0xe350001e)}, /* CMP r0,#30 */
    {(size_t)0x8e0, UINT32_C(0xba00001a)}, /* BLT done */
    {(size_t)0x8e4, UINT32_C(0xe3a00000)}, /* MOV r0,#0 */
    {(size_t)0x8e8, UINT32_C(0xe5830000)}, /* STR r0,[r3,#0] state */
    {(size_t)0x8ec, UINT32_C(0xe5830004)}, /* STR r0,[r3,#4] score */
    {(size_t)0x8f0, UINT32_C(0xe5830008)}, /* STR r0,[r3,#8] streak */
    {(size_t)0x8f4, UINT32_C(0xe5830030)}, /* STR r0,[r3,#0x30] prior */
    {(size_t)0x8f8, UINT32_C(0xe583002c)}, /* STR r0,[r3,#0x2c] count */
    {(size_t)0x8fc, UINT32_C(0xe583001c)}, /* STR r0,[r3,#0x1c] window */
    {(size_t)0x900, UINT32_C(0xe5830020)}, /* STR r0,[r3,#0x20] result */
    {(size_t)0x904, UINT32_C(0xe5830024)}, /* STR r0,[r3,#0x24] cue sample */
    {(size_t)0x908, UINT32_C(0xe5830028)}, /* STR r0,[r3,#0x28] cue phase */
    {(size_t)0x90c, UINT32_C(0xe5830034)}, /* STR r0,[r3,#0x34] idle */
    {(size_t)0x910, UINT32_C(0xe5830038)}, /* STR r0,[r3,#0x38] idle started */
    {(size_t)0x914, UINT32_C(0xe583003c)}, /* STR r0,[r3,#0x3c] sign */
    {(size_t)0x918, UINT32_C(0xe5830040)}, /* STR r0,[r3,#0x40] prev sample */
    {(size_t)0x91c, UINT32_C(0xe583006c)}, /* STR r0,[r3,#0x6c] cue kind */
    {(size_t)0x920, UINT32_C(0xe58a0000)}, /* STR r0,[r10] EI left */
    {(size_t)0x924, UINT32_C(0xe58b0000)}, /* STR r0,[r11] EI right */
    {(size_t)0x928, UINT32_C(0xe51f028c)}, /* LDR r0,[pc,#-0x28c] blue */
    {(size_t)0x92c, UINT32_C(0xe5870014)}, /* STR r0,[r7,#0x14] palette 2 */
    {(size_t)0x930, UINT32_C(0xe5930010)}, /* LDR r0,[r3,#0x10] counter */
    {(size_t)0x934, UINT32_C(0xe2800001)}, /* ADD r0,r0,#1 */
    {(size_t)0x938, UINT32_C(0xe5830010)}, /* STR r0,[r3,#0x10] */
    {(size_t)0x93c, UINT32_C(0xe3a00000)}, /* MOV r0,#0 */
    {(size_t)0x940, UINT32_C(0xebffff01)}, /* BL score renderer */
    {(size_t)0x944, UINT32_C(0xe3a00000)}, /* MOV r0,#0 */
    {(size_t)0x948, UINT32_C(0xebffff2e)}, /* BL streak renderer */
    {(size_t)0x94c, UINT32_C(0xeafffeaa)}, /* B audio update */
    {(size_t)0x950, UINT32_C(0xe5930000)}, /* done: LDR r0,[r3] */
    {(size_t)0x954, UINT32_C(0xe3500000)}, /* CMP r0,#0 */
    {(size_t)0x958, UINT32_C(0xe1a0f00e)}, /* MOV pc,lr */
};

/* Offsets of the two literal-pool words that carry the startup score and
   streak. The seeded builder overwrites exactly these; the guest's reset path
   loads them into the state block and renders them. */
#define GAME_INITIAL_SCORE_OFFSET ((size_t)0x6c8)
#define GAME_INITIAL_STREAK_OFFSET ((size_t)0x6cc)

static void game_image_build_core(uint8_t *out_bytes, size_t capacity) {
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

/* Test-only hook: build the default guest, then replace the two startup score
   and streak literals with the requested values. It is not a second content
   format and is never admitted as preview content. */
static void game_image_build_seeded(uint8_t *out_bytes, size_t capacity,
                                    uint32_t score, uint32_t streak) {
  if (out_bytes == NULL || capacity < GAME_IMAGE_SIZE) {
    return;
  }
  game_image_build_core(out_bytes, capacity);
  out_bytes[GAME_INITIAL_SCORE_OFFSET] = (uint8_t)(score >> 24U);
  out_bytes[GAME_INITIAL_SCORE_OFFSET + (size_t)1] = (uint8_t)(score >> 16U);
  out_bytes[GAME_INITIAL_SCORE_OFFSET + (size_t)2] = (uint8_t)(score >> 8U);
  out_bytes[GAME_INITIAL_SCORE_OFFSET + (size_t)3] = (uint8_t)score;
  out_bytes[GAME_INITIAL_STREAK_OFFSET] = (uint8_t)(streak >> 24U);
  out_bytes[GAME_INITIAL_STREAK_OFFSET + (size_t)1] = (uint8_t)(streak >> 16U);
  out_bytes[GAME_INITIAL_STREAK_OFFSET + (size_t)2] = (uint8_t)(streak >> 8U);
  out_bytes[GAME_INITIAL_STREAK_OFFSET + (size_t)3] = (uint8_t)streak;
}

static void game_image_build(uint8_t *out_bytes, size_t capacity) {
  game_image_build_seeded(out_bytes, capacity, UINT32_C(0), UINT32_C(0));
}

#endif
