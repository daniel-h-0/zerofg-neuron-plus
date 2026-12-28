// CPU clock sensitivity. Shared, externally specified completion observations
// and shift events prevent different plans from fabricating their own controls.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "zerofg/inline_pacer.h"
#include "prior.h"
#include "trial.h"

constexpr uint64_t period = 1000000000ull / 120;
static uint32_t rng = 0xb87423u;
uint32_t sample(uint32_t limit) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng % limit;
}

struct Planned {
    unsigned count;
    uint64_t first, last;
};

template<class T>
Planned plan(T& pacer, unsigned mult, unsigned room, uint64_t now, uint64_t ready, uint64_t extra) {
    pacer.SetMultiplier(mult);
    pacer.ObserveVsync(period, now / period * period);
    const auto p = pacer.PlanPair(now, ready, room + 1);
    assert(p.count >= 1 && p.count <= room + 1 && p.count <= mult);
    for(unsigned i=0;i<p.count;++i) {
        assert(p.outputs[i].present_ns >= ready);
        assert(p.outputs[i].phase > 0 && p.outputs[i].phase <= 1);
        if(i) {
            assert(p.outputs[i].present_ns > p.outputs[i - 1].present_ns);
            assert(p.outputs[i].phase > p.outputs[i-1].phase);
        }
        assert(p.outputs[i].real == (i + 1 == p.count));
    }
    auto last=p.outputs[p.count-1].present_ns;
    pacer.ObserveRealShown(last, last + extra);
    return {p.count,p.outputs[0].present_ns,last};
}

int main(int argc, char** argv) {
    if(argc > 1) {
        char* end = nullptr;
        auto seed = std::strtoul(argv[1], &end, 0);
        assert(argc == 2 && seed > 0 && seed <= UINT32_MAX && !*end);
        rng = static_cast<uint32_t>(seed);
    }
    for(unsigned mode=0;mode<5;++mode) {
        unsigned groups=0, fewer=0, extra=0, earlier=0, later=0, early_b=0, late_b=0;
        unsigned lost=0, gained=0, lost_fence=0;
        uint64_t min_headroom=UINT64_MAX;
        for(unsigned run=0;run<256;++run) {
            unsigned mult=3+(run%2);
            zerofg::TrialPacer current;
            zerofg::ShorterPacer trial;
            zerofg::InlineReadiness ready;
            uint64_t now=1000000000ull + period * (run/2) / 128;
            unsigned previous=4;
            for(unsigned n=0;n<160;++n) {
                unsigned ticks=n%32 < 16 ? ((run/4)%2 ? 3 : 4) : 2;
                if(mode==2 || mode==4) {
                    if(!sample(7))previous=1+sample(5);
                    ticks=previous;
                }
                uint64_t dt = ticks*period + sample(2700001)-1350000;
                if(mode==3 && !sample(32))dt=251000000;
                now+=dt;
                unsigned room=std::min(mult-1, ticks-1);
                if(mode==2)room=sample(mult);
                const auto shift=mode==1 && !sample(8) ? period : 0;
                uint64_t duration=6200000 + sample(4200001) + room*1500000;
                if(mode==4 && !sample(24))duration+=15000000;
                const auto predicted=now+ready.MarginNs(period);
                auto a=plan(current,mult,room,now,predicted,shift);
                auto b=plan(trial,mult,room,now,predicted,shift);
                ready.ObserveCompleted(now,now+duration);
                const auto required=now+duration+period+2000000;
                ++groups;
                fewer+=b.count<a.count;
                extra+=b.count>a.count;
                earlier+=b.first<a.first;
                later+=b.first>a.first;
                early_b+=b.last<a.last;
                late_b+=b.last>a.last;
                lost+=a.first>=required && b.first<required;
                gained+=a.first<required && b.first>=required;
                lost_fence+=a.first>=now+duration && b.first<now+duration;
                if(b.first<a.first)min_headroom=std::min(min_headroom,b.first-predicted);
            }
        }
        printf("%u %u %u %u %u %u %u %u %u %u %u %llu\n",mode,groups,fewer,extra,earlier,later,
               early_b,late_b,lost,gained,lost_fence,static_cast<unsigned long long>(min_headroom));
    }
}
