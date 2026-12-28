// Compute signed score deltas on the final pictures, after all vetoes and masking.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

constexpr int H = RESIDENT_HEIGHT, W = H * 16 / 9, pixels = W * H;
using Pixel = std::array<int, 3>;
using Frame = std::vector<std::array<uint8_t, 4>>;

static Pixel error(const Frame& out, const Frame& ref, int i) {
    return {out[i][0] - ref[i][0], out[i][1] - ref[i][1], out[i][2] - ref[i][2]};
}

static Pixel difference(Pixel a, Pixel b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

struct Delta {
    int64_t total = 0;
    int severe = 0;

    static bool large(Pixel p) {
        return std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2])}) >= 64;
    }
    void add(Pixel old, Pixel current) {
        for (int k = 0; k < 3; k++)
            total += std::abs(current[k]) - std::abs(old[k]);
        severe += int(large(current)) - int(large(old));
    }
    void emit() const { std::printf(" %lld %d", static_cast<long long>(total), severe); }
};

struct Score {
    int n = 0, changed = 0, added = 0, fixed = 0;
    Delta spatial, temporal, interior, crossing;
    void emit() const {
        std::printf(" %d %d %d %d", n, changed, added, fixed);
        spatial.emit();
        temporal.emit();
        Delta{interior.total + crossing.total, interior.severe + crossing.severe}.emit();
        interior.emit();
        crossing.emit();
        std::putchar('\n');
    }
};

struct Masks {
    int kind, orientation, cx, cy;
    Masks(int gap, int seed, int layer, int side, int phase) : kind(layer), orientation(side) {
        float t = (side == 1 ? gap - phase : phase) / float(gap) - .5f;
        cx = W * (2 + (seed % 5)) / 8 + int(std::round(t * (seed % 6 - 2) * 11));
        cy = H * (2 + (seed % 3)) / 6 - int(std::round(t * (seed % 3 - 1) * 13));
    }
    int zone(int x, int y) const {
        if (orientation == 2 || orientation == 3)
            x = W - 1 - x;
        if (orientation == 2)
            y = H - 1 - y;
        // The strip is composited last, including where it obscures the object.
        if (x > W / 12 && x < 5 * W / 6 && y >= H * 6 / 7 && y < H * 6 / 7 + 34)
            return 2;
        int u = x - cx, v = y - cy;
        bool object = std::abs(u) < W / 8 && std::abs(v) < H / 3;
        if (kind == 1)
            object = object && (u + W / 8) % 17 < 8;
        if (kind == 3)
            object = std::abs(u) < W / 5 && std::abs(v) < H / 9;
        if (kind == 4)
            object = std::abs(u) < W / 16 && std::abs(v) < H / 6;
        return object ? 1 : 3;
    }
};

int main() {
    int id;
    Frame prior(3 * pixels), next(3 * pixels), truth(3 * pixels);
    while ((id = std::getchar()) != EOF) {
        int gap = std::getchar(), seed = std::getchar(), layer = std::getchar(), orientation = std::getchar();
        if (gap < 2 || gap > 4 || seed < 0 || layer < 1 || layer > 4 || orientation < 0 || orientation > 3)
            return 1;
        size_t n = pixels * (gap - 1);
        for (Frame* frame : {&prior, &next, &truth})
            if (std::fread(frame->data(), 4, n, stdin) != n)
                return 2;
        for (int p = 1; p < gap; p++) {
            Score scores[4]{};
            Masks masks(gap, seed, layer, orientation, p);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int i = (p - 1) * pixels + y * W + x;
                    if (prior[i][3] != next[i][3])
                        return 3;
                    bool changed = prior[i] != next[i];
                    Pixel old = error(prior, truth, i), now = error(next, truth, i);
                    for (int zone : {0, masks.zone(x, y)}) {
                        Score& q = scores[zone];
                        q.n++;
                        q.changed += changed;
                        q.added += !Delta::large(old) && Delta::large(now);
                        q.fixed += Delta::large(old) && !Delta::large(now);
                        q.spatial.add(old, now);
                        // A real endpoint has zero prediction error on both sides.
                        if (p == 1)
                            q.temporal.add(old, now);
                        else
                            q.temporal.add(difference(old, error(prior, truth, i - pixels)),
                                           difference(now, error(next, truth, i - pixels)));
                        if (p + 1 == gap)
                            q.temporal.add(old, now);
                        for (int distance : {1, W}) {
                            if (distance == 1 ? x == 0 : y == 0)
                                continue;
                            int previous = i - distance;
                            bool neighbor = prior[previous] != next[previous];
                            if (!changed && !neighbor)
                                continue;
                            auto& edge = neighbor == changed ? q.interior : q.crossing;
                            edge.add(difference(old, error(prior, truth, previous)),
                                     difference(now, error(next, truth, previous)));
                        }
                    }
                }
            for (int zone = 0; zone < 4; zone++) {
                std::printf("%d %d %d %d %d %d", H, id, layer, gap, p, zone);
                scores[zone].emit();
            }
        }
        if (std::fflush(stdout))
            return 4;
    }
    return std::ferror(stdin) ? 5 : 0;
}
