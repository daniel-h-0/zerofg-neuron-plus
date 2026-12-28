// Only A, B and the public schedule cross this pipe. No synthesized
// pixels are fed back as either endpoint on the next call.
#include "pipeline.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <zlib.h>
using namespace zr;
using namespace zr::adaptive;
int main() {
    static_assert(H == 720 || H == 1080);
    static State state{};
    static Eighth levels[2]{};
    static Plans plans{};
    CameraSequence seq{};
    std::vector<uint8_t> first(bytes), second(bytes), output(3 * bytes);
    unsigned int header[3], expected = 0;
    while (std::fread(header, 1, sizeof(header), stdin) == sizeof(header)) {
        unsigned slot = header[0], gap = header[1], elapsed = header[2];
        if (gap < 2 || gap > 4)
            return 2;
        if (!slot) {
            if (std::fread(first.data(), 1, bytes, stdin) != bytes)
                return 3;
            seq = {};
            expected = 0;
        }
        if (std::fread(second.data(), 1, bytes, stdin) != bytes || slot != expected++)
            return 4;
        Job j{&state, first.data(), second.data(), output.data(), int(slot), 70, 2, false};
        uint32_t word = gap;
        for (unsigned k = 1; k < gap; k++)
            word |= k << (8 * k);
        if (elapsed && !j.schedule.set(word, int(gap - 1)))
            return 5;
        Work w{j, levels, int(gap - 1), false, &plans};
        w.run(&seq, elapsed);
        if (j.a != first.data() || j.b != second.data())
            return 6;
        int flags = (w.fg != nullptr) | (w.projected << 1) | ((w.overlay != nullptr) << 2) |
                    (j.cut << 3) | (w.scroll.active << 4) | (w.sheets.active << 5) |
                    ((w.rejected != nullptr) << 6) | ((w.fg && w.projected && w.fg->reveals()) << 7);
        const auto &v = w.camera;
        std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%.8g,%.8g,%08x,%08x", flags, int(v.valid),
                    int(v.continuity), int(v.guide), int(v.model.twist), int(v.model.shape),
                    int(w.acceleration.active), seq.count, int(seq.reliable), v.ratio, v.relative,
                    unsigned(crc32(0, j.a, bytes)), unsigned(crc32(0, j.b, bytes)));
        for (float x : v.model.p)
            std::printf(",%a", double(x));
        std::putchar('\n');
        for (unsigned k = 0; k + 1 < gap; k++)
            if (std::fwrite(j.output(k), 1, bytes, stdout) != bytes)
                return 7;
        std::fflush(stdout);
        first.swap(second);
    }
    return std::ferror(stdin) ? 8 : 0;
}
