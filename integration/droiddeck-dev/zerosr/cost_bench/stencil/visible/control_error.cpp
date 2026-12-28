// RGB, directed gradient and temporal residuals on contiguous RGBA8 frames.
// Call once per interior phase. Only the last phase includes the outgoing edge.
#include <algorithm>
#include <cstdint>
#include <cstdlib>

using Pixel = const uint8_t*;
extern "C" void evaluate(int width, int height, int last,
                          Pixel picture, Pixel target, Pixel previous, Pixel prior_target,
                          Pixel next, Pixel final_target, uint64_t* out) {
    uint64_t rgb = 0, severe = 0, gradient = 0, bad_gradient = 0;
    uint64_t motion = 0, bad_motion = 0, amplitude = 0, reference = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int i = 4 * (y * width + x);
            const int left = x ? i - 4 : i;
            const int up = y ? i - 4 * width : i;
            int s = 0, l = 0, u = 0, a = 0, b = 0;
            for (int k = 0; k < 3; ++k) {
                const int j = i + k;
                const int error = picture[j] - target[j];
                const int dl = picture[j] - picture[left + k];
                const int du = picture[j] - picture[up + k];
                const int tl = target[j] - target[left + k];
                const int tu = target[j] - target[up + k];
                const int from = error - (previous[j] - prior_target[j]);
                const int to = last ? error - (next[j] - final_target[j]) : 0;
                rgb += std::abs(error);
                gradient += std::abs(dl - tl) + std::abs(du - tu);
                motion += std::abs(from) + std::abs(to);
                amplitude += std::abs(dl) + std::abs(du);
                reference += std::abs(tl) + std::abs(tu);
                s = std::max(s, std::abs(error));
                l = std::max(l, std::abs(dl - tl));
                u = std::max(u, std::abs(du - tu));
                a = std::max(a, std::abs(from));
                b = std::max(b, std::abs(to));
            }
            severe += s >= 64;
            bad_gradient += (l >= 64) + (u >= 64);
            bad_motion += (a >= 64) + (b >= 64);
        }
    }
    out[0] = rgb;
    out[1] = severe;
    out[2] = gradient;
    out[3] = bad_gradient;
    out[4] = motion;
    out[5] = bad_motion;
    out[6] = amplitude;
    out[7] = reference;
}
