/* Standalone CLI unit test for spirv_jitter.h: reads an input .spv, patches it, writes output .spv. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "spirv_jitter.h"

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_spirv_patch <in.spv> <out.spv> [addr_hex]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("open input"); return 1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || (sz & 3)) { fprintf(stderr, "bad spv size %ld\n", sz); fclose(f); return 1; }
    uint32_t *buf = (uint32_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "read failed\n"); free(buf); fclose(f); return 1;
    }
    fclose(f);

    uint64_t addr = argc >= 4 ? strtoull(argv[3], NULL, 16) : 0x0000000123456780ull;
    struct spv_patch_result r = spv_patch_jitter(buf, (size_t)sz / 4, addr, SPV_PATCH_TES | SPV_PATCH_GEOMETRY);
    printf("file=%s patched=%d has_v=%d has_pos=%d rets=%d err=%d in_words=%zu out_words=%zu\n",
           argv[1], r.patched, r.has_vertex, r.has_position, r.returns_patched, r.error,
           (size_t)sz / 4, r.patched ? r.word_count : (size_t)sz / 4);
    if (r.error) { free(buf); return 3; }

    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror("open output"); free(r.code); free(buf); return 1; }
    size_t len = r.patched ? r.word_count : (size_t)sz / 4;
    int failed = fwrite(r.patched ? r.code : buf, 4, len, o) != len;
    if (fclose(o)) failed = 1;
    free(r.code);
    free(buf);
    if (failed) { fprintf(stderr, "write failed\n"); return 1; }
    return 0;
}
