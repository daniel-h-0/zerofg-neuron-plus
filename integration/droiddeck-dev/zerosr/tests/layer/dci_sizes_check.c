/* Checks jitter_dci_sizes.h, the table of VkDeviceCreateInfo extension
 * structure sizes the layer uses to copy an application's feature list.
 *
 * Compile it against the NDK headers the layer is built with: every table
 * entry is then a compile-checked sizeof, and every size the generator
 * computed from vk.xml for those structures must equal sizeof.
 * Compile it again with -DJT_DCI_NEWER_HEADER against a newer Vulkan header
 * set that defines the structures the NDK header lacks: the numeric entries
 * the layer carries for those must then equal sizeof and the sType value.
 * -DJT_DCI_STATIC turns every row into a static assertion and needs no C
 * library, for targets that cannot run here (aarch64 glibc or Android, MSVC).
 *
 *   cc -std=c11 -I"$b/include" dci_sizes_check.c -o check && ./check
 *   cc -std=c11 -DJT_DCI_NEWER_HEADER -I<Vulkan-Headers>/include dci_sizes_check.c -o check2 && ./check2
 *   clang --target=aarch64-linux-gnu -ffreestanding -fsyntax-only -DJT_DCI_STATIC -I"$b/include" dci_sizes_check.c
 */
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "../../layer/jitter_dci_sizes.h"

#ifdef JT_DCI_STATIC

#define JT_DCI_SIZES_VERIFY
#define JT_DCI_KEPT(T, E, V, S) _Static_assert(sizeof(T) == S && (uint32_t)(E) == V, #T);
#ifdef JT_DCI_NEWER_HEADER
#define JT_DCI_REGISTRY(T, E, V, S) _Static_assert(sizeof(T) == S && (uint32_t)(E) == V, #T);
#else
#define JT_DCI_REGISTRY(T, E, V, S)
#endif
#include "../../layer/jitter_dci_sizes.h"
int main(void) { return 0; }

#else

#include <stdio.h>

static unsigned rows, bad;

static void row(const char *type, uint32_t stype, uint32_t want_stype, size_t size, uint32_t want_size) {
    rows++;
    if (stype != want_stype || size != want_size) {
        printf("MISMATCH %s: sType %u, table %u; sizeof %zu, table %u\n", type, (unsigned)stype,
               (unsigned)want_stype, size, (unsigned)want_size);
        bad++;
    }
}

#ifdef JT_DCI_NEWER_HEADER
static int in_table(uint32_t stype, uint32_t size) {
    for (size_t i = 0; i < sizeof(jt_dci_sizes) / sizeof(jt_dci_sizes[0]); i++)
        if (jt_dci_sizes[i].stype == stype) return jt_dci_sizes[i].size == size;
    return 0;
}
#endif

static void verify(void) {
#define JT_DCI_SIZES_VERIFY
#define JT_DCI_KEPT(T, E, V, S) row(#T, (uint32_t)(E), V, sizeof(T), S);
#ifdef JT_DCI_NEWER_HEADER
#define JT_DCI_REGISTRY(T, E, V, S) row(#T, (uint32_t)(E), V, sizeof(T), S); \
    if (!in_table(V, S)) { printf("MISSING from table: %s\n", #T); bad++; }
#else
#define JT_DCI_REGISTRY(T, E, V, S)
#endif
#include "../../layer/jitter_dci_sizes.h"
}

int main(void) {
    size_t n = sizeof(jt_dci_sizes) / sizeof(jt_dci_sizes[0]);
    for (size_t i = 0; i < n; i++) {
        if (!jt_dci_sizes[i].size || jt_dci_sizes[i].size % 4) { printf("BAD size at %zu\n", i); bad++; }
        for (size_t k = i + 1; k < n; k++)
            if (jt_dci_sizes[i].stype == jt_dci_sizes[k].stype) { printf("DUPLICATE sType %u\n", (unsigned)jt_dci_sizes[i].stype); bad++; }
    }
    verify();
    printf("%zu table entries, %u generator sizes compared with sizeof (%s, VK_HEADER_VERSION %d), %u mismatches\n",
           n, rows, sizeof(void *) == 8 ? "64-bit" : "32-bit", VK_HEADER_VERSION, bad);
    return bad ? 1 : 0;
}

#endif
