// Reference for the Lab 13 Grid Lite worker at general resolutions.
// One luma byte per source pixel enters. Eight interleaved bytes per
// pixel leave the second PReLU. Mirror padding applies before BOTH
// convolutions. The compositor applies the continuous projection.
// g++ -std=c++17 -O3 -march=native -ffp-contract=off grid_features.cpp -o grid_features
#include "../npu_sr/grid_q8.h"
#define ZSR_NPU_NO_CLIENT
#include "../npu_sr/zsr_npu_proto.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

struct Encoding { float scale; int offset; };
using Plane = std::vector<uint8_t>;

static uint8_t encode(float value, Encoding q) {
    return uint8_t(std::clamp(int(std::nearbyint(value / q.scale)) - q.offset, 0, 255));
}

template<int In>
static void layer(const Plane& src, Plane& dst, int w, int h,
                  Encoding input, Encoding conv, Encoding activation, Encoding slope,
                  const int8_t (&weight)[9*In*8], const float (&scales)[8],
                  const uint8_t (&alpha)[8]) {
    // Bit-exact lookup for the two quantization steps of the PReLU.
    uint8_t lut[8][256];
    for (int k=0; k<8; k++) {
        const float a = slope.scale * (int(alpha[k]) + slope.offset);
        for (int i=0; i<256; i++) {
            const float t = (i + conv.offset) * conv.scale;
            lut[k][i] = encode(t < 0 ? t * a : t, activation);
        }
    }
    for (int y=0; y<h; y++) for (int x=0; x<w; x++) {
        int sums[8]{};
        for (int j=0; j<3; j++) for (int i=0; i<3; i++) {
            const int p = (std::clamp(y+j-1, 0, h-1)*w + std::clamp(x+i-1, 0, w-1))*In;
            for (int ch=0; ch<In; ch++) {
                int v = int(src[p+ch]) + input.offset;
                const auto* coeff = &weight[((j*3+i)*In+ch)*8];
                for (int k=0; k<8; k++) sums[k] += v * coeff[k];
            }
        }
        for (int k=0; k<8; k++)
            dst[(y*w+x)*8+k] = lut[k][encode(sums[k] * (input.scale * scales[k]), conv)];
    }
}

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "grid_features W H OW OH < input.u8 > features.u8\n");
        return 2;
    }
    int dims[4]{};
    for (int i=0; i<4; i++) {
        const char* s = argv[i+1];
        const char* end = s + std::strlen(s);
        auto parsed = std::from_chars(s, end, dims[i]);
        if (parsed.ec != std::errc{} || parsed.ptr != end || dims[i] < 1) return 2;
    }
    auto [w,h,ow,oh] = dims;
    if (zsr_side(w,h,ow,oh) != ZSR_FEATURES) {
        std::fprintf(stderr, "expected a general Grid size, excluding both 1080p specialists\n");
        return 2;
    }
    Plane input(w*h), hidden(w*h*8), features(w*h*8);
    size_t n;
    bool any = false;
    while ((n = std::fread(input.data(), 1, input.size(), stdin))) {
        if (n != input.size()) return 1;
        layer<1>(input, hidden, w,h, {1.f/255.f, 0}, {GRID_CONV0}, {GRID_ACT0},
                 {GRID_SLOPE0}, kGridW0, kGridS0, kGridA0);
        layer<8>(hidden, features, w,h, {GRID_ACT0}, {GRID_CONV1}, {GRID_ACT1},
                 {GRID_SLOPE1}, kGridW1, kGridS1, kGridA1);
        if (std::fwrite(features.data(), 1, features.size(), stdout) != features.size()) return 1;
        any = true;
    }
    return !any || std::ferror(stdin) || std::fflush(stdout);
}
