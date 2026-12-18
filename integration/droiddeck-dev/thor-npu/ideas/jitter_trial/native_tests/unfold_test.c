// Byte-exact cell layout, including unaligned destinations and row tails.
// Guard pages catch vector reads/stores beyond either allocation on ARM.
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "zsr_unfold.h"

struct guarded {
    uint8_t *base, *data;
    size_t span, size, pad;
};

static struct guarded guard(size_t bytes, unsigned pad) {
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    const size_t span = ((bytes + pad + 32 + page - 1) / page + 2) * page;
    uint8_t *base = mmap(NULL, span, PROT_NONE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    assert(base != MAP_FAILED && !mprotect(base + page, span - 2 * page, PROT_READ | PROT_WRITE));
    uint8_t *data = base + span - page - pad - bytes;
    memset(data - 32, 0xa5, 32 + bytes + pad);
    return (struct guarded){base, data, span, bytes, pad};
}

static void release(struct guarded buf) {
    for (int i = 1; i <= 32; i++) assert(buf.data[-i] == 0xa5);
    for (size_t i = 0; i < buf.pad; i++) assert(buf.data[buf.size + i] == 0xa5);
    assert(!munmap(buf.base, buf.span));
}

static void verify(uint32_t side, uint32_t h, uint32_t w, unsigned pad) {
    const size_t n = (size_t)h * w * side * side;
    struct guarded src = guard(n, pad ? 16 - pad : 0), dst = guard(n, pad);
    uint32_t seed = 0x12345678;
    for (size_t i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        src.data[i] = seed >> 24;
    }
    if (side == 3) unfold_zsr15(src.data, h, w, dst.data);
    else unfold_zsr20(src.data, h, w, dst.data);
    for (uint32_t y = 0; y < h * side; y++) {
        for (uint32_t x = 0; x < w * side; x++) {
            const size_t cell = (y / side) * w + x / side;
            const size_t inner = (y % side) * side + x % side;
            assert(dst.data[y * w * side + x] == src.data[cell * side * side + inner]);
        }
    }
    release(src);
    release(dst);
}

int main(void) {
    const unsigned tails[] = {63, 64, 65, 127, 128, 129, 479, 480, 481, 639, 640, 641};
    for (uint32_t side = 3; side <= 4; side++) {
        for (unsigned pad = 0; pad < 16; pad++) {
            for (unsigned w = 1; w <= 40; w++) verify(side, 1, w, pad);
            for (size_t i = 0; i < sizeof(tails) / sizeof(*tails); ++i)
                verify(side, 3, tails[i], pad);
        }
        verify(side, 1080 / side, 1920 / side, 0);
    }
}
