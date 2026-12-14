// A cold pair on the scalar reference path. No Android, Vulkan or DSP state.
#include "../bench/resident/adaptive/pipeline.h"
#include "../bench/resident/adaptive/check_crossing.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Pixels = std::vector<uint8_t>;
using namespace zr;

static int number(const char* text, int lo, int hi) {
    const char* end = text + std::strlen(text);
    int value = 0;
    auto parsed = std::from_chars(text, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < lo || value > hi)
        throw std::runtime_error("invalid mode or multiplier");
    return value;
}

static Pixels read_frame(const char* name) {
    std::ifstream file(name, std::ios::binary);
    Pixels image(bytes);
    if (!file.read(reinterpret_cast<char*>(image.data()), bytes) ||
        file.peek() != EOF || file.bad())
        throw std::runtime_error(std::string(name) + " must contain exactly " +
                                 std::to_string(bytes) + " bytes of RGBA8");
    return image;
}

// A city scrolling behind a stationary reticle. Offsets are integers at
// every requested timestamp. The reference never goes into the estimator.
static Pixels city(int offset) {
    Pixels image(bytes);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        int u = x + offset, block = u / 53;
        unsigned key = unsigned(block) * 2654435761u;
        int roof = H / 5 + int((key >> 8) % (H / 2));
        int r = 24 + 208*y/H, g = 26 + 89*y/H, b = 64 + 66*y/H;
        int sunX = u - W*3/4, sunY = y - H/3;
        if (sunX*sunX + sunY*sunY < H*H/100) {
            r = 255; g = 187; b = 105;
        }
        if (y >= roof && u%53 < 49) {
            r = 13 + int(key%19); g = 24; b = 48 + int(key%37);
            if (u%53%10 < 6 && (y-roof)%15 >= 8 &&
                ((key >> ((y-roof)/15%24)) ^ unsigned(u%53/10)) % 3 == 0) {
                r = 249; g = 163; b = 112;
            }
        }
        int dx = x-W/2, dy = y-H/2, d = dx*dx+dy*dy;
        int radius = H/6;
        if ((d >= radius*radius && d < (radius+3)*(radius+3)) ||
            (std::abs(dx) < 2 && std::abs(dy) < 20) ||
            (std::abs(dy) < 2 && std::abs(dx) < 20) ||
            (std::abs(dy-radius-18) < 3 && std::abs(dx) < 80 && (dx+80)%16 < 11)) {
            r = 124; g = 255; b = 223;
        }
        auto* p = image.data() + y*pitch + 4*x;
        p[0]=uint8_t(r); p[1]=uint8_t(g); p[2]=uint8_t(b); p[3]=255;
    }
    return image;
}

// The circular apertures move down and to the right as the scene behind
// them changes. Twelve pixels give integer steps at every phase.
// The edit falls at 60% of the interval. Only the viewer knows that.
static Pixels screen(int step, bool strong) {
    Pixels image(bytes);
    const bool dusk = 5*step >= 3*12;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const int u = x+80-step, v = y+80-step;
        const int dx = (u+21*(v/38%2))%42-21, dy = v%38-19;
        const int d = dx*dx+dy*dy;
        auto* p = image.data()+y*pitch+4*x;
        if (d >= 17*17) {
            int shade = (u*7+v*3+u/9)%19;
            if (d <= 18*18 && dx+dy > 0) shade += 32;
            p[0] = 13+shade; p[1] = 24+shade; p[2] = 37+shade;
        } else {
            int u0 = x+W-step*(dusk ? 4 : -3);
            int h = (u0/47*19+u0/97*53)%(H/3) + H/3;
            int light = (u0+2*y)%17;
            if (y >= h) light += (u0%11 < 7 && y%17 < 9) ? 32 : -25;
            if (strong) {
                p[0] = uint8_t((dusk ? 55 : 207)+light);
                p[1] = uint8_t((dusk ? 97 : 150)+light);
                p[2] = uint8_t((dusk ? 204 : 77)+light);
            } else {
                p[0] = uint8_t((dusk ? 119 : 202)+light);
                p[1] = uint8_t((dusk ? 143 : 164)+light);
                p[2] = uint8_t((dusk ? 186 : 100)+light);
            }
        }
        p[3] = 255;
    }
    return image;
}

// A top-down 24-bit BMP. Both supported widths already have aligned rows.
static void bitmap(const fs::path& path, const uint8_t* rgba) {
    static_assert((W*3)%4 == 0);
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    std::array<char,54> header{};
    auto put = [&](int at, uint32_t v) {
        for (int i=0; i<4; ++i) header[at+i] = char(v >> (8*i));
    };
    header[0]='B'; header[1]='M';
    put(2, 54 + W*H*3); put(10, 54); put(14, 40);
    put(18, W); put(22, uint32_t(-H)); header[26]=1; header[28]=24;
    file.write(header.data(), header.size());
    std::array<char,W*3> row{};
    for (int y=0; y<H; ++y) {
        for (int x=0; x<W; ++x, rgba+=4)
            for (int c=0; c<3; ++c) row[3*x+c] = char(rgba[2-c]);
        file.write(row.data(), row.size());
    }
    file.close();
}

