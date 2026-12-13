// Feed the scalar estimator only every Nth image. Keep all other frames
// exclusively for scoring and the third panel of a synchronized review video.
#include "../bench/resident/adaptive/pipeline.h"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace zr;
using Image = std::vector<uint8_t>;

static int number(const char* text, int lo, int hi) {
    const char* end = text + std::strlen(text);
    int n;
    auto result = std::from_chars(text, end, n);
    if (result.ec != std::errc{} || result.ptr != end || n < lo || n > hi)
        throw std::runtime_error("invalid mode or factor");
    return n;
}

// One coded frame contains all three views so they cannot drift during playback.
static void emit(Image& strip, const uint8_t* hold, const uint8_t* output, const uint8_t* truth) {
    for (int y = 0; y < H; ++y) {
        uint8_t* row = strip.data() + 3*y*pitch;
        std::memcpy(row, hold + y*pitch, pitch);
        std::memcpy(row + pitch, output + y*pitch, pitch);
        std::memcpy(row + 2*pitch, truth + y*pitch, pitch);
    }
    std::cout.write(reinterpret_cast<const char*>(strip.data()), strip.size());
}

static uint64_t error(const uint8_t* a, const uint8_t* b) {
    uint64_t sum = 0;
    for (int i = 0; i < bytes; i += 4)
        for (int c = 0; c < 3; ++c) sum += std::abs(int(a[i+c]) - b[i+c]);
    return sum;
}

int main(int argc, char** argv) try {
    if (argc != 4) throw std::runtime_error("usage: reel MODE FACTOR SCORES < rgba > triptych.rgba");
    const int mode = number(argv[1], 24, latest_mode);
    const int factor = number(argv[2], 2, 4);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout.exceptions(std::ios::badbit | std::ios::failbit);
    std::ofstream scores;
    scores.exceptions(std::ios::badbit | std::ios::failbit);
    scores.open(argv[3]);
    scores << "index,hold,output,cut,separated\n";
    auto state = std::make_unique<State>();
    auto levels = std::make_unique<adaptive::Eighth[]>(2);
    std::vector<Image> frames(factor + 1, Image(bytes));
    Image generated((factor-1)*bytes), strip(3*bytes);
    int index = 0;
    auto read = [](Image& image) {
        if (!std::cin.read(reinterpret_cast<char*>(image.data()), bytes))
            throw std::runtime_error("incomplete frame or source interval");
    };
    read(frames.front());
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        for (int k = 1; k <= factor; ++k) read(frames[k]);
        const uint8_t* a = frames.front().data();
        Job job{state.get(), a, frames.back().data(), generated.data(), 0, mode, 2, false};
        adaptive::Work work{job, levels.get(), factor-1};
        work.run();
        emit(strip, a, a, a);
        for (int k = 1; k < factor; ++k) {
            const uint8_t* truth = frames[k].data();
            const uint8_t* out = generated.data() + (k-1)*bytes;
            emit(strip, a, out, truth);
            scores << index+k << ',' << error(a, truth) << ',' << error(out, truth)
                   << ',' << job.cut << ',' << work.sheets.active << '\n';
        }
        frames.front().swap(frames.back());
        index += factor;
    }
    if (!index || std::cin.bad()) throw std::runtime_error("expected at least one complete pair");
    const uint8_t* last = frames.front().data();
    emit(strip, last, last, last);
    scores.close();
    std::cout.flush();
} catch (const std::exception& e) {
    std::cerr << "reel: " << e.what() << '\n';
    return 1;
}
