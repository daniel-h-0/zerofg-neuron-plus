#ifndef ZSR_UNFOLD_H
#define ZSR_UNFOLD_H
#include <stdint.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
/* Fast cell unfold: [ch, cw, 9] -> [ch*3, cw*3] (ZeroSR15) or [ch, cw, 16] -> [ch*4, cw*4] (ZeroSR20) */
static inline void unfold_zsr15(const uint8_t* src, uint32_t ch, uint32_t cw, uint8_t* dst) {
    const uint32_t ow = cw * 3;
    for (uint32_t cy = 0; cy < ch; cy++) {
        const uint8_t* sp = src + (size_t)cy * cw * 9;
        uint8_t* d0 = dst + (size_t)(cy * 3 + 0) * ow;
        uint8_t* d1 = dst + (size_t)(cy * 3 + 1) * ow;
        uint8_t* d2 = dst + (size_t)(cy * 3 + 2) * ow;
        uint32_t cx = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
        // 16 cells contain 48 triplets. Deinterleave each triplet, then
        // gather every third triplet into a row. No read crosses the row.
        const uint8x16_t row0 = {0,3,6,9,12,15,18,21,24,27,30,33,36,39,42,45};
        for (; cx + 16 <= cw; cx += 16) {
            const uint8x16x3_t x = vld3q_u8(sp), y = vld3q_u8(sp+48), z = vld3q_u8(sp+96);
            uint8x16x3_t a, b, c;
            for (int k=0;k<3;k++) {
                const uint8x16x3_t table = {{x.val[k],y.val[k],z.val[k]}};
                a.val[k] = vqtbl3q_u8(table,row0);
                b.val[k] = vqtbl3q_u8(table,vaddq_u8(row0,vdupq_n_u8(1)));
                c.val[k] = vqtbl3q_u8(table,vaddq_u8(row0,vdupq_n_u8(2)));
            }
            vst3q_u8(d0,a); vst3q_u8(d1,b); vst3q_u8(d2,c);
            d0+=48; d1+=48; d2+=48; sp+=144;
        }
#endif
        for (; cx < cw; cx++) {
            d0[0] = sp[0]; d0[1] = sp[1]; d0[2] = sp[2];
            d1[0] = sp[3]; d1[1] = sp[4]; d1[2] = sp[5];
            d2[0] = sp[6]; d2[1] = sp[7]; d2[2] = sp[8];
            sp += 9; d0 += 3; d1 += 3; d2 += 3;
        }
    }
}

static inline void unfold_zsr20(const uint8_t* src, uint32_t ch, uint32_t cw, uint8_t* dst) {
    const uint32_t ow = cw * 4;
    for (uint32_t cy = 0; cy < ch; cy++) {
        const uint8_t* sp = src + (size_t)cy * cw * 16;
        uint32_t* d0 = (uint32_t*)(dst + (size_t)(cy * 4 + 0) * ow);
        uint32_t* d1 = (uint32_t*)(dst + (size_t)(cy * 4 + 1) * ow);
        uint32_t* d2 = (uint32_t*)(dst + (size_t)(cy * 4 + 2) * ow);
        uint32_t* d3 = (uint32_t*)(dst + (size_t)(cy * 4 + 3) * ow);
        for (uint32_t cx = 0; cx < cw; cx++) {
            uint32_t w0, w1, w2, w3;
            memcpy(&w0, sp + 0, 4);
            memcpy(&w1, sp + 4, 4);
            memcpy(&w2, sp + 8, 4);
            memcpy(&w3, sp + 12, 4);
            d0[cx] = w0; d1[cx] = w1; d2[cx] = w2; d3[cx] = w3;
            sp += 16;
        }
    }
}

#endif
