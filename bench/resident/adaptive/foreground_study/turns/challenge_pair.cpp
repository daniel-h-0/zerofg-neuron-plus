// One independent, unclocked pair. Input never includes targets or scene labels.
#include <cstdint>
#include <cstdio>
#include <vector>
#include "pipeline.h"

using namespace zr;
using namespace zr::adaptive;

int main() {
    static State state{};
    static Eighth levels[2]{};
    static Plans plans{};
    std::vector<uint8_t> a(bytes), b(bytes), output(3 * bytes);
    int gap;
    while ((gap = std::getchar()) != EOF) {
        if (gap < 2 || gap > 4)
            return 1;
        if (std::fread(a.data(), 1, bytes, stdin) != bytes ||
            std::fread(b.data(), 1, bytes, stdin) != bytes)
            return 2;
        Job job{&state, a.data(), b.data(), output.data(), 0, 70, 2, false};
        Work work{job, levels, gap - 1, false, &plans};
        work.run();
        for (int k = 0; k < gap - 1; k++)
            if (std::fwrite(job.output(k), 1, bytes, stdout) != bytes)
                return 3;
        if (std::fflush(stdout))
            return 4;
    }
    return std::ferror(stdin) ? 5 : 0;
}
