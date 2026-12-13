// Feed the scalar estimator only every Nth image. Keep all other frames
// exclusively for scoring and the reference view in the player.
#include "adaptive/pipeline.h"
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

// Encode once to keep the views synchronized. A three-panel strip holds
// input, output and truth. A 2x2 frame adds a second mode at bottom right.
static void emit(Image& strip, const uint8_t* hold, const uint8_t* output,
                 const uint8_t* truth, const uint8_t* baseline = nullptr) {
    const int cols = baseline ? 2 : 3;
    const uint8_t* panels[] = {hold, output, truth, baseline};
    for (int p = 0; p < (baseline ? 4 : 3); ++p) {
        uint8_t* dest = strip.data() + (p/cols*H*cols + p%cols)*pitch;
        for (int y = 0; y < H; ++y)
            std::memcpy(dest + y*cols*pitch, panels[p] + y*pitch, pitch);
    }
    std::cout.write(reinterpret_cast<const char*>(strip.data()), strip.size());
}

// Select both extremes on a fixed 10x10 grid across all withheld frames.
// Keep the RGB triplets before encoding. Video compression can easily
// overwhelm the changes to a thin line that we want to inspect.
struct Detail {
    static constexpr int width = W/10, height = H/10;
    int frame=0, x=0, y=0, before=0, after=0;
    std::vector<char> rgb;

    void save(int t, int col, int row, int a, int b, const uint8_t* baseline,
              const uint8_t* output, const uint8_t* truth) {
        frame=t; x=col; y=row; before=a; after=b;
        rgb.clear();
        for (int j = y; j < y+height; ++j)
            for (auto panel : {baseline, output, truth})
                for (int i = x; i < x+width; ++i) {
                    auto pixel = panel + j*pitch + i*4;
                    rgb.insert(rgb.end(), pixel, pixel+3);
                }
    }

    void write(std::ostream& stream) const {
        if (rgb.empty()) return;
        stream << frame << ' ' << x << ' ' << y << ' ' << width << ' ' << height
               << ' ' << before << ' ' << after << '\n';
        stream.write(rgb.data(), rgb.size());
    }
};

struct Review {
    Detail gain, loss;
    uint64_t measure(int t, const uint8_t* baseline, const uint8_t* output, const uint8_t* truth) {
        uint64_t total = 0;
        for (int y = 0; y < H; y += Detail::height) {
            for (int x = 0; x < W; x += Detail::width) {
                int a=0, b=0;
                for (int j = y; j < y+Detail::height; ++j)
                    for (int i = x; i < x+Detail::width; ++i)
                        for (int c = 0; c < 3; ++c) {
                            const int pos = j*pitch+i*4+c;
                            a += std::abs(int(baseline[pos])-truth[pos]);
                            b += std::abs(int(output[pos])-truth[pos]);
                        }
                total += a;
                if (a-b > gain.before-gain.after)
                    gain.save(t,x,y,a,b,baseline,output,truth);
                if (b-a > loss.after-loss.before)
                    loss.save(t,x,y,a,b,baseline,output,truth);
            }
        }
        return total;
    }
};

struct Renderer {
    std::unique_ptr<State> state = std::make_unique<State>();
    std::unique_ptr<adaptive::Eighth[]> levels = std::make_unique<adaptive::Eighth[]>(2);
    Image generated;
    bool cut=false, separated=false;

    void run(const uint8_t* a, const uint8_t* b, int mode, int factor) {
        generated.resize((factor-1)*bytes);
        Job job{state.get(),a,b,generated.data(),0,mode,2,false};
        adaptive::Work work{job,levels.get(),factor-1};
        work.run();
        cut=job.cut;
        separated=work.sheets.active;
    }
};

static uint64_t error(const uint8_t* a, const uint8_t* b) {
    uint64_t sum = 0;
    for (int i = 0; i < bytes; i += 4)
        for (int c = 0; c < 3; ++c) sum += std::abs(int(a[i+c]) - b[i+c]);
    return sum;
}

int main(int argc, char** argv) try {
    if (argc != 4 && argc != 6)
        throw std::runtime_error("usage: reel MODE FACTOR SCORES [COMPARE DETAILS] < rgba > panels.rgba");
    const int compare = argc == 6 ? number(argv[4], 24, latest_mode) : 0;
    const int mode = number(argv[1], 24, latest_mode);
    const int factor = number(argv[2], 2, 4);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout.exceptions(std::ios::badbit | std::ios::failbit);
    std::ofstream scores;
    scores.exceptions(std::ios::badbit | std::ios::failbit);
    scores.open(argv[3]);
    scores << "index,hold,output,cut,separated" << (compare ? ",baseline\n" : "\n");
    Renderer current;
    auto previous = compare ? std::make_unique<Renderer>() : nullptr;
    Review review;
    std::vector<Image> frames(factor + 1, Image(bytes));
    Image strip((compare ? 4 : 3)*bytes);
    int index = 0;
    auto read = [](Image& image) {
        if (!std::cin.read(reinterpret_cast<char*>(image.data()), bytes))
            throw std::runtime_error("incomplete frame or source interval");
    };
    read(frames.front());
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        for (int k = 1; k <= factor; ++k) read(frames[k]);
        const uint8_t* a = frames.front().data();
        current.run(a, frames.back().data(), mode, factor);
        if (compare) previous->run(a, frames.back().data(), compare, factor);
        emit(strip, a, a, a, compare ? a : nullptr);
        for (int k = 1; k < factor; ++k) {
            const uint8_t* truth = frames[k].data();
            const uint8_t* out = current.generated.data() + (k-1)*bytes;
            const uint8_t* base = compare ? previous->generated.data() + (k-1)*bytes : nullptr;
            emit(strip, a, out, truth, base);
            scores << index+k << ',' << error(a, truth) << ',' << error(out, truth)
                   << ',' << current.cut << ',' << current.separated;
            if (compare) scores << ',' << review.measure(index+k, base, out, truth);
            scores << '\n';
        }
        frames.front().swap(frames.back());
        index += factor;
    }
    if (!index || std::cin.bad()) throw std::runtime_error("expected at least one complete pair");
    const uint8_t* last = frames.front().data();
    emit(strip, last, last, last, compare ? last : nullptr);
    if (compare) {
        std::ofstream details;
        details.exceptions(std::ios::badbit | std::ios::failbit);
        details.open(argv[5], std::ios::binary);
        review.gain.write(details);
        review.loss.write(details);
        details.close();
    }
    scores.close();
    std::cout.flush();
} catch (const std::exception& e) {
    std::cerr << "reel: " << e.what() << '\n';
    return 1;
}
