"""Stage Lark, the opt-in combined phase and local contrast trial."""

import argparse
import json
from pathlib import Path

import wren_smooth as smooth

wren = smooth.wren
flint = wren.flint
RECORD = Path(__file__).with_suffix(".json")


def profile():
    return json.loads(RECORD.read_bytes())


def compose():
    files = smooth.sources()
    p = flint.base.m.PHASE
    frag = flint.base.r.FRAGMENT
    s = files[p]
    start = s.index("                    // If a third loss returns")
    end = s.index("                    // Carry a reliable pace", start)
    s = (
        s[:start]
        + """                    // A four-tick jump lands on the last grid. Compare once for
                    // both uncertain two-skip votes and ordinary arrivals.
                    if (!following && prior == 0 && memory.z >= 2. && length(pace) > .43 &&
                            distance(actual,3.*pace) > .32 && length(actual) > 3.2*length(pace)) {
                        float d = distance(actual,4.*pace);
                        bool disputed = (t == 2 || (t == 0 && chain < -.5)) && spread < 4.5 && d < .92;
                        bool normal = t == 0 && chain == 0. && (memory.z >= 3. || spread < 3.) &&
                            d < (memory.z >= 3. ? .90 : .70) && distance(actual,3.*pace) > .34;
                        if (normal || disputed) {
                            vec2 origin = seen - pc.jit.xy;
                            float lateral = abs(dot(actual,vec2(-pace.y,pace.x)));
                            float lap = matchCost(4.*pace);
                            float fast = matchCost(origin+4.*pace);
                            bool possible = lap < (disputed ? .95 : .99)*fast &&
                                (disputed ? lateral/length(pace) > .16 : !(spread < .08 && lateral < .16*length(pace)));
                            // Require a clear win over both alternatives before
                            // converting a two-skip vote to acceleration.
                            float side = lateral/length(pace);
                            bool rush = t == 2 && side < .25 && fast < (side < .16 ? .92 : .88)*lap &&
                                length(actual) < 4.55*length(pace);
                            if (possible || rush) {
                                float pair = matchCost(origin+cur(2)+3.*pace);
                                // Allow partial credit for strong photometric evidence off axis.
                                bool aligned = d < .35 && side < .14;
                                if (rush && fast < (aligned ? .94 : fast < .75*lap ? .92 : .90)*pair) {
                                    t = 0; older = false; chain = -4.; saved = pace/ratio;
                                } else if (possible && lap < (disputed ? .96 : .98)*pair &&
                                        (disputed || lap < .98*matchCost(origin+cur(1)+2.*pace))) {
                                    float triple = matchCost(origin+3.*pace);
                                    if (lap < .94*triple || ((disputed || lap < .97*fast) && lap < 1.04*triple)) {
                                        t = normal && spread > .5 && distance(actual,4.*pace+cur(1)) < .20 && lap > .84*pair ? 2 : 3;
                                        older = false; chain = -5.; saved = pace/ratio;
                                    }
                                }
                            }
                        }
                    }
"""
        + s[end:]
    )
    s = flint.once(
        s,
        "base+=8) [[unroll]] for (int j=0; j<8;",
        "base+=4) [[unroll]] for (int j=0; j<4;",
    )
    s = flint.once(
        s,
        "[[unroll]] for (int i = 0; i < 40; i++) {",
        """// All later tests saturate at twenty changes.
            [[dont_unroll]] for (int base=0; base<40 && changed<20.; base+=4)
            [[unroll]] for (int j=0; j<4; ++j) {
                int i = base+j;""",
    )
    s = flint.once(
        s,
        "distance(actual,3.*pace) < distance(actual,2.*pace+cur(1))) {",
        """distance(actual,3.*pace) < distance(actual,2.*pace+cur(1)) &&
                            matchCost(seen-pc.jit.xy+3.*pace) < 1.04*matchCost(seen-pc.jit.xy+cur(1)+2.*pace)) {""",
    )

    files[p] = s
    # Scale Wren's learned residual before its existing display clamp.
    files[frag] = flint.once(files[frag], "1. * detail,", "(1. + .18*strong) * detail,")
    files[frag] = flint.once(
        files[frag], "dot(clean,vec4(.045))", "dot(clean,vec4(.10))"
    )
    return files


def sources(record):
    files = compose()
    if flint.base.r.pins(files) != record["source"]:
        raise ValueError("changed Lark replay")
    return files


def stage(output, tools):
    record = profile()
    return wren.stage_trial(output, tools, "lark", record, sources(record))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--tools", type=Path, required=True)
    args = p.parse_args()
    print(json.dumps(stage(args.output, args.tools), sort_keys=True))
