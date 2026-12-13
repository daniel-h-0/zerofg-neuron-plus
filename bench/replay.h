#pragma once

#include <stdint.h>
#include <string.h>

constexpr int pairs = 4;
constexpr int capacity = 2 * 1024 * 1024;

// Keep IDs stable for the client and the DSP. The direct level test uses
// separate sequence parameters, never the timed replay mappings.
enum LevelVariant { Scalar, IEEE, QFloat, Guarded, Raw, Guarded900, LevelCount };
constexpr const char* levelNames[] = {"level", "level-ieee", "level-qfloat",
                                      "level-fast", "level-raw", "level-900"};
static_assert(sizeof(levelNames) / sizeof(*levelNames) == LevelCount);

// The mock and DSP have the same contract. No estimation here.
struct Replay {
    uint8_t* luma;
    uint8_t* fields;
    int input, output;

    bool matches(const uint8_t* src, bool verify) const {
        if (verify) return memcmp(src, luma, input) == 0;
        for (int i = 0; i < input; i += 4096) {
            if (src[i] != luma[i] || src[i+1] != luma[i+1]) return false;
        }
        return true;
    }
};
