"""Compile the signed-motion reconstruction and its two controls.

The prior reconstruction supplies four aligned luma samples. An
additional horizontal interpolation at each camera phase separates fine
structure from interpolation blur. The new projection sees motion in
both directions. The direction-dependent part adds four signals to each
projection. It fades to zero as motion approaches either axis.
A separate rank-four head covers denser input near the top of the
trained scale range. It adds two features to the motion context,
source pixel density and its product with signed horizontal motion. Its
output changes only displayed luma. The retention control tests how
much of the gain comes from changing the temporal filter. All trial arms
share the same phase decision, pan estimate and reprojection age. The
training probe retains the original motion estimator and sample order.
"""

import math

import kestrel_core as core

once = core.once
INPUTS = ("difference", "boost", "horizontal", "tap3", "tap4")
CONTEXT = ("state0", "state1", "phase01", "phase23", "magnitude", "motion")
HISTORY = """            float benefit = band * projected * smoothstep(3./255.,15./255.,range);
            float agreement = smoothstep(.46,.70,travel.z);
            alpha = clamp(alpha + mix(.13,.045,agreement) * benefit, .27, .97);
            cubic += mix(.045,.137,agreement) * benefit * (cubic-M);
"""
# Reduce retention away from the line of motion in the training examples.
# Squaring the cosine treats forward and reverse equally.
DIRECTION = """    vec2 axis = vec2(travel.x-.4*travel.y, .4*travel.x+travel.y);
    float agreement = smoothstep(.4,.96,axis.x*axis.x/max(.01,dot(axis,axis)));
    projected = detailGain * mix(.18,1.,agreement);
"""
# Per-draw constants. The steep contribution also requires agreement
# between both motion estimates. Both transitions are continuous.
RESPONSE = """    response = max(1.0*slope, detailGain * smoothstep(0.,.82,detailGain)
                    * mix(.245,1.,1.-smoothstep(.535,.62,abs(travel.y))));
    response *= (.615 * (1.+0.8*(1.-smoothstep(.40,.432,(pc.size.x/pc.size.z)*(pc.size.y/pc.size.w)) *
                    (1.-smoothstep(.456,.50,(pc.size.x/pc.size.z)*(pc.size.y/pc.size.w))))) *
                    (1.-.26*smoothstep(.46,.70,travel.z)));
"""
# Match the horizontal coordinate in placed() so that the same
# weight calculation can feed both the tight and the mixed samples.
# The vertical coordinate still uses ordinary linear interpolation.
SPLIT = """
mediump float splitX(mediump sampler2D p, vec2 c, vec2 unit) {
    float a = fract(c.x);
    vec2 d = vec2(a,1.-a);
    vec2 q = mix(d*d*d*d,d*d,.28);
    vec2 uv = vec2(floor(c.x)+.5+q.x/(q.x+q.y),c.y+.5);
    return dot(textureLod(p,uv*unit,0.).rgb,vec3(.25,.5,.25));
}
"""
NETWORK = """
            if (response > 0.) {
                mediump vec4 difference = loose - shown.x;
                mediump vec4 magnitude = min(vec4(1.5),abs(difference)/(range+.025)) - .25;
                mediump vec4 phase01 = abs(2.*fract(vec4(a0,a1))-1.)-.5;
                mediump vec4 phase23 = abs(2.*fract(vec4(a2,a3))-1.)-.5;
                mediump vec4 horizontal = @SPLIT@ - loose;
                mediump vec4 motion = vec4(travel.xy,portion-.5,state2.z);
                mediump float tilt=smoothstep(.56,.72,min(abs(travel.x),abs(travel.y)));
                mediump vec4 expert=tilt*vec4(1.,travel.x,state0.w,state1.w);
                mediump vec4 split=tilt*tap3;
                mediump float restored = @PROJECTION@;
                mediump float aperture=smoothstep(0.405,0.475,area)*(1.-tilt);
                if (aperture>0.) {
                    mediump vec2 density=(2.*smoothstep(.42,.47,area)-1.)*vec2(1.,travel.x);
                    restored += aperture * (@SCALE@);
                }
                shown.x += response * arcGate * clamp(restored,-7./255.,7./255.);
            }"""


