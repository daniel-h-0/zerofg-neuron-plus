// Software-only replay. Fixed source times and completion durations, no device feedback.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "zerofg/inline_pacer.h"
#include "prior.h"
#include "shorter.h"

template<class Pacer> struct Replay {
    Pacer pacer;
    zerofg::InlineReadiness readiness;
    uint64_t previous = 0;
    int64_t run(unsigned mult, uint64_t issue, uint64_t elapsed, unsigned slots, unsigned variant) {
        constexpr uint64_t step = 1000000000ull / 120;
        if (!slots) {
            pacer = {};
            readiness = {};
            previous = 0;
        }
        pacer.SetMultiplier(mult);
        pacer.ObserveVsync(step, issue / step * step);
        auto plan = pacer.PlanPair(issue, issue + readiness.MarginNs(step), slots + 1);
        assert(plan.count && plan.count <= slots + 1 && plan.outputs[plan.count - 1].real);
        const uint64_t last = plan.outputs[plan.count - 1].present_ns;
        if (slots) {
            assert(last > previous);
            assert((last - previous) % step == 0);
            printf("%u %u %u %llu %llu %llu", variant, plan.count - 1, unsigned(plan.held),
                   static_cast<unsigned long long>(plan.outputs[0].present_ns - issue),
                   static_cast<unsigned long long>(last - issue),
                   static_cast<unsigned long long>((last - previous) / step));
            uint64_t after = previous;
            for (unsigned i=0; i<plan.count; ++i) {
                assert(plan.outputs[i].present_ns > after);
                after = plan.outputs[i].present_ns;
                printf(" %.9f", double(plan.outputs[i].phase));
            }
            puts("");
            readiness.ObserveCompleted(issue, issue + elapsed);
        }
        previous = last;
        return static_cast<int64_t>(last);
    }
};

int main() {
    Replay<zerofg::TrialPacer> prior;
    Replay<zerofg::ShorterPacer> shorter;
    unsigned mult=0, slots=0;
    unsigned long long issue=0, elapsed=0;
    while(scanf("%u %llu %llu %u", &mult, &issue, &elapsed, &slots) == 4) {
        const auto a = prior.run(mult,issue,elapsed,slots,0);
        const auto b = shorter.run(mult,issue,elapsed,slots,1);
        if(!slots) assert(a == b);
    }
    assert(feof(stdin));
}
