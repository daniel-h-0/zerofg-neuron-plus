// The prediction for the entire pair is complete before any truth
// or class data is read. Error transitions include both real anchors.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>
using Frame = std::vector<unsigned char>;
struct Score {
    long long abs = 0;
    int severe = 0;
    void add(const std::array<int, 3> &d) {
        int peak = 0;
        for (int n : d) {
            peak = std::max(peak, std::abs(n));
            abs += std::abs(n);
        }
        severe += peak >= 64;
    }
    void emit() const { std::printf(",%lld,%d", abs, severe); }
};
struct Group {
    int pixels = 0;
    Score rgb, time, edge;
};
constexpr int W = 1920, H = 1080, N = W * H;
static std::array<int, 3> error(const Frame &src, const Frame &ref, int p) {
    return {src[4 * p] - ref[4 * p], src[4 * p + 1] - ref[4 * p + 1], src[4 * p + 2] - ref[4 * p + 2]};
}
auto delta(std::array<int, 3> a, std::array<int, 3> b) {
    for (int i = 0; i < 3; i++)
        a[i] -= b[i];
    return a;
}
int main() {
    Frame old(4 * N), former(4 * N), image(4 * N), truth(4 * N), id(N), hud(N), a(N), b(N);
    auto get = [](Frame &v) {
        if (std::fread(v.data(), 1, v.size(), stdin) != v.size())
            std::abort();
    };
    int gap;
    while ((gap = std::getc(stdin)) != EOF) {
        if (gap < 2 || gap > 4)
            return 1;
        get(a);
        get(b);
        for (int slot = 1; slot < gap; slot++) {
            get(image);
            get(truth);
            get(id);
            get(hud);
            Group zones[9]{};
            for (int p = 0; p < N; p++) {
                auto d = error(image, truth, p);
                auto dt = slot == 1 ? d : delta(d, error(old, former, p));
                auto add = [&](int zone) {
                    auto &g = zones[zone];
                    ++g.pixels;
                    g.rgb.add(d);
                    g.time.add(dt);
                    if (slot == gap - 1)
                        g.time.add(d);
                    if (p % W)
                        g.edge.add(delta(d, error(image, truth, p - 1)));
                    if (p >= W)
                        g.edge.add(delta(d, error(image, truth, p - W)));
                };
                add(0);
                if (hud[p]) {
                    add(1);
                    if (!a[p] && !b[p])
                        add(2);
                } else {
                    if (a[p] || b[p])
                        add(3);
                    add(id[p] == 4 ? 4 : id[p] == 3 ? 5 : id[p] == 2 ? 6 : id[p] == 7 ? 7 : 8);
                }
            }
            for (int i = 0; i < 9; i++) {
                auto &g = zones[i];
                std::printf("%d,%d,%d", slot, i, g.pixels);
                g.rgb.emit();
                g.time.emit();
                g.edge.emit();
                std::putchar('\n');
            }
            image.swap(old);
            truth.swap(former);
        }
        std::fflush(stdout);
    }
    return 0;
}
