// Contract tests. No device or Vulkan instance is necessary.
#include "core/runner.h"
#include "adaptive/pipeline.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int forwarded = 0;
void require(bool valid, const char* why) {
    if (!valid) throw std::runtime_error(why);
}
}

namespace ztb {
// Stand in for the lab's existing factory in this executable only.
std::unique_ptr<Runner> CreateStockRunner(const std::string& spec, Context*, uint32_t, uint32_t,
                                          RunnerStatus* status, std::string* error) {
    require(spec == "rc3", "unexpected forwarding");
    ++forwarded;
    *status = RunnerStatus::kUnavailable;
    *error = "stock";
    return {};
}
}

int main() try {
    using namespace ztb;
    constexpr int count = zr::W*zr::H;
    std::string error;
    RunnerStatus status{};
    auto open = [&](const std::string& spec, int w=zr::W, int h=zr::H) {
        return CreateRunner(spec, nullptr, w, h, &status, &error);
    };
    require(!open("rc3") && forwarded == 1 && error == "stock", "stock delegation");
    for (auto bad : {"neuron", "neuron23", "neuron+24", "neuron-24", "neuron024",
                     "neuron24x", "neuron2147483648"}) {
        require(!open(bad) && status == RunnerStatus::kBadSpec, "bad profile accepted");
    }
    require(!open("neuron"+std::to_string(zr::latest_mode+1)) &&
            status == RunnerStatus::kBadSpec, "unknown mode");
    require(!open("neuron24", zr::W-1) && status == RunnerStatus::kUnavailable, "width");
    require(!open("neuron24", zr::W, zr::H+1) && status == RunnerStatus::kUnavailable, "height");
    auto runner = open("neuron"+std::to_string(zr::latest_mode));
    require(runner && status == RunnerStatus::kOk && forwarded == 1, "profile");
    Image2D first{}, last{};
    RunTimes time;
    std::vector<uint32_t> result;
    auto run = [&](int n) {return runner->Run(first, last, n, &result, &time, &error);};
    runner->BeginCase();
    require(!run(1), "missing pair");
    std::vector<uint32_t> a(count), b(count), hidden(count, 0x3fffffffu);
    auto expand = [](unsigned x) {return (x*1023u+127u)/255u;};
    for (int i=0; i<count; ++i) {
        unsigned x=i%256;
        a[i]=0xc0000000u | expand(x) | (expand(255-x)<<10) | (expand(x^85)<<20);
        b[i]=a[i];
    }
    TripletView view{};
    view.width=zr::W;
    view.height=zr::H;
    view.slot[0].color=a.data();
    runner->BeforePair(view);
    require(!run(1), "missing endpoint");
    view.slot[2].color=b.data();
    runner->BeforePair(view);
    require(!run(0), "zero repeats");
    std::fill(b.begin(), b.end(), 0u);
    require(run(2) && result == a, "copy lifetime or channel order");
    require(time.outer_ms == 0 && time.passes.empty() && time.wall_ms > 0, "timing");
    runner->AfterPair(view);
    require(run(1) && result == a, "timing rerun");
    runner->AfterPair(view);
    require(runner->AnalysisLine().find("pairs=1 ") == 0, "repeated accounting");
    for (int i=0; i<count; ++i) b[i]=a[(i+11)%count];
    runner->BeforePair(view);
    require(run(1), "moving pair");
    auto reference = result;
    require(result != a && result != b, "trivial prediction");
    runner->AfterPair(view);
    runner->BeginCase();
    require(!run(1), "case reset");
    view.slot[1].color=hidden.data();
    std::vector<float> depth(count, 1.f);
    for (auto& plane:view.slot) {
        plane.id=hidden.data();
        plane.alt=hidden.data();
        plane.depth=depth.data();
    }
    view.sample=0.25f;
    runner->BeforePair(view);
    require(run(1) && result == reference, "hidden reference changed prediction");
    view.height--;
    runner->BeforePair(view);
    require(!run(1), "stale endpoint reuse");
    std::cout << zr::W << "x" << zr::H << " endpoint contract passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
