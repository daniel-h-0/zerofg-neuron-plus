#include <array>
#include <cassert>
#include <cstdio>
#include <cmath>
#include <mutex>
#include <string>
#include "zerofg/inline_pacer.h"
#include "trial.h"
#include "pace.inc"
namespace unchanged {
bool g_interpolator = true, g_failed = false, g_history_valid = true;
uint64_t g_history_sequence = 0, issued = 0;
void reset_pacing();
void zfg_forget_targets() { reset_pacing(); }
void sc_layer_cadence_info(int64_t*, int*) { assert(false); }
#include "current.inc"
}  // namespace unchanged
struct Stats {
  unsigned skips = 0, weak = 0, extra = 0, changes = 0, held = 0;
  double sum = 0., peak = 0., first = 0.;
  int last = -1;
  void add(unsigned goal, unsigned count, double age, double delay, bool hold, unsigned missed) {
    weak += count < goal;
    extra += count > goal;
    skips += missed;
    held += hold;
    changes += last != -1 && int(count) != last;
    last = count;
    peak = std::max(peak, age);
    sum += age;
    first += delay;
  }
};
constexpr uint64_t s = 1000000000, refresh = 120, period = s / refresh;
enum Pattern { Steady, Scatter, Drift, Jump, Hitch, Wave, Lag, Heavy, Creep, VeryFast, Break };
const char* pat[] = {"steady", "scatter", "drift", "jump",      "hitch", "wave",
                     "lag",    "heavy",   "creep", "very_fast", "break"};
int main() {
  std::puts("phase,mult,source,pattern,trial,held,changes,weak,excess,skipped,mean_ms,max_ms,first_ms");
  for (unsigned offset = 0; offset < 16; offset++)
    for (unsigned mult : {2u, 3u, 4u})
      for (unsigned hz : {30u, 40u, 45u, 50u, 60u, 70u, 120u})
        for (auto pattern : {Steady, Scatter, Drift, Jump, Hitch, Wave, Lag, Heavy, Creep, VeryFast, Break}) {
          using namespace unchanged;
          zerofg::InlinePacer base;
          zerofg::TrialPacer trial;
          zerofg::InlineReadiness ready;
          Stats stats[2];
          const unsigned rounds = 192;
          issued = s + offset * period / 16;
          g_last_sequence = 0;
          g_history_sequence = 0;
          reset_pacing();
          zfg_configure(mult, 120);
          for (unsigned n = 0; n <= rounds; n++) {
            unsigned rate = (pattern == Jump && n > 64 && n <= 128) ? 60 : hz;
            uint64_t interval = s / rate;
            if (pattern == Scatter) interval += n % 2 ? -1100000 : 1100000;
            if (pattern == Drift) interval += int(1050000 * std::sin(n * .329));
            if (pattern == Hitch && n % 24 == 7) interval += period;
            if (pattern == Hitch && n % 24 == 8 && interval > period) interval -= period;
            if (pattern == Wave) interval += int(3100000 * std::sin(n * .619));
            if (pattern == Creep) interval -= 450000;
            if (pattern == VeryFast) interval -= 1100000;
            if (pattern == Break && n % 32 == 16) interval = 251000000;
            if (n) issued += interval;
            unsigned plan = zfg_plan(3, n + 1);
            g_history_sequence = n + 1;
            uint64_t deadline = issued + ready.MarginNs(period);
            uint64_t duration = (pattern == Heavy ? 68000000 : 8400000) + int(3000000 * std::sin(n * .231));
            unsigned goal = std::min(mult - 1, 120 / rate - 1);
            auto grade = [&](auto& pacer, int k) {
              pacer.SetMultiplier(mult);
              pacer.ObserveVsync(period, issued / period * period);
              const auto p = pacer.PlanPair(issued, deadline, plan + 1);
              assert(p.count >= 1 && p.count <= plan + 1);
              auto actual = p.outputs[p.count - 1].present_ns;
              assert(actual >= deadline && p.outputs[p.count - 1].phase == 1.f);
              for (unsigned i = 0; i < p.count; i++) {
                auto x = p.outputs[i];
                assert(x.present_ns >= deadline && x.phase > 0 && x.phase <= 1.f);
                if (i) assert(x.present_ns > p.outputs[i - 1].present_ns && x.phase > p.outputs[i - 1].phase);
                assert(x.real == bool(i + 1 == p.count));
              }
              uint64_t shown = actual + (pattern == Lag && n % 32 == 8 ? period : 0);
              pacer.ObserveRealShown(actual, shown);
              if (n)
                stats[k].add(goal, p.count - 1, (actual - issued) / 1e6,
                             (p.outputs[0].present_ns - issued) / 1e6, p.held, p.skipped);
            };
            grade(base, 0);
            grade(trial, 1);
            ready.ObserveCompleted(issued, issued + duration);
          }
          for (int k : {0, 1}) {
            auto t = stats[k];
            std::printf("%u,%u,%u,%s,%d,%u,%u,%u,%u,%u,%.6f,%.6f,%.6f\n", offset, mult, hz, pat[pattern], k,
                        t.held, t.changes, t.weak, t.extra, t.skips, t.sum / rounds, t.peak,
                        t.first / rounds);
          }
        }
}