def dot(names, weights):
    if len(weights) != 4 * len(names) or not all(math.isfinite(x) for x in weights):
        raise ValueError("invalid projection values")
    terms = []
    for i, name in enumerate(names):
        coefficients = ",".join(f"{v:.8e}" for v in weights[4 * i : 4 * i + 4])
        terms.append(f"dot(vec4({coefficients}),{name})")
    return "(" + "+".join(terms) + ")"


def scale_projection(weights):
    """A density offset and a signed motion slope for each blend term."""
    if (
        set(weights) != {"left", "right"}
        or len(weights["left"]) != 4
        or len(weights["right"]) != 4
        or len({len(row) for row in weights["right"]}) != 1
    ):
        raise ValueError("wrong upper-scale projection dimensions")

    def gate(row):
        # Retain the original 24 columns for the parent scale projection.
        if len(row) == 24:
            return dot(CONTEXT, row)
        if len(row) != 26 or not all(math.isfinite(v) for v in row):
            raise ValueError("invalid scale projection")
        return f"({dot(CONTEXT, row[:24])} + dot(vec2({row[24]:.8e},{row[25]:.8e}),density))"

    return " +\n                    ".join(
        f"{dot(INPUTS, values)} * max({gate(gates)},0.)"
        for values, gates in zip(weights["left"], weights["right"], strict=True)
    )


# When the tile estimate briefly moves on an almost stationary camera,
# reduce the transient display gain. Use the low-speed observation only
# with enough support. A real moving camera keeps its full response.
STEADY = """    vec4 trend = texelFetch(u_phase, ivec2(10,0), 0);
    vec2 expected = trend.xy * pc.size.zw / pc.size.xy;
    float drift = length(expected);
    float suspect = smoothstep(1.,2.,trend.z) * (1.-smoothstep(.125,.25,drift))
        * (1.-smoothstep(.60,1.,length(v.xy)));
    float cautious = suspect * smoothstep(.1,.2,v.z);
    // The whole-camera fit may reject a slow pan. Still admit coherent
    // local flow or a stable velocity sustained over more than one frame.
    vec4 measured = texelFetch(u_phase,ivec2(11,0),0);
    float reliable = smoothstep(1.,2.,trend.z) * smoothstep(.28,.39,drift)
                   * (1.-smoothstep(.14,.24,distance(v.xy,expected)));
    // A newly estimated local velocity can come from one object.
    // Require strong agreement across tiles until it persists.
    reliable *= max(smoothstep(2.,4.,trend.z),smoothstep(.90,.98,v.w));
    // A slower pan can have broader local disagreement while both
    // estimates place its centre in the same small fraction of a pixel.
    float centred = smoothstep(1.,2.,trend.z)*smoothstep(.35,.49,drift)*
                    smoothstep(.90,.955,v.w)*(1.-smoothstep(.025,.058,distance(v.xy,expected)));
    float scatter = smoothstep(.060,.080,v.z/(1.+1.5*max(reliable,centred)));
    // Local variation alone cannot veto a coherent fast pan. The
    // estimates must agree in magnitude and direction over time.
    scatter *= 1.-smoothstep(.72,1.,drift)*smoothstep(.30,.70,reliable);
    // In startup there is no full cycle to compare yet. Require a
    // second sign of disagreement before reducing history here.
    float changed = measured.w < -1. ? smoothstep(.14,.18,v.z)*(1.-smoothstep(.88,.98,v.w)) : 1.+min(0.,measured.w);
    cautious=max(cautious,(1.-smoothstep(0.,.8,measured.z))*changed*scatter);
    float canvas = (pc.size.x/pc.size.z)*(pc.size.y/pc.size.w);
    cautious *= smoothstep(6.,8.,min(pc.size.x/128.,pc.size.y/80.))
        * smoothstep(.40,.432,canvas)*(1.-smoothstep(.456,.50,canvas));
    part *= 1.-cautious;"""


