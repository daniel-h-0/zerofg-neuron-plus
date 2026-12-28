// Deterministic rolling-camera sequences. The perspective correction is analytic.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
constexpr int H = RESIDENT_HEIGHT, W = H * 16 / 9, bytes = W * H * 4;
static_assert(H == 720 || H == 1080);
using Color = std::vector<uint8_t>;
static inline int clamp(int n) {
    return n > 255 ? 255 : n < 0 ? 0 : n;
}
static inline int board(int x, int y, int c, int p) {
    x += 16384 + 317 * p;
    y += 16384 + 65 * p;
    unsigned k = (x / 89 * 77 + y / 73 * 97 + c * 29) & 255;
    int v = 112 + (int(k) - 128) / 2 + (((x * 3 + y * 7 + c * 73) & 255) - 128) / 4;
    if ((x / 11 + y / 9) & 1) v += 24;
    if ((x + 2 * y) % 109 < 4) v -= 44;
    if ((x - 3 * y + 65536) % 23 < 2) v -= 15;
    if (y % 73 < 3 || x % 89 < 3) v = 26;
    return clamp(v);
}
static void render(Color &image, const Color &texture, float time, int seed, int shift, int roll,
                   int challenge, int pattern) {
    float f = W * (.27f + .13f * (seed % 4));
    float yaw = std::atan(shift * .5f / f) * 2 * time;
    float c = std::cos(yaw), s = std::sin(yaw);
    float spin = roll * (time / float(W)), cs = std::cos(spin), sn = std::sin(spin);
    float pitch = .001f * (seed % 5 - 2) * time;
    float cc = std::cos(pitch), ss = std::sin(pitch);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float ux = (x + .5f - W * .5f) / f, uy = (y + .5f - H * .5f) / f;
            float a = ux * cs - uy * sn, b = ux * sn + uy * cs;
            float X = c * a + s, Y = cc * b + ss * (c - s * a), Z = cc * (c - s * a) - ss * b;
            float cast = Z > .11f ? f / Z : 0.f;
            // Inverse projection with bilinear reconstruction and a reflected
            // texture beyond the original field of view.
            float sx = X * cast + W * .5f - .5f, sy = Y * cast + H * .5f - .5f;
            int tx = int(std::floor(sx)), ty = int(std::floor(sy));
            int ax = std::clamp(int((sx - tx) * 256 + .5f), 0, 256),
                ay = std::clamp(int((sy - ty) * 256 + .5f), 0, 256);
            auto reflect = [](int i, int n) {
                i %= 2 * n;
                if (i < 0) i += 2 * n;
                return i < n ? i : 2 * n - 1 - i;
            };
            int u = reflect(tx, W), v0 = reflect(ty, H), u2 = reflect(tx + 1, W),
                v2 = reflect(ty + 1, H);
            auto at = [&](int c) {
                int a =
                    texture[(u + v0 * W) * 4 + c] * (256 - ax) + texture[(u2 + v0 * W) * 4 + c] * ax;
                int b =
                    texture[(u + v2 * W) * 4 + c] * (256 - ax) + texture[(u2 + v2 * W) * 4 + c] * ax;
                return (a * (256 - ay) + b * ay + 32768) >> 16;
            };
            int xx = x - W * (2 + (seed % 5)) / 8 - int(std::round(time * (seed % 6 - 2) * 11));
            int yy = y - H * (2 + (seed % 3)) / 6 + int(std::round(time * (seed % 3 - 1) * 13));
            bool own = std::abs(xx) < W / 8 && std::abs(yy) < H / 3;
            bool letters = x > W / 12 && x < 5 * W / 6 && y >= H * 6 / 7 && y < H * 6 / 7 + 34;
            if (challenge == 1) own = own && ((xx + W / 8) % 17 < 8);
            if (challenge == 3) own = std::abs(yy) < H / 9 && std::abs(xx) < W / 5;
            if (challenge == 4) own = std::abs(yy) < H / 6 && std::abs(xx) < W / 16;
            if (challenge == 0) own = false;
            for (int ch = 0; ch < 3; ch++) {
                int v = cast ? at(ch) : board(x + int(time * shift), y + int(time * roll), ch, pattern);
                if (own) {
                    int u = board(xx, yy, ch, seed + 3);
                    if (challenge == 2)
                        v = (v * 3 + u + 2) >> 2;
                    else if (challenge == 4)
                        v = clamp(99 + ((ch * 46 + xx / 4 + yy / 87 + int(time * 3)) & 127));
                    else
                        v = u;
                }
                if (letters && challenge > 0) {
                    bool bright = (((x + y) * 3 / 5 + (y % 7 == 0)) & 3) == 1;
                    if (challenge == 3)
                        v = bright ? 226 : 52;
                    else
                        v = (bright ? 190 : 37) + (v >> 2);
                }
                image[4 * (x + y * W) + ch] = uint8_t(v);
            }
            image[4 * (x + y * W) + 3] = 255;
        }
}
// The two endpoint images precede every withheld intermediate frame.
// The caller keeps the phase images entirely outside both predictors.
int main(int argc, char **argv) {
    if (argc != 6) return 2;
    auto number = [](const char *text, int lo, int hi, int &value) {
        const char *end = text + std::strlen(text);
        auto result = std::from_chars(text, end, value);
        return result.ec == std::errc{} && result.ptr == end && value >= lo && value <= hi;
    };
    int seed, speed, roll, kind, gap;
    if (!number(argv[1], 0, 255, seed) || !number(argv[2], -167, 167, speed) ||
        !number(argv[3], -60, 59, roll) || !number(argv[4], 0, 4, kind) || !number(argv[5], 2, 4, gap))
        return 2;
    Color pixels(bytes), background(bytes);
    if (std::fread(background.data(), 1, bytes, stdin) != bytes || std::fgetc(stdin) != EOF ||
        std::ferror(stdin))
        return 3;
    auto emit = [&](int k) {
        render(pixels, background, k / float(gap) - .5f, seed, speed, roll, kind, seed % 3);
        return std::fwrite(pixels.data(), 1, bytes, stdout) == bytes;
    };
    if (std::fputc(gap, stdout) == EOF || std::fputc(seed, stdout) == EOF || !emit(0) || !emit(gap))
        return 4;
    for (int k = 1; k < gap; k++)
        if (!emit(k)) return 4;
    return std::fflush(stdout) == 0 ? 0 : 4;
}
