// Signed RGB error against each hidden exposure. Include both real
// boundaries in the temporal cost, counting a transition once per pair.
#include <array>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <vector>

constexpr int H = RESIDENT_HEIGHT, W = H * 16 / 9;
static_assert(H == 720 || H == 1080);
using Error = std::array<int16_t, 3>;
struct Cost {
    long long absolute = 0, severe = 0;
    void add(const Error &a, const Error &b) {
        int worst = 0;
        for (int c = 0; c < 3; c++) {
            int value = std::abs(a[c] - b[c]);
            absolute += value;
            worst = std::max(worst, value);
        }
        severe += worst >= 64;
    }
};

int main() {
    std::vector<uint8_t> p(W * H * 4), t(p.size());
    std::vector<Error> last(W * H), current(last.size());
    for (int gap; (gap = std::getchar()) != EOF;) {
        if (gap < 2 || gap > 4)
            return 2;
        for (int k = 1; k < gap; k++) {
            if (std::fread(p.data(), 1, p.size(), stdin) != p.size() ||
                std::fread(t.data(), 1, t.size(), stdin) != t.size())
                return 3;
            Cost spatial, temporal, edge;
            for (int i = 0; i < W * H; i++) {
                if (p[4*i+3] != 255 || t[4*i+3] != 255)
                    return 4;
                auto &d = current[i];
                for (int c = 0; c < 3; c++)
                    d[c] = int(p[4*i+c]) - t[4*i+c];
                spatial.add(d, {});
                temporal.add(d, k == 1 ? Error{} : last[i]);
                if (k == gap - 1)
                    temporal.add(d, {});
                if (i % W)
                    edge.add(d, current[i - 1]);
                if (i >= W)
                    edge.add(d, current[i - W]);
            }
            std::printf("%lld,%lld,%lld,%lld,%lld,%lld\n", spatial.absolute, spatial.severe,
                        temporal.absolute, temporal.severe, edge.absolute, edge.severe);
            current.swap(last);
            std::fflush(stdout);
        }
    }
    return std::ferror(stdin) ? 5 : 0;
}
