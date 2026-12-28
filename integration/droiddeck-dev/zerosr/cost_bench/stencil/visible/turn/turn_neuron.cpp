// Stream A and B to the scalar Neuron+ worker. No target data enters this program.
#include <cstdio>
#include <cstdint>
#include <vector>
extern "C" int after(const uint8_t*, const uint8_t*, int, int, int, uint8_t*, uint8_t*,
                     const char*, std::FILE*, uint8_t**);

int main() {
    constexpr int height = RESIDENT_HEIGHT;
    static_assert(height == 720 || height == 1080);
    constexpr int bytes = height * (height * 16 / 9) * 4;
    std::vector<uint8_t> a(bytes), b(bytes), out(3 * bytes);
    uint32_t options[2]{};
    int slot = -1;
    while (true) {
        const auto n = std::fread(options, 1, sizeof options, stdin);
        if (!n && std::feof(stdin)) return 0;
        if (n != sizeof options || options[0] < 1 || options[0] > 3 || options[1] > 1) return 2;
        if (std::fread(a.data(), 1, bytes, stdin) != bytes ||
            std::fread(b.data(), 1, bytes, stdin) != bytes) return 3;
        if (options[1]) slot = 0;
        if (slot < 0 || slot > 100000) return 4;
        const int32_t flags = after(a.data(), b.data(), slot++, options[0], 70, out.data(),
                                    nullptr, "camera", nullptr, nullptr);
        const auto size = size_t(options[0]) * bytes;
        if (flags < 0 || std::fwrite(&flags, 1, sizeof flags, stdout) != sizeof flags ||
            std::fwrite(out.data(), 1, size, stdout) != size || std::fflush(stdout)) return 5;
    }
}
