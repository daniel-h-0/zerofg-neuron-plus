"""Replace Kestrel's density projection without modifying its history.

The new head sees the sign of motion, scale and their interaction with
four reconstruction features. Its eight products share the same luma
guard and seven-code pre-gain limit as Kestrel.
"""

import json
import math
from pathlib import Path

import kestrel_core as core
import kestrel_display as head

WEIGHTS = Path(__file__).with_name("merlin_fit.json")
START = "                mediump float aperture=smoothstep(0.405,0.475,area)*(1.-tilt);"
END = (
    "                shown.x += response * arcGate * clamp(restored,-7./255.,7./255.);"
)
LAYER = """                mediump float reach=(max(smoothstep(.405,.475,area),smoothstep(.396,.421,area)*(1.-smoothstep(.445,.466,area))))*(1.-tilt);
                if (reach>0.) {
                    mediump vec2 density2=(2.*smoothstep(.42,.47,area)-1.)*vec2(1.,travel.x);
                    mediump vec4 auxiliary=density2.y*vec4(state0.yw,state1.xw);
                    restored += reach * (@TERMS@);
                }
"""


def weights():
    return json.loads(WEIGHTS.read_bytes())


def projection(data):
    if (
        set(data) != {"rank", "kind", "left", "right"}
        or type(data["rank"]) is not int
        or data["rank"] != 8
        or type(data["kind"]) is not int
        or data["kind"] != 2
    ):
        raise ValueError("expected an eight-term density replacement")
    for key, n in (("left", 20), ("right", 30)):
        rows = data[key]
        if (
            type(rows) is not list
            or len(rows) != 8
            or any(
                type(row) is not list
                or len(row) != n
                or any(type(v) not in (float, int) or not math.isfinite(v) for v in row)
                for row in rows
            )
        ):
            raise ValueError(f"invalid {key} matrix")
    terms = []
    for value, gate in zip(data["left"], data["right"], strict=True):
        luma = head.dot(head.INPUTS, value)
        state = head.dot(head.CONTEXT, gate[:24])
        extra = head.dot(("auxiliary",), gate[26:])
        density = f"dot(vec2({gate[24]:.8e},{gate[25]:.8e}),density2)"
        terms.append(f"({luma}*max({state}+{density}+{extra},0.))")
    return LAYER.replace("@TERMS@", " +\n                    ".join(terms))


def compose(files, data):
    src = files[core.FRAG]
    if (
        src.count(START) != 1
        or src.count(END) != 1
        or src.index(END) < src.index(START)
    ):
        raise ValueError("unexpected Kestrel density projection")
    files[core.FRAG] = (
        src[: src.index(START)] + projection(data) + src[src.index(END) :]
    )
