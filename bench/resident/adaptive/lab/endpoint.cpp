// Offline bridge. The renderer owns the reference and all visibility data.
// The estimator receives two copied RGBA planes and an output slot.
#include "core/runner.h"
#include "adaptive/pipeline.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr uint32_t expand(uint32_t c) { return (c * 1023 + 127) / 255; }
constexpr uint32_t reduce10(uint32_t c) { return ((c & 1023) * 255 + 511) / 1023; }
constexpr bool roundtrip() {
    for (unsigned v = 0; v < 256; ++v)
        if (v != reduce10(expand(v))) return false;
    return true;
}
static_assert(roundtrip());

void unpack(const uint32_t* words, uint8_t* rgba) {
    for (int k = 0; k < zr::W*zr::H; ++k, rgba += 4) {
        const auto v = words[k];
        rgba[0] = uint8_t(reduce10(v));
        rgba[1] = uint8_t(reduce10(v >> 10));
        rgba[2] = uint8_t(reduce10(v >> 20));
        rgba[3] = 255;
    }
}

void pack(const uint8_t* rgba, std::vector<uint32_t>& words) {
    words.resize(zr::W*zr::H);
    for (auto& pixel : words) {
        pixel = 0xc0000000u | expand(rgba[0]) | (expand(rgba[1]) << 10) | (expand(rgba[2]) << 20);
        rgba += 4;
    }
}

class Scalar final : public ztb::Runner {
    ztb::Profile profile_{};
    std::vector<uint8_t> a_, b_, out_;
    std::unique_ptr<zr::State> state_ = std::make_unique<zr::State>();
    std::unique_ptr<zr::adaptive::Eighth[]> levels_ = std::make_unique<zr::adaptive::Eighth[]>(2);
    int mode_;
    bool available_ = false, measured_ = false, accepted_ = false, cut_ = false;
    bool counted_ = false;
    unsigned pairs_ = 0, separated_ = 0, edits_ = 0;
public:
    Scalar(const std::string& spec, int mode) : a_(zr::bytes), b_(zr::bytes), out_(zr::bytes), mode_(mode) {
        profile_.spec = spec;
    }
    const ztb::Profile& profile() const override { return profile_; }
    const std::vector<uint32_t>& counters() const override {
        static const std::vector<uint32_t> empty;
        return empty;
    }
    std::string ResolvedSummary() const override {
        return "Neuron+ scalar RGBA8, cold pairs, CPU wall only, GPU time unavailable";
    }
    std::string AnalysisLine() const override {
        return "pairs=" + std::to_string(pairs_) + " separated=" + std::to_string(separated_) +
               " cuts=" + std::to_string(edits_);
    }
    void BeginCase() override {
        pairs_ = separated_ = edits_ = 0;
        available_ = measured_ = false;
    }
    void BeforePair(const ztb::TripletView& view) override {
        // Copy only the two endpoint colors. No view or oracle pointer
        // survives this call. Keep the copies for the lab's timing rerun.
        measured_ = counted_ = false;
        available_ = view.width == zr::W && view.height == zr::H &&
                     view.slot[0].color && view.slot[2].color;
        if (!available_) return;
        unpack(view.slot[0].color, a_.data());
        unpack(view.slot[2].color, b_.data());
    }
    bool Run(ztb::Image2D&, ztb::Image2D&, int repeat, std::vector<uint32_t>* words,
             ztb::RunTimes* times, std::string* err) override {
        if (!available_ || repeat < 1) {
            *err = "Neuron+ requires two endpoint planes and a positive repeat";
            return false;
        }
        std::vector<double> wall;
        for (int i = 0; i < repeat; ++i) {
            auto start = std::chrono::steady_clock::now();
            zr::Job job{state_.get(), a_.data(), b_.data(), out_.data(), 0, mode_, 2, false};
            zr::adaptive::Work w{job, levels_.get(), 1};
            w.run();
            auto elapsed = std::chrono::steady_clock::now() - start;
            wall.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
            accepted_ = w.sheets.active;
            cut_ = job.cut;
        }
        pack(out_.data(), *words);
        std::sort(wall.begin(), wall.end());
        *times = {};
        times->wall_ms = (wall[wall.size()/2] + wall[(wall.size()-1)/2]) * 0.5;
        measured_ = true;
        return true;
    }
    void AfterPair(const ztb::TripletView&) override {
        if (!measured_ || counted_) return;
        counted_ = true;
        ++pairs_;
        separated_ += accepted_;
        edits_ += cut_;
    }
};
}

namespace ztb {
std::unique_ptr<Runner> CreateStockRunner(const std::string&, Context*, uint32_t, uint32_t,
                                          RunnerStatus*, std::string*);

std::unique_ptr<Runner> CreateRunner(const std::string& spec, Context* context, uint32_t width,
                                     uint32_t height, RunnerStatus* status, std::string* error) {
    if (spec.rfind("neuron", 0) != 0)
        return CreateStockRunner(spec, context, width, height, status, error);
    int mode = 0;
    auto last = spec.data()+spec.size();
    auto parsed = std::from_chars(spec.data()+6, last, mode);
    if (spec.size() != 8 || parsed.ec != std::errc{} || parsed.ptr != last
        || mode < 24 || mode > zr::latest_mode) {
        *status = RunnerStatus::kBadSpec;
        *error = "expected neuron followed by a supported mode number";
        return {};
    }
    if (width != zr::W || height != zr::H) {
        *status = RunnerStatus::kUnavailable;
        *error = "use the Neuron+ build matching the source resolution";
        return {};
    }
    *status = RunnerStatus::kOk;
    return std::make_unique<Scalar>(spec, mode);
}
}
