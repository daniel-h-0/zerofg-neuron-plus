// Offline reference for the actual quantized kernels and scale/offsets.
// One unsigned luma byte per input pixel to four correction bytes in NHWC
// order. Saturate at every graph boundary. HTP may fuse or round differently.
// g++ -O3 -march=native -ffp-contract=off -std=c++17 knots_ref.cpp -o ref
// Use -march=native only on the replay host. Omit it for the portable reference.
// Keep -ffp-contract=off in both builds. Fused operations change a few bytes.
// ./ref 1152 648 1920 1080 0 < luma.u8 > knots.rgba
#include "../npu_sr/knot_model.h"
#define ZSR_NPU_NO_CLIENT
#include "../npu_sr/zsr_npu_proto.h"
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <vector>

using Plane = std::vector<uint8_t>;
using Encoding = KnotModel::Encoding;

static uint8_t encode(float x, Encoding e) {
    return uint8_t(std::clamp(int(std::nearbyint(x/e.scale))-e.offset, 0, 255));
}

// Inclusive symmetric padding on the input plane, matching QNN mirror.
// zsr_side guarantees at least 64 samples, more than the largest radius.
static int mirror(int i, int n) {
    return i < 0 ? -1-i : (i >= n ? 2*n-1-i : i);
}

template<int K, int In, int Out>
static Plane convolution(const Plane& src, int w, int h, Encoding in, Encoding out,
                         const KnotModel::Kernel<K*K*In,Out>& filter) {
    Plane result(w*h*Out);
    for (int y=0; y<h; y++) for (int x=0; x<w; x++) {
        int acc[Out]{};
        // Mirror the luma plane at its edges. Pad the hidden planes with
        // zero in decoded units, as in the HTP convolution.
        for (int dy=0; dy<K; dy++) for (int dx=0; dx<K; dx++) {
            const int sx = x+dx-K/2, sy = y+dy-K/2;
            if (In > 1 && (sx < 0 || sy < 0 || sx >= w || sy >= h)) continue;
            const int j = mirror(sy,h);
            const int i = mirror(sx,w);
            for (int c=0; c<In; c++) {
                const int v = int(src[(j*w+i)*In+c]) + in.offset;
                const auto& row = filter.weights[(dy*K+dx)*In+c];
                for (int k=0; k<Out; k++) acc[k] += v*row[k];
            }
        }
        for (int k=0; k<Out; k++)
            result[(y*w+x)*Out+k] = encode(acc[k]*(in.scale*filter.scale[k]), out);
    }
    return result;
}

#if defined(__AVX512VNNI__)
#include <immintrin.h>

// Keep the float operations in encode() order after the full integer dot product.
static inline void store16(uint8_t* dest, __m512i sum, const float* scale, Encoding out) {
    auto value = _mm512_mul_ps(_mm512_cvtepi32_ps(sum), _mm512_load_ps(scale));
    auto q = _mm512_cvtps_epi32(_mm512_div_ps(value, _mm512_set1_ps(out.scale)));
    q = _mm512_max_epi32(_mm512_setzero_si512(), _mm512_sub_epi32(q, _mm512_set1_epi32(out.offset)));
    _mm512_mask_cvtusepi32_storeu_epi8(dest, 0xffff, q);
}

// Each 4-byte word holds adjacent luma samples from one row. The unused
// coefficients on a short final word are zero. Pad the row to allow
// complete, unaligned word reads even at the rightmost output.
template<int K, int Out>
static Plane initial(const Plane& src, int w, int h, Encoding out, const KnotModel::Kernel<K*K,Out>& filter) {
    static_assert(Out % 16 == 0);
    constexpr int blocks = Out/16, step = 6, words = (K+3)/4;
    struct alignas(64) Pack { int8_t bytes[16][4]; };
    Pack kernels[K][words][blocks]{};
    alignas(64) float scale[Out];
    for (int c=0; c<Out; ++c) {
        for (int j=0; j<K; ++j) for (int i=0; i<K; ++i)
            kernels[j][i/4][c/16].bytes[c%16][i%4] = filter.weights[j*K+i][c];
        scale[c] = (1.f/255) * filter.scale[c];
    }
    const int stride = w + 4*words - 1 + step;
    Plane padded(h*stride), result(w*h*Out);
    for (int y=0; y<h; ++y) {
        for (int x=0; x<w+K-1; ++x) padded[y*stride+x]=src[y*w+mirror(x-K/2,w)];
    }
    for (int y=0; y<h; ++y) {
        const uint8_t* rows[K];
        for (int j=0; j<K; ++j) rows[j] = padded.data() + mirror(y+j-K/2,h)*stride;
        for (int x=0; x<w; x+=step) {
            __m512i sum[step][blocks]{};
            for (int j=0; j<K; ++j) for (int i=0; i<words; ++i) {
                __m512i coeff[blocks];
                for (int b=0; b<blocks; ++b) coeff[b] = _mm512_load_si512(&kernels[j][i][b]);
                for (int s=0; s<step; ++s) {
                    int four;
                    std::memcpy(&four, rows[j]+x+s+i*4, 4);
                    for (int b=0; b<blocks; ++b)
                        sum[s][b] = _mm512_dpbusd_epi32(sum[s][b], _mm512_set1_epi32(four), coeff[b]);
                }
            }
            for (int s=0; s<step && x+s<w; ++s) for (int b=0; b<blocks; ++b) {
                store16(result.data()+(y*w+x+s)*Out+16*b, sum[s][b], scale+16*b, out);
            }
        }
    }
    return result;
}

