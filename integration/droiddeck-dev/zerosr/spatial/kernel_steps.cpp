// Count the coefficients affected by one render-size change in the
// CPU implementation. The contexts and integer replies can still differ.
// Compile against either the control or a trial, with one -I path.
// g++ -I npu_sr -std=c++17 -O3 -ffp-contract=off spatial/kernel_steps.cpp -o kernel_steps
#include <cstdio>
#include <cstring>
#include <knot_model.h>

static_assert(KnotModel::first_channels == 32 && KnotModel::side == 5 && KnotModel::term_count == 6);

template <typename T> static bool dump(const T &table) {
    return std::fwrite(&table, sizeof(table), 1, stdout) == 1;
}

template <int R, int C> void compare(const KnotModel::Kernel<R, C> &a, const KnotModel::Kernel<R, C> &b) {
    int codes = 0, scales = 0;
    double absolute = 0., energy = 0., mass = 0.;
    for (int j = 0; j < C; ++j) {
        scales += a.scale[j] != b.scale[j];
        for (int i = 0; i < R; ++i) {
            codes += a.weights[i][j] != b.weights[i][j];
            const double u = a.weights[i][j] * double(a.scale[j]);
            const double v = b.weights[i][j] * double(b.scale[j]);
            absolute = std::max(absolute, std::abs(v - u));
            energy += (v - u) * (v - u);
            mass += u * u;
        }
    }
    std::printf(" %d %d %.12g %.12g %.12g", codes, scales, absolute, energy, mass);
}

int main(int argc, char **argv) {
    if (argc == 2 && std::strcmp(argv[1], "--tables") == 0) {
        // Bind this separate analysis program to the same weights as
        // the replay. Include the slopes even though they never change.
        return !(dump(kKnotW0) && dump(kKnotW1) && dump(kKnotW2) && dump(kKnotHead) && dump(kSlope0) &&
                 dump(kSlope1) && dump(kSlope2));
    }
    const bool codes = argc == 2 && std::strcmp(argv[1], "--codes") == 0;
    if (argc != 1 && !codes) return 1;
    unsigned w, h, ow, oh, pct, reset;
    KnotModel a, b;
    bool start = true;
    int count;
    while ((count = std::scanf("%u%u%u%u%u%u", &w, &h, &ow, &oh, &pct, &reset)) == 6) {
        if (!w || !h || w > ow || h > oh || pct > 100 || reset > 1 || (start && !reset)) return 2;
        b.prepare(w, h, ow, oh, int(pct));
        if (codes) {
            // One complete int8 payload per input line, including the first.
            // Channel scales, slopes and activation ranges are separate.
            if (!dump(b.first.weights) || !dump(b.second.weights) ||
                !dump(b.third.weights) || !dump(b.head.weights)) return 3;
        } else if (!reset) {
            compare(a.first, b.first);
            compare(a.second, b.second);
            compare(a.third, b.third);
            compare(a.head, b.head);
            std::putchar('\n');
        }
        start = false;
        a = b;
    }
    return count == EOF && !start && !std::ferror(stdin) && !std::ferror(stdout) ? 0 : 3;
}
