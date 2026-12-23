/* Exercise function-body parsing with the real build.ps1 -TestSpv output. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail_grow;
static void *try_realloc(void *old, size_t n) {
    return fail_grow ? NULL : realloc(old, n);
}
#define realloc try_realloc
#include "../../layer/spirv_jitter.h"
#undef realloc

static const uint64_t addr = 0x123456780ull;
static int can_patch(const uint32_t *words, size_t n, uint64_t device_address) {
    struct spv_patch_result r = spv_patch_jitter(words, n, device_address, 1);
    if (r.patched) {
        assert(!r.error && r.code && r.returns_patched > 0 && r.word_count > n);
        assert(r.code[3] > words[3]);
    } else {
        assert(!r.code && !r.word_count);
    }
    free(r.code);
    return r.patched;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    uint32_t words[2048];
    size_t n = fread(words, sizeof(*words), 2048, f);
    assert(feof(f) && n >= 5 && n < 2048);
    fclose(f);
    assert(can_patch(words, n, addr));
    assert(!can_patch(words, n, 0));
    assert(!can_patch(words, n, addr + 4));

    /* The shader has one entry point with a single return. Truncated input
     * must never supply a patched module. Use exact allocations under ASan. */
    for (size_t len = 0; len < n; ++len) {
        uint32_t *copy = malloc((len ? len : 1) * sizeof(*words));
        assert(copy);
        memcpy(copy, words, len * sizeof(*words));
        assert(!can_patch(copy, len, addr));
        free(copy);
    }
    size_t entry = 0, ret = 0;
    int body = 0, checked = 0;
    for (size_t i = 5; i < n;) {
        uint32_t word = words[i], wc = word >> 16, op = word & 0xffff;
        assert(wc && wc <= n - i);
        if (op == SPV_OP_ENTRY_POINT) entry = i;
        if (op == SPV_OP_FUNCTION) body = 1;
        if (op == SPV_OP_RETURN) ret = i;
        words[i] = op;
        assert(!can_patch(words, n, addr));
        words[i] = SPV_WORD(op, 0xffff);
        assert(!can_patch(words, n, addr));
        words[i] = word;
        checked += body;
        i += wc;
    }
    assert(checked > 2 && entry && ret);
    uint32_t original_bound = words[3];
    words[3] = (1u << 22) - 1;
    assert(!can_patch(words, n, addr));
    words[3] = original_bound;

    /* A second entry point can bring another stage's Position variable.
     * The layer has no safe entry-point name mapping at module creation. */
    uint32_t more[4096];
    size_t len = words[entry] >> 16;
    memcpy(more, words, entry * 4);
    memcpy(more + entry, words + entry, len * 4);
    memcpy(more + entry + len, words + entry, (n - entry) * 4);
    more[entry + len + 1] = 4; /* Fragment */
    assert(!can_patch(more, n + len, addr));

    /* Force epilogue buffer growth. An allocation failure must leave the
     * original words untouched and no partially patched output exposed. */
    memcpy(more, words, ret * 4);
    more[ret] = SPV_WORD(SPV_OP_RETURN, 1);
    memcpy(more + ret + 1, words + ret, (n - ret) * 4);
    fail_grow = 1;
    assert(!can_patch(more, n + 1, addr));
    fail_grow = 0;
    assert(can_patch(words, n, addr));
    printf("SPIR-V parser passed %zu truncations and %d malformed function lengths\n", n, checked * 2);
    return 0;
}