// Optional host replay path. A byte dot product combines four input
// channels into each of sixteen 32-bit output lanes. There is no rounding
// or saturation before the full integer sum. Keep the float operations
// in the same order as encode() and convolution().
template<int In, int C>
static Plane hidden(const Plane& src, int w, int h, Encoding in, Encoding out,
                    const KnotModel::Kernel<9*In,C>& filter) {
    static_assert(In % 4 == 0 && C % 16 == 0);
    constexpr int blocks = C/16, step = 6;
    struct alignas(64) Pack { int8_t bytes[16][4]; };
    Pack weights[9][In/4][blocks]{};
    alignas(64) int bias[C]{};
    alignas(64) float scale[C];
    for (int k=0; k<C; ++k) {
        for (int j=0; j<9*In; ++j) {
            int8_t v = filter.weights[j][k];
            weights[j/In][j%In/4][k/16].bytes[k%16][j%4] = v;
            bias[k] += v*in.offset;
        }
        scale[k] = in.scale*filter.scale[k];
    }
    // Three rows suffice. The halo and last short block read encoded zero.
    Plane rows[3], result(w*h*C);
    for (auto& row : rows) row.assign((w+step+1)*In, uint8_t(-in.offset));
    std::memcpy(rows[1].data()+In, src.data(), w*In);
    for (int y=0; y<h; ++y) {
        if (y+1<h) std::memcpy(rows[2].data()+In, src.data()+(y+1)*w*In, w*In);
        else std::fill(rows[2].begin(), rows[2].end(), uint8_t(-in.offset));
        for (int x=0; x<w; x+=step) {
            __m512i sum[step][blocks];
            for (auto& s : sum) for (int b=0; b<blocks; ++b) s[b] = _mm512_load_si512(bias+16*b);
            for (int j=0; j<9; ++j) {
                const auto* p = rows[j/3].data() + (x+j%3)*In;
                for (int i=0; i<In/4; ++i) {
                    __m512i kernel[blocks];
                    for (int b=0; b<blocks; ++b) kernel[b] = _mm512_load_si512(&weights[j][i][b]);
                    for (int s=0; s<step; ++s) {
                        int four;
                        std::memcpy(&four, p+s*In+i*4, 4);
                        for (int b=0; b<blocks; ++b)
                            sum[s][b] = _mm512_dpbusd_epi32(sum[s][b], _mm512_set1_epi32(four), kernel[b]);
                    }
                }
            }
            for (int s=0; s<step && x+s<w; ++s) for (int b=0; b<blocks; ++b) {
                store16(result.data()+(y*w+x+s)*C+16*b, sum[s][b], scale+16*b, out);
            }
        }
        rows[0].swap(rows[1]);
        rows[1].swap(rows[2]);
    }
    return result;
}
#endif

template<int In, int Out>
static Plane layer(const Plane& src, int w, int h, Encoding in, Encoding out,
                   const KnotModel::Kernel<9*In,Out>& filter) {
#if defined(__AVX512VNNI__)
    return hidden<In>(src, w, h, in, out, filter);
#else
    return convolution<3,In>(src, w, h, in, out, filter);
#endif
}

template<int N>
static void prelu(const KnotModel& model, Plane& data, int layer) {
    const auto in = model.conv(layer), out = model.activation(layer);
    const auto& slope = model.slope[layer];
    uint8_t table[256][N];
    for (int i=0; i<256; i++) {
        const float v = float(i+in.offset)*in.scale;
        for (int c=0; c<N; c++) {
            const float a = float(slope.values[c]+slope.offset)*slope.scale;
            table[i][c] = encode(v >= 0 ? v : v*a, out);
        }
    }
    for (size_t j=0; j<data.size(); j++) data[j] = table[data[j]][j%N];
}

static Plane infer(const KnotModel& model, int w, int h, const Plane& luma) {
    constexpr int n = KnotModel::channels, m = KnotModel::first_channels;
#if defined(__AVX512VNNI__)
    Plane a = initial<KnotModel::side>(luma, w, h, model.conv(0), model.first);
#else
    Plane a = convolution<KnotModel::side,1>(luma, w, h, {1.f/255, 0}, model.conv(0), model.first);
#endif
    prelu<m>(model, a, 0);
    a = layer<m>(a, w, h, model.activation(0), model.conv(1), model.second);
    prelu<n>(model, a, 1);
    a = layer<n>(a, w, h, model.activation(1), model.conv(2), model.third);
    prelu<n>(model, a, 2);
    return convolution<1,n>(a, w, h, model.activation(2), model.output, model.head);
}

