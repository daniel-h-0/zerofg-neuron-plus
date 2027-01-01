// Linux fixture with the NDK's values. Android builds include the real header.
#pragma once
#include <stdint.h>
struct AHardwareBuffer_Desc {
    uint32_t width, height, layers, format;
    uint64_t usage;
    uint32_t stride;
};
// A mock plane owns the file behind it. Tests without one leave it closed.
struct AHardwareBuffer { int fd = -1; AHardwareBuffer_Desc desc{}; };
enum {
    AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM = 1,
    AHARDWAREBUFFER_USAGE_CPU_READ_RARELY = 2,
    AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY = 32,
    AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE = 256,
    AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT = 512,
    AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT = 16384,
};
int AHardwareBuffer_sendHandleToUnixSocket(AHardwareBuffer *, int);
inline void AHardwareBuffer_describe(const AHardwareBuffer *buffer, AHardwareBuffer_Desc *out) { *out = buffer->desc; }
inline void AHardwareBuffer_release(AHardwareBuffer *) {}  // the mock keeps its planes
