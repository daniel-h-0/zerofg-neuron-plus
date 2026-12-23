#pragma once
#include <string.h>

/* Basenames from the installed manager or the APK's standard Android Turnip
 * profiles. Quest wrappers and desktop ICDs need a different loader contract. */
static inline int gpu_driver_name(const char *name) {
    if (!name) return 0;
    const size_t n=strnlen(name,128);
    if (n<14 || n>=128 || strcmp(name+n-3,".so")) return 0;
    if (n==16 && !strncmp(name,"vulkan.ad",9))
        return strspn(name+9,"0123456789")>=2 && strspn(name+9,"0123456789xX")==4;
    return !strncmp(name,"libvulkan",9) && (name[9]=='_' || name[9]=='-') &&
        strspn(name+10,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==n-13;
}