static bool check() {
    KnotModel model;
    constexpr int w = 113, h = 67;
    Plane input(w*h, 0);
    for (unsigned size : {68u, 100u, 268u, 536u}) for (int pct : {0, 20, 75, 100}) {
        model.prepare(w, h, size*2, size, pct);
#if defined(__AVX512VNNI__)
        // Also exercise nonconstant inputs, all four borders and a short last block.
        constexpr int n = KnotModel::channels, m = KnotModel::first_channels;
        Plane bytes(w*h*m);
        for (size_t j=0; j<bytes.size(); ++j) bytes[j] = uint8_t(j*53 + j/31);
        if (hidden<m>(bytes, w, h, model.activation(0), model.conv(1), model.second)
           != convolution<3,m>(bytes, w, h, model.activation(0), model.conv(1), model.second)) return false;
        bytes.resize(w*h*n);
        if (hidden<n>(bytes, w, h, model.activation(1), model.conv(2), model.third)
           != convolution<3,n>(bytes, w, h, model.activation(1), model.conv(2), model.third)) return false;
        bytes.resize(w*h);
        if (initial<KnotModel::side>(bytes, w, h, model.conv(0), model.first)
            != convolution<KnotModel::side,1>(bytes, w, h, {1.f/255,0}, model.conv(0), model.first)) return false;
#endif
        for (int c=0; c<model.first_channels; ++c) {
            int sum = 0;
            for (auto& row : model.first.weights) sum += row[c];
            if (sum) return false;
        }
        for (int gray : {0, 59, 128, 201, 255}) {
            std::fill(input.begin(), input.end(), gray);
            if (infer(model,w,h,input) != Plane(w*h*4, 128)) return false;
        }
        input[w*(h/2)+w/2] = 0;
        const auto a = infer(model,w,h,input);
        if (a == Plane(w*h*4, 128)) return false;
        // The same impulse one row and one column along must shift exactly.
        std::fill(input.begin(), input.end(), 255);
        input[w*(h/2+1)+w/2+1] = 0;
        const auto b = infer(model,w,h,input);
        if (!std::equal(a.begin(), a.end()-(w+1)*4, b.begin()+(w+1)*4)) return false;
    }
    model.prepare(w, h, w, h, 100);
    for (auto& row : model.head.weights) if (row[0]) return false;
    return true;
}

// Hold one luma patch fixed while sweeping the model's scale input.
// Each record after the patch contains little-endian uint16 w,h,ow,oh.
// Only prepare() sees those dimensions. The probe itself never resizes.
static int footprints(unsigned w, unsigned h, unsigned pct) {
    if (w < 64 || h < 64 || w > 4096 || h > 4096 || pct > 100) return 2;
    Plane input(w*h);
    if (fread(input.data(), 1, input.size(), stdin) != input.size()) return 1;
    KnotModel model;
    size_t records = 0;
    for (;;) {
        uint8_t row[8];
        size_t n = fread(row, 1, sizeof(row), stdin);
        if (!n && feof(stdin) && records) return fflush(stdout) ? 1 : 0;
        if (n != sizeof(row)) return 1;
        const auto get = [&](int offset) { return row[offset] + 256u*row[offset+1]; };
        const auto iw = get(0), ih = get(2), ow = get(4), oh = get(6);
        if (!zsr_side(iw, ih, ow, oh)) return 2;
        model.prepare(iw, ih, ow, oh, pct);
        const auto result = infer(model, w, h, input);
        if (fwrite(result.data(), 1, result.size(), stdout) != result.size()) return 1;
        records++;
    }
}

int main(int argc, char** argv) {
    if (argc == 1) {
        if (!check()) return 1;
        puts("PASS neutral fields, translation and unity vertex");
        return 0;
    }
    const bool probe = argc == 5 && !strcmp(argv[1], "--footprints");
    if (!probe && argc != 6) {
        fprintf(stderr, "usage: %s IN_W IN_H OUT_W OUT_H PERCENT < LUMA > KNOTS\n", argv[0]);
        fprintf(stderr, "       %s --footprints W H PERCENT < LUMA_AND_SIZES > KNOTS\n", argv[0]);
        return 2;
    }
    std::array<unsigned, 5> a{};
    const int first = probe ? 2 : 1;
    for (int i=first; i<argc; ++i) {
        auto end = argv[i]+strlen(argv[i]);
        auto r = std::from_chars(argv[i], end, a[i-first]);
        if (r.ec != std::errc{} || r.ptr != end) return 2;
    }
    if (probe) return footprints(a[0], a[1], a[2]);
    const auto [w,h,ow,oh,pct] = a;
    if (!zsr_side(w,h,ow,oh) || pct > 100) return 2;
    KnotModel model;
    model.prepare(w,h,ow,oh,pct);
    Plane input(w*h);
    size_t frames = 0;
    for (;;) {
        size_t n = fread(input.data(), 1, input.size(), stdin);
        if (!n && feof(stdin) && frames) return fflush(stdout) ? 1 : 0;
        if (n != input.size()) return 1;
        const auto result = infer(model,w,h,input);
        if (fwrite(result.data(), 1, result.size(), stdout) != result.size()) return 1;
        frames++;
    }
}
