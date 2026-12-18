// Compile-only check of the arm64 C++ parameter block consumed by DD's hooks.
#include <cstddef>
#include <adrenotools/driver.h>
#include "src/hook/hook_impl_params.h"
static_assert(ADRENOTOOLS_DRIVER_CUSTOM == 1);
static_assert(sizeof(std::string) == 24);
static_assert(offsetof(HookImplParams, featureFlags) == 0);
static_assert(offsetof(HookImplParams, hookLibDir) == 0x20);
static_assert(offsetof(HookImplParams, customDriverDir) == 0x38);
static_assert(offsetof(HookImplParams, customDriverName) == 0x50);
