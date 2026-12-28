// One 200 ms move sampled at 120 Hz. Reuse the ordinary rolling-camera
// renderer, with an extended linear path and no changes to its optics.
#define main turn_pair_main
#include "render.cpp"
#undef main

int main() {
    // Keep the original single-scene translation unit. Folding a shared
    // first tick differently can move a nearest-neighbor boundary.
#if COAST_PROFILE == 195
    constexpr int seed = 195, speed = -W/24, roll = W/48, layer = 0;
#elif COAST_PROFILE == 15
    constexpr int seed = 15, speed = -W/20, roll = W/32, layer = 3;
#elif COAST_PROFILE == 211
    constexpr int seed = 211, speed = W*3/40, roll = -W*3/80, layer = 1;
#elif COAST_PROFILE == 207
    constexpr int seed = 207, speed = W*11/160, roll = -W/32, layer = 1;
#else
#error Choose COAST_PROFILE 195, 15, 211 or 207
#endif
    static_assert(W % 160 == 0);
    constexpr int pattern = seed % 3;
    Color pixels(bytes), background(bytes * 4);
    for (int y = 0; y < 2 * H; y++)
        for (int x = 0; x < 2 * W; x++)
            for (int c = 0; c < 3; c++)
                background[4 * (x + y * 2 * W) + c] = calc(x - W, y - H, c, pattern);
    for (int tick = 0; tick <= 24; tick++) {
        float time = (tick - 12) * .5f;
        render(pixels, background, time, seed, speed, roll, layer, pattern);
        if (std::fwrite(pixels.data(), 1, bytes, stdout) != bytes)
            return 1;
    }
    return 0;
}
