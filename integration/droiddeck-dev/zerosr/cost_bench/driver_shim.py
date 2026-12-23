"""shim.py OUT_DIR BIN…: libvulkan.so that sends every call of the BINs to the Turnip driver named by $TURNIP, as DroidDeck's compositor loads it."""
import subprocess,sys,os
NB = os.environ["NDK_BIN"] + "/"   # …/toolchains/llvm/prebuilt/linux-x86_64/bin
d=sys.argv[1]; os.makedirs(d,exist_ok=True)
n=sorted({l.split()[-1] for b in sys.argv[2:] for l in subprocess.run([NB+"llvm-nm","-D","--undefined-only",b],capture_output=True,text=True).stdout.splitlines() if l.split()[-1].startswith("vk")})
s='''#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void (*fn)(void); typedef fn (*gipa_t)(void *, const char *);
struct mod { uint32_t tag; uint16_t a, b; const char *id, *name, *author; struct { int (*open)(const struct mod *, const char *, void **); } *methods; };
struct dev { uint32_t tag, version; void *module; uint64_t reserved[12]; void *close; void *enum_ext, *create; gipa_t gipa; };
static struct dev *D; static void *I; static fn p[%d];
static const char *const N[] = {%s};
__attribute__((constructor)) static void init(void) {
    void *h = dlopen(getenv("TURNIP"), RTLD_NOW); if (!h) { fprintf(stderr, "turnip: %%s\\n", dlerror()); exit(9); }
    struct mod *m = dlsym(h, "HMI"); if (!m || m->methods->open(m, "vk0", (void **)&D)) { fprintf(stderr, "turnip: no device\\n"); exit(9); }
}
static fn get(int i) {
    if (!strcmp(N[i], "vkCreateInstance")) return (fn)D->create;
    if (!strcmp(N[i], "vkGetInstanceProcAddr")) return (fn)D->gipa;
    fn f = D->gipa(I, N[i]); if (!f) { fprintf(stderr, "turnip: no %%s\\n", N[i]); exit(9); } return f;
}
''' % (len(n), ", ".join('"%s"'%x for x in n))
s+='''__attribute__((used)) void *pick(int i) { if (!p[i]) p[i] = get(i); return p[i]; }
int vkCreateInstance(const void *a, const void *b, void **c) { int r = ((int (*)(const void *, const void *, void **))D->create)(a, b, c); I = *c; return r; }
'''
for i,x in enumerate(n):
    if x=="vkCreateInstance": continue
    s+=f'__attribute__((naked)) void {x}(void) {{ __asm__("sub sp, sp, #80\\n stp x0, x1, [sp]\\n stp x2, x3, [sp, #16]\\n stp x4, x5, [sp, #32]\\n stp x6, x7, [sp, #48]\\n stp x29, x30, [sp, #64]\\n mov w0, #{i}\\n bl pick\\n mov x16, x0\\n ldp x0, x1, [sp]\\n ldp x2, x3, [sp, #16]\\n ldp x4, x5, [sp, #32]\\n ldp x6, x7, [sp, #48]\\n ldp x29, x30, [sp, #64]\\n add sp, sp, #80\\n br x16"); }}\n'
open(d+"/shim.c","w").write(s)
subprocess.run([NB+"aarch64-linux-android33-clang","-shared","-fPIC","-O1","-o",d+"/libvulkan.so",d+"/shim.c","-ldl","-Wl,-soname,libvulkan.so"],check=True); print(len(n),"entry points")
