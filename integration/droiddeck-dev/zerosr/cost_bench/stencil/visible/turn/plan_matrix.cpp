// Clock-controlled extraction of the real adapter planner and inline pacer.
// No Vulkan, device, compositor or display required.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include "zerofg/inline_pacer.h"

static uint64_t issued = 0;
static void sc_layer_cadence_info(int64_t*, int*) { assert(false); }

#define CONTEXT \
    bool g_interpolator = true, g_failed = false, g_history_valid = false; \
    uint64_t g_history_sequence = 0; \
    void reset_pacing(); \
    extern uint64_t g_last_sequence; \
    void zfg_forget_targets() { \
        g_history_valid = false; \
        reset_pacing(); \
        g_last_sequence = g_history_sequence = 0; \
    }

namespace current {
CONTEXT
#include "pace.inc"
#include "current.inc"
}
namespace drop {
CONTEXT
#include "pace.inc"
#include "drop.inc"
}

struct Step { unsigned capacity, recorded, held; };

#define STEP(NS) \
Step NS##_step(unsigned mult, bool paced, uint64_t seq, unsigned limit, uint64_t delay) { \
    using namespace NS; \
    if (seq == 1) { \
        zfg_forget_targets(); \
        g_readiness.Reset(); \
        fge_pacer_reset(); \
        zfg_configure(mult, 120); \
    } \
    unsigned plan = zfg_plan(limit, seq), count = plan; \
    assert(plan <= limit && plan < mult && zfg_plan(limit, seq) == plan); \
    const uint64_t period = period_ns(); \
    int64_t present[4]{}; \
    float phases[4]{}; \
    zfg_set_phases(nullptr, 0); \
    if (paced) { \
        auto outputs = fge_pacer_plan(mult, period, issued / period * period, issued, plan, present, phases); \
        assert(outputs && outputs <= plan + 1 && phases[outputs - 1] == 1.f); \
        for (uint32_t i = 1; i < outputs; ++i) assert(present[i] > present[i - 1]); \
        count = outputs - 1; \
        zfg_set_phases(phases, count); \
        fge_pacer_completed(issued, issued + delay); \
        fge_pacer_shown(present[count], present[count]); \
    } \
    assert(prepare_phases(count)); \
    for (unsigned i = 0; i < count; ++i) { \
        assert(g_pending_phases[i] == zfg_phase(i, count)); \
        if (paced) assert(g_pending_phases[i] == phases[i]); \
    } \
    g_history_sequence = seq; \
    g_history_valid = true; \
    g_pair_count = count; \
    assert(!zfg_plan(limit, seq)); \
    return {plan, count, unsigned(paced && g_pacer_last_held)}; \
}
STEP(current)
STEP(drop)

enum Pattern { Exact, Scatter, Drift, StepDown, StepUp, Spike, Missed, Pause, Short, Irregular };
const char* names[]{"exact", "scatter", "drift", "30-60-30", "40-60-40", "single", "missed", "pause", "short", "irregular"};

int main() {
    std::puts("source,pattern,multiplier,slots,paced,trial,capacity,generated,held,weak,excess,changes");
    for (unsigned mult : {2u, 3u, 4u}) for (unsigned slots : {0u, 1u, 2u, 3u}) {
        for (bool paced : {false, true}) for (unsigned hz : {30u, 40u, 45u, 50u, 60u, 70u, 120u}) {
            for (auto kind : {Exact, Scatter, Drift, StepDown, StepUp, Spike, Missed, Pause, Short, Irregular}) {
                if ((kind == StepDown && hz != 30) || (kind == StepUp && hz != 40)) continue;
                constexpr uint64_t second = 1000000000;
                issued = second;
                assert(!current_step(mult, paced, 1, slots, 6000000).capacity);
                assert(!drop_step(mult, paced, 1, slots, 6000000).capacity);
                unsigned held[2]{}, weak[2]{}, excess[2]{}, changes[2]{};
                std::string capacities[2], outputs[2];
                for (unsigned n = 0; n < 96; ++n) {
                    unsigned rate = (kind == StepDown || kind == StepUp) && n >= 24 && n < 56 ? 60 : hz;
                    uint64_t interval = second / rate;
                    if (kind == Scatter) interval += n % 2 ? 1100000 : -1100000;
                    if (kind == Drift) interval += int(1050000 * std::sin(n * 0.329));
                    if (kind == Spike && n == 24) interval /= 2;
                    if (kind == Missed && n == 24) interval += second / 120;
                    if (kind == Pause && n == 24) interval = 251000000;
                    if (kind == Short && n == 24) interval = 500000;
                    if (kind == Irregular) interval += int(3750000 * std::sin(n * 0.678));
                    issued += interval;
                    uint64_t delay = 8400000 + int(3000000 * std::sin(n * 0.231));
                    Step pair[]{current_step(mult, paced, n + 2, slots, delay),
                                drop_step(mult, paced, n + 2, slots, delay)};
                    assert(pair[1].capacity <= pair[0].capacity);
                    unsigned expected = std::min({120 / rate - 1, mult - 1, slots});
                    if (hz <= 40 && (kind == Exact || kind == Scatter || kind == Drift))
                        assert(pair[1].capacity == expected);
                    if (n == 24 && (kind == StepDown || kind == StepUp))
                        assert(pair[1].capacity == expected);
                    if (n == 24 && (kind == Pause || kind == Short)) assert(!pair[1].capacity);
                    for (int a : {0, 1}) {
                        Step s = pair[a];
                        held[a] += s.held;
                        weak[a] += s.capacity < expected;
                        excess[a] += s.capacity > expected;
                        if (n && capacities[a].back() != '0' + int(s.capacity)) ++changes[a];
                        capacities[a] += char('0' + s.capacity);
                        outputs[a] += char('0' + s.recorded);
                    }
                }
                for (int a : {0, 1})
                    std::printf("%u,%s,%u,%u,%d,%d,%s,%s,%u,%u,%u,%u\n", hz, names[kind], mult, slots,
                                int(paced), a, capacities[a].c_str(), outputs[a].c_str(), held[a], weak[a],
                                excess[a], changes[a]);
            }
        }
    }
    // No panel clock gives the existing conservative unpaced fallback.
    using namespace drop;
    zfg_configure(4, 0);
    issued += 1000000;
    assert(zfg_plan(3, 98) == 3);
    assert(zfg_plan(3, 7) == 0 && !g_history_valid);
    const float bad[]{.25f, .25f, .75f};
    zfg_set_phases(bad, 3);
    assert(!prepare_phases(3));
}