int main(int argc, char** argv) try {
    const bool strong = argc == 5 && std::string(argv[4]) == "--strong-cut";
    const bool cut = strong || (argc == 5 && std::string(argv[4]) == "--cut");
    const bool fall = argc == 5 && std::string(argv[4]) == "--crossing";
    if (argc != 4 && argc != 6 && !cut && !fall) {
        std::cerr << "pair: usage: pair MODE FACTOR NEW_DIRECTORY [--cut | --strong-cut | --crossing | a.rgba b.rgba]\n";
        return 2;
    }
    const int mode = number(argv[1], 24, latest_mode);
    const int factor = number(argv[2], 2, 4);
    const bool demo = argc == 4 || cut || fall;
    auto render = [&](int phase) {
        if (fall) {
            Pixels image(bytes);
            crossing::draw(image.data(), phase, factor);
            return image;
        }
        return cut ? screen(12*phase/factor, strong) : city(48*phase/factor);
    };
    const fs::path out(argv[3]);
    const Pixels a = demo ? render(0) : read_frame(argv[4]);
    const Pixels b = demo ? render(factor) : read_frame(argv[5]);
    if (!fs::create_directory(out))
        throw std::runtime_error("choose a new output directory");

    // The entire algorithm call. Slot zero initializes both input pyramids.
    // Work::run emits the requested phases in order into consecutive planes.
    auto state = std::make_unique<State>();
    auto levels = std::make_unique<adaptive::Eighth[]>(2);
    Pixels generated((factor-1)*bytes);
    Job job{state.get(), a.data(), b.data(), generated.data(), 0, mode, 2, false};
    adaptive::Work work{job, levels.get(), factor-1};
    work.run();

    std::cout << W << "x" << H << " mode " << mode << " x" << factor
              << " cut=" << job.cut << " separated=" << work.sheets.active << '\n';
    std::ofstream page(out/"index.html");
    page.exceptions(std::ios::failbit | std::ios::badbit);
    page << R"(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ZeroFG Neuron+ · Pair review</title>
<style>
body{margin:4vw auto;width:92%;background:#10171c;color:#ecf2f6;font:16px system-ui}
h1{font-size:1.6rem} h2{font-size:1rem;color:#8ae6d1;margin:2em 0 .7em}
section{display:flex;gap:1rem}a{min-width:0;flex:1;text-decoration:none;color:inherit}
img{width:100%;display:block;margin:.5rem 0} @media(max-width:780px){section{display:block}}
</style><h1>ZeroFG Neuron+ · Scalar reference</h1>)"
         << W << " × " << H << " · Mode " << mode << " · ×" << factor
         << " · " << (job.cut ? "Cut detected" : "Continuous")
         << (work.sheets.active ? " · Two surfaces" : " · Local field")
         << " · Open any image at full size."
         << "<h2>Source pair</h2><section>";
    auto show = [&](const std::string& name, const char* caption, const uint8_t* image) {
        bitmap(out/(name+".bmp"), image);
        page << "<a href='" << name << ".bmp'><img alt='" << caption << "' src='"
             << name << ".bmp'>" << caption << "</a>";
    };
    show("a","Earlier",a.data());
    show("b","Later",b.data());
    page << "</section>";
    for (int k=1; k<factor; ++k) {
        const uint8_t* result = generated.data()+(k-1)*bytes;
        const auto id = std::to_string(k);
        page << "<h2>Phase " << k << " / " << factor << "</h2><section>";
        show("frame-"+id, "Generated", result);
        if (demo) {
            const Pixels truth = render(k);
            Pixels diff(bytes);
            uint64_t sum = 0;
            for (int i=0; i<bytes; i+=4) for (int c=0; c<3; ++c) {
                int delta = std::abs(int(truth[i+c])-result[i+c]);
                sum += delta;
                diff[i+c] = uint8_t(std::min(255, 4*delta));
            }
            show("reference-"+id, "Withheld reference", truth.data());
            show("error-"+id, "Absolute RGB error ×4", diff.data());
            double mae = double(sum)/(3*W*H);
            std::cout << "phase " << k << "/" << factor << " RGB MAE " << mae << '\n';
            page << "</section><p>Mean absolute RGB error " << mae << " / 255</p>";
            if (fall) {
                auto score = crossing::score(truth.data(), result);
                std::cout << "tile " << k << "/" << factor << " mismatches " << score.changed
                          << " severe " << score.severe << '\n';
                page << "<p>Central 32 × 32 patch · " << score.severe
                     << " / 1,024 pixels differ by 64 or more in at least one RGB channel.</p>"
                     << "<section>";
                // Reuse the full-size bitmaps. All three windows have the same
                // origin and the outline marks the tile used in the count.
                auto zoom = [&](const char* kind, const char* label) {
                    page << "<a href='" << kind << id << ".bmp'><svg viewBox='"
                         << crossing::left-48 << " " << crossing::top-48 << " 128 128'>"
                         << "<image width='" << W << "' height='" << H
                         << "' style='image-rendering:pixelated' href='" << kind << id << ".bmp'/>"
                         << "<rect x='" << crossing::left << "' y='" << crossing::top
                         << "' width='32' height='32' fill='none' stroke='#8ae6d1' stroke-width='.45'/>"
                         << "</svg>" << label << "</a>";
                };
                zoom("frame-", "Generated");
                zoom("reference-", "Withheld reference");
                zoom("error-", "Absolute RGB error ×4");
                page << "</section>";
            }
        } else page << "</section>";
    }
    page << "</html>\n";
    page.close();
    std::cout << "Open " << (out/"index.html") << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "pair: " << e.what() << '\n';
    return 1;
}
