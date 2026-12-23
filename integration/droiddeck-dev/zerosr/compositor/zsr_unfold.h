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
        // Load 16 cells as nine contiguous vectors. Each table lookup
        // produces 16 adjacent bytes of a row, ready for a plain store.
        // For index iRG, output column x = 16*G + lane selects source byte
        // 9*(x/3) + 3*R + x%3, relative to its table's first byte.
        // Table t4K spans vectors K..K+3. x0 and x2 need only three.
        const uint8x16_t i00 = {0,1,2,9,10,11,18,19,20,27,28,29,36,37,38,45};
        const uint8x16_t i01 = {14,15,22,23,24,31,32,33,40,41,42,49,50,51,58,59};
        const uint8x16_t i02 = {12,19,20,21,28,29,30,37,38,39,46,47,48,55,56,57};
        const uint8x16_t i10 = {3,4,5,12,13,14,21,22,23,30,31,32,39,40,41,48};
        const uint8x16_t i11 = {1,2,9,10,11,18,19,20,27,28,29,36,37,38,45,46};
        const uint8x16_t i12 = {15,22,23,24,31,32,33,40,41,42,49,50,51,58,59,60};
        const uint8x16_t i20 = {6,7,8,15,16,17,24,25,26,33,34,35,42,43,44,51};
        const uint8x16_t i21 = {4,5,12,13,14,21,22,23,30,31,32,39,40,41,48,49};
        const uint8x16_t i22 = {2,9,10,11,18,19,20,27,28,29,36,37,38,45,46,47};
        for (; cx + 16 <= cw; cx += 16) {
            const uint8x16x3_t x0 = vld1q_u8_x3(sp + 0);
            const uint8x16x3_t x1 = vld1q_u8_x3(sp + 48);
            const uint8x16x3_t x2 = vld1q_u8_x3(sp + 96);
            const uint8x16x4_t t40 = {{x0.val[0], x0.val[1], x0.val[2], x1.val[0]}};
            const uint8x16x4_t t42 = {{x0.val[2], x1.val[0], x1.val[1], x1.val[2]}};
            const uint8x16x4_t t43 = {{x1.val[0], x1.val[1], x1.val[2], x2.val[0]}};
            const uint8x16x4_t t45 = {{x1.val[2], x2.val[0], x2.val[1], x2.val[2]}};
            vst1q_u8(d0 + 0, vqtbl3q_u8(x0, i00));
            vst1q_u8(d0 + 16, vqtbl4q_u8(t42, i01));
            vst1q_u8(d0 + 32, vqtbl4q_u8(t45, i02));
            vst1q_u8(d1 + 0, vqtbl4q_u8(t40, i10));
            vst1q_u8(d1 + 16, vqtbl4q_u8(t43, i11));
            vst1q_u8(d1 + 32, vqtbl4q_u8(t45, i12));
            vst1q_u8(d2 + 0, vqtbl4q_u8(t40, i20));
            vst1q_u8(d2 + 16, vqtbl4q_u8(t43, i21));
            vst1q_u8(d2 + 32, vqtbl3q_u8(x2, i22));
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
    // A cell row is four bytes. Byte arrays preserve unaligned destinations
    // while allowing the compiler to deinterleave multiple cells at once.
    typedef uint8_t cell_row[4];
    const uint32_t ow = cw * 4;
    for (uint32_t cy = 0; cy < ch; cy++) {
        const uint8_t* sp = src + (size_t)cy * cw * 16;
        cell_row* d0 = (cell_row*)(dst + (size_t)(cy * 4 + 0) * ow);
        cell_row* d1 = (cell_row*)(dst + (size_t)(cy * 4 + 1) * ow);
        cell_row* d2 = (cell_row*)(dst + (size_t)(cy * 4 + 2) * ow);
        cell_row* d3 = (cell_row*)(dst + (size_t)(cy * 4 + 3) * ow);
        for (uint32_t cx = 0; cx < cw; cx++) {
            uint32_t w0, w1, w2, w3;
            memcpy(&w0, sp + 0, 4);
            memcpy(&w1, sp + 4, 4);
            memcpy(&w2, sp + 8, 4);
            memcpy(&w3, sp + 12, 4);
            memcpy(d0[cx], &w0, 4);
            memcpy(d1[cx], &w1, 4);
            memcpy(d2[cx], &w2, 4);
            memcpy(d3[cx], &w3, 4);
            sp += 16;
        }
    }
}

#endif
