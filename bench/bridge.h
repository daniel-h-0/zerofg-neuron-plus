#pragma once

#include "replay.h"
#include <stdexcept>
#include <string>

inline void check(bool ok, const char* problem) {
    if (!ok) throw std::runtime_error(problem);
}

struct AHardwareBuffer;

// Keep the FastRPC headers out of the Vulkan client.
class Bridge {
    uint64_t handle{};
    void* mem[2]{};
    bool mapped[2]{};
public:
    int fd[2]{-1, -1};
    AHardwareBuffer* hardware[2]{};

    void open(bool ahb, bool nominal, bool levelOnly = false);
    int level(int variant, const uint8_t* input, int n, uint8_t* output, int m);
    void prime(int slot, const Replay& r);
    double run(int slot, const Replay& r, int flags, uint8_t* input, uint8_t* output);
    int close();
    ~Bridge() { close(); }
};
