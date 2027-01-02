// Host lab exchange between a frame-pair estimator and a causal upscaler.
// Little-endian, one record per consecutive pair, starting with frames 0 and 1.
// The samples map a point in the NEWER input back to the OLDER input, in
// sixteenths of an input pixel. Grid centers are (16+32*i,16+32*j), even
// in the partial last row. No dependence on an interpolation timestamp.
#pragma once
#include <cstdint>
#include <cstddef>

namespace motion_pair {
constexpr unsigned camera = 1, local = 2, reset = 4;
constexpr int width = 1280, height = 720;
constexpr int columns = (width+31)/32, rows = (height+31)/32;
struct Sample { int16_t dx, dy, camera_x, camera_y; };
struct Record {
    uint32_t magic = 0x314d535a, w = width, h = height, index = 0;
    uint32_t flags = 0, first = 0, second = 0, reserved = 0;
    Sample grid[rows][columns]{};

    bool matches(unsigned frame, uint32_t a, uint32_t b) const {
        return magic==0x314d535a && w==width && h==height && frame && index==frame &&
               first==a && second==b && !reserved && !(flags & ~(local|camera|reset)) &&
               (!(flags & reset) || flags==reset);
    }
};
static_assert(sizeof(Record)==32+rows*columns*8 && offsetof(Record,grid)==32);

// Detect stale, reordered or differently decoded frames during offline replay.
inline uint32_t checksum(const unsigned char* data) {
    uint32_t h = 2166136261u;
    for (int i=0; i<width*height*4; ++i) h = (h ^ data[i])*16777619u;
    return h;
}
}
