"""Apply measured GPU scheduling options to an isolated compositor archive."""
import argparse
import hashlib
import json
import runpy
from pathlib import Path

BASES = {"5e3228af77cc7fc44613ee531684f6df3db63348", "cc7a51d9788b640994cb42225d4af02f3749cba1"}
# Uninstrumented and panel-instrumented 5e3228a and cc7a51d source pairs.
ADAPTERS = {
    "3dabdc6ad5e516207a3021807eea93a08ac7b5ae11d73b15afefade494985fd1":
        "2531eba033d79e4db5781078232dbf32c7d9db86cfec6825624b1484350e1ad3",
    "3afb33070794261fd626ac6c08f61f50e18c2262452f891a7d3cab05d4788137":
        "37cd086976ef97dd794f8af93bbfc9528c22a6063e398f914192ac6ecbb17eed",
}
MARKER = b"    if (!period || !typical) return wanted;"
RULE = b"""    // Latest measured interval is an upper bound. Keep the median as
    // the independent long-term budget. Half a refresh of slack avoids
    // reacting to the ordinary scatter around an integer display ratio.
    if (period && g_pair_interval_ns) {
        const uint64_t available = (g_pair_interval_ns + period / 2) / period;
        wanted = static_cast<uint32_t>(std::min<uint64_t>(wanted, available ? available - 1 : 0));
    }
"""
SOURCE = Path("native/dd/app/src/main/cpp/waylandcomp/src/framegen_zerofg.cpp")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def patch(original):
    expected = ADAPTERS.get(digest(original))
    if not expected or original.count(MARKER) != 1:
        raise ValueError("unrecognized GPU planner")
    updated = original.replace(MARKER, RULE + MARKER)
    if digest(updated) != expected:
        raise ValueError("GPU planner no longer matches the measured trial")
    return updated


ENGINE = SOURCE.with_name("framegen_engine.cpp")
BRIDGE = SOURCE.with_name("framegen_bridge.c")
HEADER = Path("native/zfg/include/zerofg/inline_pacer.h")
ENGINE_SHA = "854d1889bcc5b479510debba77e16ec0c4dd1af5a3d8b065eefc6a62d562dbd0"
PACER_SHA = "c2423d8a53970288ce4f246aa2da694379a33599a9b6901b2e0afe425afcd18e"
CLASS_SHA = "ecd0a9a346082f9e55c7217895350804e4a39d52c74d2b94b31ca2b356ea0db9"
PACED_SHA = "83be9cc9adfb4c0e124f40bafee940ae50be38458f6232cdda0690466271113b"
# Receipts for the previous paced clock stay verifiable. New paced
# builds must reproduce the guarded clock and engine exactly.
GUARD_CLASS_SHA = "04aa6ef9705c4381340dc3cd3b70c6e121908ad069af9016986d2a2b7345c499"
GUARD_SHA = "fa12bba39ef35b8489a4c71edb267ab5088a78a8715f9ae7c2989c3f028729b3"
# Only the composed, inline GPU route calls fge_pacer_plan. Retain the
# exact bridge which isolates that route, including in the private panel test.
BRIDGES = {
    "5e3228af77cc7fc44613ee531684f6df3db63348": {
        "fbf7d065f82cc206bd7c285c71d6332aa3290a97bb0961e6cc3a4d3f07dfb2b8",
        "8971a694c98931b46a2435e08894c95c56623c152d0dca76171d7dae43a170ed",
    },
    "cc7a51d9788b640994cb42225d4af02f3749cba1": {
        "83b2b4216f056b4258ee4f7371981a99e8f699f2807b4ca48c0eeeab1d185f02",
    },
}
ADJUST = b"""    // A pair close to a whole display ratio may lose one insert to
    // rounding either endpoint onto the refresh grid. Keep the extra
    // refresh only if it completes the group within the latency budget.
    const uint32_t available = free_images > 1 ? std::min(wanted, free_images - 1) : 0;
    const uint64_t nominal = period_ns_ * (available + 1);
    if (available >= 2 && !previous_late_ && !plan.held &&
        interval + period_ns_ / 4 >= nominal && interval <= nominal + period_ns_ / 4 &&
        typical + period_ns_ / 8 >= nominal && typical <= nominal + period_ns_ / 8) {
      const uint64_t complete = std::max(previous_display_ns_ + period_ns_, VsyncAtOrAfter(ready_ns)) +
                                available * period_ns_;
      const uint64_t bound = std::min(kLatencyCapNs, latency + period_ns_ + period_ns_);
      if (b_vsync < complete && complete <= b_vsync + period_ns_ &&
          b_vsync + period_ns_ <= issue_ns + bound) {
        b_vsync += period_ns_;
        plan.held = true;
      }
    }
"""


