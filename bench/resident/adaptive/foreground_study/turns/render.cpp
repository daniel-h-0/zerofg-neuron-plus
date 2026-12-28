// Deterministic rolling-camera sequences. The perspective correction is analytic.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <vector>
constexpr int H = RESIDENT_HEIGHT, W = H * 16 / 9, bytes = W * H * 4;
static_assert(H == 720 || H == 1080);
using Color = std::vector<uint8_t>;
static inline int clamp(int n) { return n > 255 ? 255 : n < 0 ? 0 : n; }
static inline int board(int x, int y, int c, int p) {
    x += 16384 + 317 * p;
    y += 16384 + 65 * p;
    unsigned k = (x / 89 * 77 + y / 73 * 97 + c * 29) & 255;
    int v = 112 + (int(k) - 128) / 2 + (((x * 3 + y * 7 + c * 73) & 255) - 128) / 4;
    if ((x / 11 + y / 9) & 1)
        v += 24;
    if ((x + 2 * y) % 109 < 4)
        v -= 44;
    if ((x - 3 * y + 65536) % 23 < 2)
        v -= 15;
    if (y % 73 < 3 || x % 89 < 3)
        v = 26;
    return clamp(v);
}
// The three surfaces range from regular grids to aperiodic detail.
static inline int calc(int x, int y, int c, int pattern) {
    if (pattern % 3 == 0)
        return board(x, y, c, pattern);
    if (pattern % 3 == 1) {
        x += 16384;
        y += 16384;
        int v = ((x / 83 + y / 119 + 3 * c) * 179) & 255;
        int u = ((x + 57 * y + 37 * c) & 127) - 64;
        return clamp(65 + v / 2 + u / 4 + ((x / 5) % 5 ? 3 : 46) + ((x + y) % 37 < 2 ? 21 : 0));
    }
    unsigned h = unsigned(x) * 159123u + unsigned(y) * 348113u;
    h = (h ^ (h >> 16)) * 135701u;
    int s = 91 + (((x / 73 + y / 97 + c) * 7) & 127) + int(h >> 27) - 15;
    return clamp(s * ((x + y) % 29 == 0 ? 2 : 1));
}
static void render(Color &image, const Color &texture, float time, int seed, int shift, int roll,
                   int challenge, int pattern) {
    // Project a rotating pinhole camera into a repeating texture.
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
            int tx = int(std::round(X * cast)), ty = int(std::round(Y * cast));
            auto at = [&](int u, int v, int chan) {
                int xx = (u + 2 * W) % (2 * W), yy = (v + 2 * H) % (2 * H);
                if (xx < 0)
                    xx += 2 * W;
                if (yy < 0)
                    yy += 2 * H;
                return texture[(xx + 2 * W * yy) * 4 + chan];
            };
            // Place a separate moving object and a stationary patterned strip.
            int xx = x - W * (2 + (seed % 5)) / 8 - int(std::round(time * (seed % 6 - 2) * 11));
            int yy = y - H * (2 + (seed % 3)) / 6 + int(std::round(time * (seed % 3 - 1) * 13));
            bool own = std::abs(xx) < W / 8 && std::abs(yy) < H / 3;
            bool letters = x > W / 12 && x < 5 * W / 6 && y >= H * 6 / 7 && y < H * 6 / 7 + 34;
            if (challenge == 1)
                own = own && ((xx + W / 8) % 17 < 8);
            if (challenge == 3)
                own = std::abs(yy) < H / 9 && std::abs(xx) < W / 5;
            if (challenge == 4)
                own = std::abs(yy) < H / 6 && std::abs(xx) < W / 16;
            if (challenge == 0)
                own = false;
            for (int ch = 0; ch < 3; ch++) {
                int v = cast ? at(tx, ty, ch)
                             : board(x + int(time * shift), y + int(time * roll), ch, pattern);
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
int main(int argc, char **argv) {
    if (argc != 6)
        return 2;
    auto parse = [](const char *arg, int &value) {
        auto last = arg + std::strlen(arg);
        auto result = std::from_chars(arg, last, value);
        return result.ec == std::errc{} && result.ptr == last;
    };
    int seed, speed, roll, kind, gap;
    if (!parse(argv[1], seed) || !parse(argv[2], speed) || !parse(argv[3], roll) ||
        !parse(argv[4], kind) || !parse(argv[5], gap))
        return 2;
    if (gap < 2 || gap > 4 || seed < 0 || seed > 255 || kind < 0 || kind > 4 || speed < -455 ||
        speed > 455 || roll < -192 || roll > 191)
        return 2;
    Color pixels(bytes), background(bytes * 4);
    int pattern = seed % 3;
    for (int j = 0; j < 2 * H; j++)
        for (int i = 0; i < 2 * W; i++)
            for (int c = 0; c < 3; c++)
                background[4 * (i + j * 2 * W) + c] = calc(i - W, j - H, c, pattern);
    auto emit = [&](int k) {
        render(pixels, background, k / float(gap) - .5f, seed, speed, roll, kind, pattern);
        if (std::fwrite(pixels.data(), 1, bytes, stdout) != bytes)
            std::abort();
    };
    // Send both observable endpoints first. The remaining pictures are scoring data.
    std::fputc(gap, stdout);
    std::fputc(seed, stdout);
    emit(0);
    emit(gap);
    for (int k = 1; k < gap; k++)
        emit(k);
    return 0;
}
