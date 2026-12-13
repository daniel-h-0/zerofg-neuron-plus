"""Make a replay-only probe in an existing RESIDENT_DEPTH build directory."""
import argparse
from pathlib import Path

HERE = Path(__file__).resolve().parent


def change(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"expected one copy of {old[:60]!r}")
    return source.replace(old, new)


def instrument(build):
    path = build/"host/presenter/zerofg_independent_presenter.cc"
    src = path.read_text(encoding="utf-8")
    first = "      // A rise in D can arrive while A still awaits its first target."
    last = "      ApplyPendingLatencyDepthReanchor(\n"
    if src.count(first) != 1 or src.count(last) != 1:
        raise ValueError("expected the host-depth patch")
    start = src.index(first)
    end = src.index(last, start)
    policy = change(src[start:end], "= issue_anchor_ns;", "= test_anchor_ns;")
    policy = change(policy, "credit_ns, operating_latency_ns", "credit_ns, test_d")
    original = src[start:end] + last + "          source_id, issue_ns, depth_anchor_ns, covered_until_ns);"
    probe = r"""      // Replay-only perturbation at the point a latency rise enters the
      // actuator. Leave the latency estimator, clocks and live images alone.
      const bool test_head = std::getenv("RESIDENT_DEPTH_HEAD") != nullptr;
      const bool test_pulse = std::getenv("RESIDENT_DEPTH_PULSE") &&
                              (source_id == 96 || source_id == 128);
      uint64_t test_d = operating_latency_ns;
      if (test_pulse) {
        latency_depth_reanchor_pending = true;
        latency_depth_reanchor_armed_by_decay = false;
        test_d = 45500000ull - (4 - EpochN()) * 8000000ull;
        if (source_id == 128) test_d += 1500000;
      }
      const bool requested = latency_depth_reanchor_pending;
      const bool decay = latency_depth_reanchor_armed_by_decay;
      const uint64_t test_before_ns = next_semantic_target_ns;
      const uint64_t test_pending_ns = requested ? OldestPendingRealIssueNs() : 0;
      const uint64_t test_anchor_ns = SaturatingAddNs(issue_ns, test_d);
""" + policy + r"""      if (!test_head) {
        depth_anchor_ns = test_anchor_ns;
        covered_until_ns = 0;
      }
      const bool installed = ApplyPendingLatencyDepthReanchor(
          source_id, issue_ns, depth_anchor_ns, covered_until_ns);
      if (requested) {
        std::fprintf(stderr, "depth src=%llu enabled=%d pulse=%d compact=%d before=%lld after=%lld "
                     "depth=%lld queued=%lld adjust=%lld applied=%d quantum=%lld covered=%lld short=%d first=%d\n",
                     (unsigned long long)source_id, int(test_head), int(test_pulse), int(decay),
                     (long long)(test_before_ns - issue_ns), (long long)(next_semantic_target_ns - issue_ns),
                     (long long)test_d, (long long)(test_pending_ns ? issue_ns - test_pending_ns : 0),
                     (long long)(test_anchor_ns - depth_anchor_ns), int(installed),
                     (long long)stable_output_quantum_ns,
                     (long long)(covered_until_ns ? covered_until_ns - issue_ns : 0),
                     int(MfgShortPairWanted(false)), int(pending_a_issue_ns != 0));
      }"""
    modified = change(src, original, probe)
    (build/"probe.cc").write_text("#include <cstdio>\n#include <cstdlib>\n" + modified, encoding="utf-8")

    session = (HERE.parent/"surface/session.hpp").read_text(encoding="utf-8")
    loop = """    for(int i=0;i<(seconds+3)*hz;i++){
        auto due=began+uint64_t(i)*1000000000ull/hz;"""
    varied = r"""    int skew=0;
    if(auto value=getenv("RESIDENT_SWING")){
        check(!strcmp(value,"early") || !strcmp(value,"late"),"input variation");
        skew=!strcmp(value,"late")?1:-1;
        fprintf(stderr,"source variation=%d unit_ns=100000\n",skew);
    }
    for(int i=0;i<(seconds+3)*hz;i++){
        auto due=began+uint64_t(i)*1000000000ull/hz;
        if(skew && sent>=48){
            // Bound the scheduled variation without drifting over a cycle.
            static constexpr int offsets[]={13,0,-8,5,3,-7,7,-13};
            due+=int64_t(skew)*offsets[sent%8]*100000;
        }"""
    (build/"varied.hpp").write_text(change(session, loop, varied), encoding="utf-8")
    main = (HERE/"main.cpp").read_text(encoding="utf-8")
    (build/"probe_main.cpp").write_text(
        change(main, '#include "../surface/session.hpp"', '#include "varied.hpp"'), encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("build", type=Path)
    instrument(cli.parse_args().build)
