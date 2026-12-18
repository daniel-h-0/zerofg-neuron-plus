/* One loader per process. Never switch to the system loader after a Turnip request. */
#define _GNU_SOURCE
#include "vk_loader.h"
#include "driver_name.h"
#include <dlfcn.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <adrenotools/driver.h>
#include <elf.h>
#include <fcntl.h>

/* An app launch supplies an installed private profile and its own native library
 * directory. ADB-shell tests may use an isolated shell-owned directory instead.
 * The owner of the installed profile still verifies its provenance before launch. */
static int private_dir(char *out, const char *path, int hooks) {
    char exe[PATH_MAX];
    struct stat st;
    if (!path || *path != '/' || strchr(path, ':') || strchr(path, '\n') ||
        !realpath(path, out) || strlen(out) + 130 >= PATH_MAX ||
        stat(out, &st) || !S_ISDIR(st.st_mode) || (st.st_mode & S_IWOTH)) return 0;
    if (geteuid() == 2000 || geteuid() == 0)
        return !strncmp(out, "/data/local/tmp/", 16) && st.st_uid == geteuid();
    if (!hooks) return st.st_uid == geteuid() &&
        (!strncmp(out, "/data/user/", 11) || !strncmp(out, "/data/user_de/", 14) ||
         !strncmp(out, "/data/data/", 11) || !strncmp(out, "/mnt/expand/", 12));
    if (!realpath("/proc/self/exe", exe)) return 0;
    char *end = strrchr(exe, '/');
    if (!end) return 0;
    *end = 0;
    return !strcmp(exe, out);
}

static void *turnip_loader(const char *profile, const char *lib, const char *natives) {
    char dir[PATH_MAX], hooks[PATH_MAX], file[PATH_MAX];
    if (!gpu_driver_name(lib) ||
        !private_dir(dir, profile, 0) || !private_dir(hooks, natives, 1)) return NULL;
    strcat(dir, "/");
    strcpy(file, dir);
    strcat(file, lib);
    int fd=open(file,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return NULL;
    struct stat st;
    Elf64_Ehdr h;
    int valid=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
        !(st.st_mode & S_IWOTH) && st.st_size>0 && st.st_size<=256*1024*1024 &&
        read(fd,&h,sizeof h)==sizeof h && !memcmp(h.e_ident,ELFMAG,SELFMAG) &&
        h.e_ident[EI_CLASS]==ELFCLASS64 && h.e_ident[EI_DATA]==ELFDATA2LSB &&
        h.e_type==ET_DYN && h.e_machine==EM_AARCH64 && h.e_phnum>0 && h.e_phnum<=128 &&
        h.e_phentsize==sizeof(Elf64_Phdr) && h.e_phoff<(uint64_t)st.st_size &&
        h.e_phoff+h.e_phnum*sizeof(Elf64_Phdr)<=(uint64_t)st.st_size;
    close(fd);
    if (!valid) return NULL;
    /* A null temporary directory selects anonymous memory in DD's loader.
     * No priority, mapping or file redirection hooks are requested. */
    return adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM,
                                     NULL, hooks, dir, lib, NULL, NULL);
}
#endif

struct vk_api g_vk;
static void *handle;
static PFN_vkGetInstanceProcAddr resolve;

int vk_loader_open(const char *profile, const char *lib, const char *natives) {
#ifdef __ANDROID__
    handle = profile ? turnip_loader(profile, lib, natives)
                     : dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#else
    (void)lib; (void)natives;
    if (profile) return -1;
    handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
    if (!handle) return -1;
    resolve = (PFN_vkGetInstanceProcAddr)dlsym(handle, "vkGetInstanceProcAddr");
    if (!resolve) return -1;
#define X(n) g_vk.n = (PFN_vk##n)resolve(NULL, "vk" #n);
    VK_GLOBAL_FUNCS(X)
#undef X
    return g_vk.CreateInstance ? 0 : -1;
}
PFN_vkGetInstanceProcAddr vk_loader_gipa(void) { return resolve; }
void vk_loader_load_instance(VkInstance instance) {
#define X(n) g_vk.n = (PFN_vk##n)resolve(instance, "vk" #n);
    VK_INSTANCE_FUNCS(X)
#undef X
}
void vk_loader_load_device(VkDevice device) {
#define X(n) g_vk.n = (PFN_vk##n)g_vk.GetDeviceProcAddr(device, "vk" #n);
    VK_DEVICE_FUNCS(X)
#undef X
}
void vk_loader_close(void) {
    if (handle) dlclose(handle);
    handle = NULL;
    resolve = NULL;
    memset(&g_vk, 0, sizeof g_vk);
}
