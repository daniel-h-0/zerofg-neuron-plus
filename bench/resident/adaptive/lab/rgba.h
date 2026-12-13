// Shared endpoint conversion for the desktop testbed and its sequence exporter.
#pragma once
#include <cstdint>
#include <vector>

namespace neuron_lab {
constexpr uint32_t expand(uint32_t c) { return (c * 1023 + 127) / 255; }
constexpr uint32_t reduce10(uint32_t c) { return ((c & 1023) * 255 + 511) / 1023; }
constexpr bool roundtrip() {
    for (unsigned v = 0; v < 256; ++v)
        if (v != reduce10(expand(v))) return false;
    return true;
}
static_assert(roundtrip());

inline void unpack(int pixels, const uint32_t* words, uint8_t* rgba) {
    for (int k = 0; k < pixels; ++k, rgba += 4) {
        const auto v = words[k];
        rgba[0] = uint8_t(reduce10(v));
        rgba[1] = uint8_t(reduce10(v >> 10));
        rgba[2] = uint8_t(reduce10(v >> 20));
        rgba[3] = 255;
    }
}

inline void pack(int pixels, const uint8_t* rgba, std::vector<uint32_t>& words) {
    words.resize(pixels);
    for (auto& pixel : words) {
        pixel = 0xc0000000u | expand(rgba[0]) | (expand(rgba[1]) << 10) | (expand(rgba[2]) << 20);
        rgba += 4;
    }
}
} // namespace neuron_lab