def projection(fit, adapter):
    """Compile six products of signed signals and rectified context."""
    left, right = fit["left"], fit["right"]
    shape = 6, 20, 24, 7.0
    if tuple(fit["meta"][k] for k in ("rank", "taps", "context", "cap")) != shape:
        raise ValueError("wrong motion head")
    if len(left) != 20 or any(len(x) != 6 for x in left) or len(right) != 6:
        raise ValueError("wrong projection dimensions")

    if len(adapter) != 6 or any(len(row) != 8 for row in adapter):
        raise ValueError("wrong angle projection dimensions")
    return " +\n                    ".join(
        f"({dot((*INPUTS, 'split'), (*values, *extra[4:]))} * max({dot((*CONTEXT, 'expert'), (*gates, *extra[:4]))},0.))"
        for values, gates, extra in zip(
            zip(*left, strict=True), right, adapter, strict=True
        )
    )


def compose(
    files,
    fit=None,
    adapter=None,
    scale=None,
    *,
    network=True,
    history=True,
    training=False,
):
    core.display(files, HISTORY if history else "")
    if not training:
        part = "    float part = texelFetch(u_phase, ivec2(8, 0), 0).x;"
        files[core.QUAD] = once(files[core.QUAD], part, part + "\n" + STEADY)
        # Negative values in the spare confidence lane carry the
        # still-cycle result. Never pass them on as a negative blend.
        files[core.QUAD] = once(
            files[core.QUAD],
            "        vec4 pan = texelFetch(u_phase,ivec2(11,0),0);",
            """        vec4 pan = measured;
        pan.w=max(0.,pan.w);
        vec4 opening=texelFetch(u_phase,ivec2(12,0),0);
        if (opening.x==1. && chain==0.) {
            float partial=smoothstep(.030,.105,v.z)*(1.-smoothstep(.36,.60,opening.w));
            float weight=partial*(1.-smoothstep(.31,.56,distance(pan.xy,opening.yz)));
            pan.xy=mix(pan.xy,opening.yz,.90*weight);
        }
        if (opening.x==2. && chain==0.) {
            float second = opening.w*(1.-smoothstep(.28,.46,distance(pan.xy,opening.yz)));
            pan.xy=mix(pan.xy,opening.yz,.77*second);
        }""",
        )
        # Where the independent motion estimates agree, compensate
        # for the camera fit understating speed on fine detail. Do
        # this before the soft quarter-pixel bias. This calibration
        # only affects the render path. Keep the clock independent.
        bias = "        vec2 bias = round(4.*pan.xy)*.25-pan.xy;"
        files[core.QUAD] = once(
            files[core.QUAD],
            bias,
            """        float support = smoothstep(.89,.97,v.w)*smoothstep(1.,2.,pan.z)
                      * (1.-smoothstep(.13,.23,distance(v.xy,pan.xy)));

        // Avoid a change in history confidence as a coherent, shallow
        // pan moves from a local estimate to a settled camera estimate.
        float level=float(chain==0.)*reach*sound*smoothstep(.89,.975,v.w)*
                    (1.-smoothstep(.105,.23,distance(pan.xy,v.xy)))*
                    smoothstep(.84,1.035,max(a.x,a.y))*
                    smoothstep(.20,.32,min(a.x,a.y))*
                    (1.-smoothstep(.42,.55,min(a.x,a.y)));
        k=max(k,level);
        vec2 major = smoothstep(vec2(.65),vec2(.98),abs(pan.xy));
        vec2 pending = smoothstep(vec2(.02),vec2(.065),abs(round(4.*pan.xy)*.25-pan.xy));
        vec2 lift = min(.13*vec2(1.),max(vec2(0.),1.5*(abs(v.xy)-abs(pan.xy))));
        pan.xy += sign(pan.xy)*support*pending*major*lift;
        // A component longer than one output pixel is often
        // underestimated by both the filtered camera and the tiles.
        // Extend the quarter-step shoulder only on a settled track
        // with strong evidence on the orthogonal axis as well.
        vec2 delta=round(4.*pan.xy)*.25-pan.xy;
        vec2 coupled=1.-smoothstep(vec2(.028),vec2(.082),abs(delta.yx));
        vec2 stable=smoothstep(vec2(1.),vec2(1.13),abs(pan.xy))*coupled;
        float settled=smoothstep(1.,3.,pan.z)*smoothstep(.89,.96,v.w)
                     *(1.-smoothstep(.16,.30,distance(v.xy,pan.xy)));
        vec2 positive=smoothstep(vec2(0.),vec2(.035),delta*sign(pan.xy));
        pan.xy += .72*settled*stable*delta*positive*
                  (1.-smoothstep(vec2(.082),vec2(.119),abs(delta)));
"""
            + bias,
        )
    # A steep diagonal has enough displacement for registration even
    # when neither axis alone does. Blend toward its Euclidean length as
    # the shorter component becomes reliable. Preserve the axial limit.
    files[core.QUAD] = once(
        files[core.QUAD],
        "        float light = smoothstep(.85,1.14,max(a.x,a.y))*smoothstep(.30,.42,min(a.x,a.y));",
        """        float speed = mix(max(a.x,a.y),length(a),smoothstep(.54,.72,min(a.x,a.y)));
        float light = smoothstep(.85,1.14,speed)*smoothstep(.30,.42,min(a.x,a.y));""",
    )
    # On smooth gradients, taper the correction from current and prior
    # luma and let the current observation dominate at very low range.
    # It cannot recur. The display low pass below this block still runs.
    anchor = "        shown.x = mix(shown.x, accumulated + (2. * pc.st.w * alpha + sharpen) * was, usage);"
    frag = once(
        files[core.FRAG],
        anchor,
        anchor
        + """
        shown.x += 0.8 * band * usage * detailGain * (1.-smoothstep(1.,7.,range*255.))
                 * (now.x-shown.x+.1*(1.-detail)*lap);""",
    )
    frag = once(
        frag,
        "6.,16.,range*255.)) * dot(clean,vec4(.28))",
        "4.,11.,range*255.)) * dot(clean,vec4(.175))",
    )
    # Keep the capped range live across both projections. It is never
    # recovered from the rounded, shifted scale1 component.
    frag = once(
        frag,
        "        mediump vec4 scale1 = ",
        """        mediump float cappedRange = min(1.5,range*4.);
        mediump vec4 scale1 = """,
    )
    frag = once(frag, "min(1.5,range*4.)-.45", "cappedRange-.45")
    frag = once(frag, "min(1.4,range*4.)-.5", "min(1.4,cappedRange)-.5")
    if history:
        for key, word in ((core.QUAD, "out"), (core.FRAG, "in")):
            field = f"layout(location = 7) flat {word} float detailGain;"
            ext = f"\nlayout(location = 8) flat {word} float projected;"
            if key == core.QUAD:
                vert = once(files[key], field, field + ext)
                marker = "    src = uv * pc.size.xy - .5;"
                files[key] = once(vert, marker, DIRECTION + marker)
            else:
                frag = once(frag, field, field + ext)
    if network or training:
        vert = files[core.QUAD]
        check = (
            "    if (pc.cfg.w > .5 && chain <= 0. && distance(move,pc.jit.xy)<.05) {"
        )
        vert = once(vert, check, "    float slope = 0.;\n" + check)
        axes = "        vec2 axes=abs(travel.xy);"
        vert = once(
            vert,
            axes,
            axes
            + """
        slope = k * smoothstep(.56,.72,min(axes.x,axes.y))*(1.-smoothstep(.82,.96,min(axes.x,axes.y)))
                     * smoothstep(.75,.90,axes.x);""",
        )
        start = "    src = uv * pc.size.xy - .5;"
        # Only the probe retains a vertex response without a projection.
        # The display can use the persistent tile fit when the
        # single camera estimate has no support. Do not modify
        # the training capture's response or any history writes.
        output = RESPONSE
        if not training:
            output = once(
                output,
                "    response *= (.615 *",
                """    vec2 movement = abs(travel.xy);
    float fallback = reliable * (1.-smoothstep(0.,1.,measured.z))
                   * smoothstep(.94,.99,v.w)
                   * smoothstep(.92,1.13,max(movement.x,movement.y))
                   * smoothstep(.29,.43,min(movement.x,movement.y))
                   * (1.-smoothstep(.53,.67,min(movement.x,movement.y)))
                   * (1.-smoothstep(1.4,1.7,max(movement.x,movement.y)));
    response = max(response,.68*fallback);
    response *= (.615 *""",
            )
        vert = once(vert, start, output + start)

        def fields(src, qualifier):
            end = f"layout(location = 7) flat {qualifier} float detailGain;"
            if history:
                end = f"layout(location = 8) flat {qualifier} float projected;"
            extra = f"\nlayout(location = 9) flat {qualifier} float response;"
            return once(src, end, end + extra)

        files[core.QUAD] = fields(vert, "out")
        frag = fields(frag, "in")
    if training:
        if network or not history:
            raise ValueError("invalid orientation probe")
    elif network:
        frag = once(frag, core.SPLIT, SPLIT)
        head = NETWORK.replace("@SPLIT@", core.SAMPLES).replace(
            "@PROJECTION@", projection(fit, adapter)
        )
        code = scale_projection(scale)
        if len(scale["right"][0]) != 26:
            raise ValueError("expected the density-aware scale projection")
        head = once(head, "@SCALE@", code)
        frag = once(frag, core.ANCHOR, core.ANCHOR + head)
    else:
        frag = once(frag, core.SPLIT, "")
    if not training:
        vertex = files[core.QUAD]
        for io in ("in", "out"):
            field = f"layout(location = 6) flat {io} float portion;"
            label = field + f"\nlayout(location = 10) flat {io} float movingSteps;"
            if io == "out":
                vertex = once(vertex, field, label)
            else:
                frag = once(frag, field, label)
        start = "    src = uv * pc.size.xy - .5;"
        files[core.QUAD] = once(
            vertex,
            start,
            """    movingSteps=3.;
    {
        // Limit the offsets to the number of steps actually in
        // motion. At the first moving draw all three priors coincide.
        float since = texelFetch(u_phase,ivec2(12,0),0).x;
        float weight = smoothstep(.06,.48,measured.w);
        // If prior footprints still overlap, changing tap age can trade
        // the small spatial correction for more temporal error. Use the
        // swept distance along each axis of the separable input filter.
        vec2 extent = abs(measured.xy)*pc.size.xy/pc.size.zw;
        float span = smoothstep(.82,.96,extent.x+extent.y);
        float across = smoothstep(.14,.215,min(extent.x,extent.y));
        float fast = smoothstep(.862,.914,max(extent.x,extent.y))*smoothstep(.80,.94,measured.w);
        weight *= max(fast,span*across);
        if (since>0. && chain==0. && distance(move,pc.jit.xy)<.05)
            movingSteps=mix(3.,since,weight);
    }
"""
            + start,
        )
        frag = once(
            frag, "a2 = src + 2. * arcFlow", "a2 = src + min(2.,movingSteps) * arcFlow"
        )
        frag = once(frag, "a3 = src + 3. * arcFlow", "a3 = src + movingSteps * arcFlow")
        gate = "usage * portion * clamp((range*255.-3.)/12.,0.,1.)"
        if frag.count(gate) != 4:
            raise ValueError("unexpected number of detail blends")
        frag = frag.replace(gate, "detailWeight")
        frag = once(
            frag,
            "        float applied =",
            f"        float detailWeight = {gate};\n        float applied =",
        )
    files[core.FRAG] = frag if training else separate(frag)


def separate(frag):
    """End the moving branch after the stationary blend in the other arm.

    Nonzero usage requires a squared motion above .018 and positive
    support. The stationary blend ends at .015. The ramp requires zero
    sample count, where support is zero. The branches are therefore
    disjoint. Keep the optional post path and probe layout unchanged.
    """
    start = """        shown.x -= .60 * dot(tintAmount, vec2(.1404, .4304));
    }

#ifdef JSR_POST"""
    end = """    if (rampWeight > 0.)
        shown = mix(mix(shown, now, rampWeight), rampTarget, rampTrust);
#endif"""
    frag = once(
        frag,
        start,
        """        shown.x -= .60 * dot(tintAmount, vec2(.1404, .4304));
#ifdef JSR_POST
    }""",
    )
    return once(
        frag,
        end,
        """    if (rampWeight > 0.)
        shown = mix(mix(shown, now, rampWeight), rampTarget, rampTrust);
#else
    }
#endif""",
    )
