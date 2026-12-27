// Ratio-conditioned int8 kernels for the linear-luma HTP graph. This work
// runs on connection, off the render thread. Coefficients and quantization
// metadata stay alive until the QNN context is released.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "knot_weights.h"

struct KnotModel {
    static constexpr int first_channels = KNOT_FIRST;
    static constexpr int channels = 16;
    static constexpr int side = KNOT_SIDE;
    static constexpr int term_count = sizeof(kKnotHead) / sizeof(kKnotHead[0]);
    static_assert(term_count == 4 || term_count == 6);
    static_assert(first_channels >= channels && side % 2 == 1);
    static_assert(KNOT_DEPTH == 3, "HTP expects three hidden layers");
    static constexpr float range = .31f;
    static constexpr float spans[KNOT_DEPTH] = {.368f, .283f, .236f};

    template<int Rows, int Out> struct Kernel {
        float scale[Out]{};
        int8_t weights[Rows][Out]{};

        // The first layer sees luma directly. Force each integer filter's
        // spatial sum to zero, adjusting the least costly entries first.
        // This keeps any constant input neutral even after quantization.
        void quantize(const float (&w)[Rows][Out], bool center) {
            for (int c = 0; c < Out; ++c) {
                float peak = 1.e-7f;
                for (auto& row : w) peak = std::max(peak, std::abs(row[c]));
                scale[c] = peak/127;
                int sum = 0;
                for (int i = 0; i < Rows; ++i) {
                    weights[i][c] = int8_t(std::nearbyint(w[i][c]/scale[c]));
                    sum += weights[i][c];
                }
                while (center && sum) {
                    const int sign = sum > 0 ? 1 : -1;
                    int best = 0;
                    float error = -1.e9f;
                    for (int i = 0; i < Rows; ++i) {
                        const int v = weights[i][c];
                        const float delta = sign * (v - w[i][c]/scale[c]);
                        if (v*sign > -127 && delta > error) {
                            best = i;
                            error = delta;
                        }
                    }
                    weights[best][c] -= sign;
                    sum -= sign;
                }
            }
        }
    };

    struct Slope {
        float scale = 0;
        int offset = 0;
        uint8_t values[first_channels]{};
        float peak = 0;
        template<int N> void set(const float (&s)[N]) {
            static_assert(N <= first_channels);
            peak = 0;
            float lo = 0, hi = 1.e-7f;
            for (float v : s) { lo = std::min(lo,v); hi = std::max(hi,v); }
            scale = (hi-lo)/255;
            offset = int(std::nearbyint(lo/scale));
            for (int i = 0; i < N; ++i) {
                values[i] = std::clamp(int(std::nearbyint(s[i]/scale))-offset, 0, 255);
                peak = std::max(peak, (values[i]+offset)*scale);
            }
        }
    };

    Kernel<side*side, first_channels> first;
    Kernel<9*first_channels, channels> second;
    Kernel<9*channels, channels> third;
    Kernel<channels, 4> head;
    Slope slope[KNOT_DEPTH];

    struct Encoding {
        float scale;
        int offset;
    };
    static constexpr Encoding output{range/127, -128};
    static constexpr Encoding conv(int i) { return {2*spans[i]/255, -128}; }
    Encoding activation(int i) const {
        const float low = -spans[i]*slope[i].peak;
        const float step = (spans[i]-low)/255;
        return {step, int(std::nearbyint(low/step))};
    }

    // PReLU is positively homogeneous. Normalize the hidden filters for a
    // common activation range, then restore each gain on the corresponding
    // inputs of the next layer. The final layer emits physical luma deltas.
    template<int In, int Rows, int Out>
    static void fold(Kernel<Rows,Out>& kernel, const float (&w)[term_count][Rows][Out],
                     const float* terms, const float* previous, float* gains) {
        float v[Rows][Out];
        for (int c = 0; c < Out; ++c) {
            float norm = 0;
            for (int i = 0; i < Rows; ++i) {
                float z = w[0][i][c];
                for (int j = 1; j < term_count; ++j) z += terms[j]*w[j][i][c];
                if (previous) z *= previous[i%In];
                v[i][c] = z;
                norm += z*z;
            }
            if (gains) {
                gains[c] = std::sqrt(std::max(norm, 1.e-12f));
                for (int i = 0; i < Rows; ++i) v[i][c] /= gains[c];
            }
        }
        kernel.quantize(v, !previous);
    }

    void prepare(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, int pct) {
        float x = std::max(.25f, float(w)/ow), y = std::max(.25f, float(h)/oh);
        // The two extra coefficients curve the scale response between
        // endpoints. Fold once per graph, keeping each HTP tensor unchanged.
        float tx = 1-x*x, ty = 1-y*y, avg = .5f*(tx+ty);
        float bow = 4.f*avg*(1.f-avg);
        float terms[] = {1, tx, ty, pct*.01f*std::min(1.f, 10*(1-std::min(x,y))),
                         bow, bow*(2.f*avg-1.f)};
        // A normalization gain belongs to one input channel of the next
        // layer. Wrap the previous gains at that input width.
        float a[first_channels], b[channels], c[channels];
        fold<1>(first, kKnotW0, terms, nullptr, a);
        fold<first_channels>(second, kKnotW1, terms, a, b);
        fold<channels>(third, kKnotW2, terms, b, c);
        fold<channels>(head, kKnotHead, terms, c, nullptr);
        slope[0].set(kSlope0);
        slope[1].set(kSlope1);
        slope[2].set(kSlope2);
    }
};