def paced_class(header):
    """Give the GPU compositor a separate clock. Never patch a shared header."""
    if digest(header) != PACER_SHA:
        raise ValueError("unrecognized inline pacer")
    start = b"class InlinePacer {"
    body = header[header.index(start):header.index(b"// When a pair", header.index(start))]
    body = body.replace(start, b"class TrialPacer {")
    marker = b"    const uint64_t span = b_vsync - previous_display_ns_;"
    body = body.replace(marker, ADJUST + marker)
    late = b"actual_ns > previous_display_ns_) {"
    body = body.replace(late, late + b"\n      previous_late_ = true;")
    member = b"  bool have_previous_ = false;"
    body = body.replace(member, b"  bool previous_late_ = false;\n" + member)
    commit = b"    have_previous_ = true;"
    body = body.replace(commit, b"    previous_late_ = false;\n" + commit)
    declaration = b"namespace zerofg {\n" + body + b"\n}\n"
    if digest(declaration) != CLASS_SHA:
        raise ValueError("GPU clock differs from the measured trial")
    return declaration


# The reserved time stays on the capacity clock. Keep the actual
# target for presentation feedback and phase calculation. After
# advancing, require at least 4.5 refreshes from issue to the first
# target and 1.5 from predicted readiness (already includes latch).
ADVANCE = b"""    // The normal clock can reserve a refresh for an image the adapter
    // cannot provide. Return exactly that refresh on an aligned 2-tick
    // pair with a spare lead over the estimated completion and latch.
    const auto last_target = previous_display_ns_ - advance_ns_;
    auto& insert = plan.outputs[0];
    const bool early = !previous_late_ && plan.held && plan.count == 2 && free_images == 2 &&
                       wanted > 1 && interval + period_ns_ / 4 >= 2 * period_ns_ &&
                       interval <= 2 * period_ns_ + period_ns_ / 4 &&
                       insert.present_ns == last_target + 2 * period_ns_ &&
                       b_vsync == last_target + 3 * period_ns_ &&
                       insert.present_ns >= issue_ns + 5 * period_ns_ + period_ns_ / 2 &&
                       insert.present_ns >= ready_ns + 2 * period_ns_ + period_ns_ / 2;
    if (early) {
      insert.present_ns -= period_ns_;
      plan.outputs[1].present_ns -= period_ns_;
      plan.held = false;
    }
    // Actual interpolation times use actual (possibly advanced) targets.
    if (advance_ns_ || early) {
      const auto ticks = plan.outputs[plan.count - 1].present_ns - last_target;
      for (unsigned i = 0; i + 1 < plan.count; ++i)
        plan.outputs[i].phase = float(double(plan.outputs[i].present_ns - last_target) / double(ticks));
    }
    // Do not reinterpret a saved tick as free capacity in a later pair.
    Remember(issue_ns, b_vsync);
    if (early) advance_ns_ = period_ns_;"""


def guarded_class(header):
    body = paced_class(header)
    member = b"  bool previous_late_ = false;"
    body = body.replace(member, b"  uint64_t advance_ns_ = 0;\n" + member)
    reset = b"    have_previous_ = false;"
    body = body.replace(reset, reset + b"\n    advance_ns_ = 0;")
    remember = b"    previous_issue_ns_ = issue_ns;"
    body = body.replace(remember, b"    advance_ns_ = 0;\n" + remember)
    body = body.replace(b"planned_ns == previous_display_ns_ && actual_ns > previous_display_ns_",
                        b"planned_ns == previous_display_ns_ - advance_ns_ && actual_ns > planned_ns")
    body = body.replace(b"      previous_display_ns_ = actual_ns;",
                        b"      previous_display_ns_ = actual_ns + advance_ns_;")
    body = body.replace(b"    Remember(issue_ns, b_vsync);", ADVANCE)
    if digest(body) != GUARD_CLASS_SHA:
        raise ValueError("GPU hold guard differs from the measured trial")
    return body


def paced_engine(original, header):
    if digest(original) != ENGINE_SHA:
        raise ValueError("unrecognized GPU engine")
    include = b"#include <zerofg/inline_pacer.h>\n"
    text = original.replace(include, include + guarded_class(header))
    text = text.replace(b"zerofg::InlinePacer", b"zerofg::TrialPacer")
    if digest(text) != GUARD_SHA:
        raise ValueError("GPU engine differs from the measured trial")
    return text


def isolated(target):
    if target.resolve(strict=True) != target or not target.is_file() or target.stat().st_nlink != 1:
        raise ValueError("expected an isolated native GPU source")


def stage(root, paced=False):
    root = root.resolve(strict=True)
    target = root / SOURCE
    isolated(target)
    data = patch(target.read_bytes())
    if paced:
        engine = root / ENGINE
        isolated(engine)
        if not any(digest((root / BRIDGE).read_bytes()) in options for options in BRIDGES.values()):
            raise ValueError("unrecognized compositor route")
        clock = paced_engine(engine.read_bytes(), (root / HEADER).read_bytes())
        engine.write_bytes(clock)
        if engine.read_bytes() != clock:
            raise ValueError("incomplete GPU clock write")
    target.write_bytes(data)
    if target.read_bytes() != data:
        raise ValueError("incomplete GPU planner write")
    return digest(data)


def verify(native, receipt):
    pin = receipt.get("gpuFastDrop")
    pins = runpy.run_path(str(Path(__file__).with_name("export_zerofg.py")))
    choices = (pins["DISPATCH_SHA256"], pins["CONTINUED_SHA256"])
    if (pin not in ADAPTERS.values() or receipt.get("gpuDispatch") not in choices or
            receipt.get("droiddeck") not in BASES or "layerRepair" in receipt):
        raise ValueError("unexpected GPU fast-drop configuration")
    if receipt["gpuDispatch"] == pins["CONTINUED_SHA256"]:
        pins["camera_recipe"](continued=True)
    else:
        pins["dispatch_recipe"]()
    adapter = native / SOURCE.relative_to("native")
    if digest(adapter.read_bytes()) != pin:
        raise ValueError("GPU adapter and fast-drop receipt disagree")
    engine = native / ENGINE.relative_to("native")
    if "gpuPacedGroups" in receipt:
        bridge = native / BRIDGE.relative_to("native")
        header = native / HEADER.relative_to("native")
        clock = receipt["gpuPacedGroups"]
        if (clock not in (PACED_SHA, GUARD_SHA) or digest(engine.read_bytes()) != clock or
                digest(bridge.read_bytes()) not in BRIDGES[receipt["droiddeck"]] or
                digest(header.read_bytes()) != PACER_SHA):
            raise ValueError("staged clock and GPU pacing receipt disagree")
    elif digest(engine.read_bytes()) != ENGINE_SHA:
        raise ValueError("unexpected GPU clock on the fast-drop-only path")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--verify-native", action="store_true")
    mode.add_argument("--paced", action="store_true")
    args = parser.parse_args()
    if args.verify_native:
        verify(args.root, json.loads((args.root / "build.json").read_text(encoding="utf-8-sig")))
    else:
        print(stage(args.root, args.paced))
