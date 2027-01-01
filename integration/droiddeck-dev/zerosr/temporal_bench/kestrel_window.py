"""Use a previous full jitter cycle to resolve a disputed first arrival.

The existing vote and motion estimates are available during lock-on.
Read a full-resolution baseline only on young, moving tracks with a
possible step. The previous and fifth previous source have the same
nominal jitter. They constrain speed without using the disputed frame.
Use the same solution for the GPU and integer accumulation paths.

A separate signal identifies the first two draws of a pan after a
stationary cycle. Only the renderer reads the resulting displacement.
It cannot vote for a different phase or change the camera observations.
"""

import kestrel_clock as clock
import kestrel_core as core
import kestrel_layout as layout

once = core.once


def ring(header):
    """Add one set per bank and physical head, removing the two fixed sets.

    The shared pipeline already supplies ten texture slots. The last
    three here are the original images at ages 0, 1 and 5, before any
    accumulation. Capacity alone does not establish valid contents.
    """
    header = once(header, "phase[b], 12, 1", "phase[b], 13, 1")
    h = once(header, "solve, tally[2], coarse", "solve, tally[2][JSR_HIST_N], coarse")
    h = once(
        h,
        "(6u + 3u * (uint32_t)post) + 2u * ACC_LEVELS + 3u",
        "(8u + 3u * (uint32_t)post) + 2u * ACC_LEVELS + 1u",
    )
    h = once(h, layout.BIND, "    for (int b = 0; b < 2; ++b) {")
    mark = "            const struct jsr_img *cur = &g_jsr_hist[head];"
    h = once(
        h,
        mark,
        mark
        + """
            ACC_SET(&t->tally[b][head], &m->vote[0], &m->vote[1], &m->vote[2],
                    &m->phase[b], &m->fine, &m->raw[!b], &m->raw[b], cur,
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 1)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 5)]);""",
    )
    h = once(
        h,
        "            ACC_RUN(ACC_TALLY, t->f.tally, m->tally[0], t->tally[b]);",
        """            /* Match the old projection pair in the actual source ring. An
             * older worker result can have fewer predecessors than the head. */
            pc.st[2] = (float)(any && jsr_has_sources(g_jsr_slots, g_jsr_head, head, g_jsr_history.count, 6) &&
                    jsr_source_cycle(g_acc_label, g_jsr_slots, g_jsr_head, head, g_jsr_history.count, t->c.depth + 1) &&
                    jsr_same_projection(&g_acc_label[head], &g_acc_label[jsr_history_slot(g_jsr_slots, head, 4)], 4) &&
                    jsr_same_projection(&g_acc_label[head], &g_acc_label[jsr_history_slot(g_jsr_slots, head, 5)], 5) ? t->c.depth : 0);
            ACC_RUN(ACC_TALLY, t->f.tally, m->tally[0], t->tally[b][head]);
            pc.st[2] = 0.0f;""",
    )
    # The depth is the number of accepted sources including the old
    # head. Limit the earlier motion fit to projections with measured
    # steps. Other users of the cursor only test depth >= 4.
    return once(
        h,
        "t->c.depth < 4 ? t->c.depth + 1 : 4;",
        "t->c.depth < 5 ? t->c.depth + 1 : 5;",
    )


SOURCES = """layout(set=0,binding=7) uniform sampler2D u_camera;
layout(set=0,binding=8) uniform sampler2D u_before;
layout(set=0,binding=9) uniform sampler2D u_repeat;
"""

# Tally row nine is private to the estimator. The ordinary votes still
# occupy rows zero through eight. Columns zero and one are the short
# estimator. Two stores the baseline (now), differential check (ago)
# and mean tile displacement (all). Columns four through six estimate
# the current displacement under two, three and four elapsed steps.
FIT = """
float readY(sampler2D image, vec2 xy) {
    return dot(textureLod(image,xy,0.).rgb,vec3(.25,.5,.25));
}
vec4 drifts(sampler2D source, vec2 a, float span) {
    vec2 dif=span/pc.size.xy;
    return vec4(readY(source,a),readY(source,a+vec2(dif.x,0.)),
                readY(source,a+vec2(0.,dif.y)),readY(source,a+dif));
}
// Weighted 2x2 normal equations on a grid of four-sample patches.
// The error is in squared source pixels. Reject flat and edge-only
// evidence, which cannot constrain motion along both axes.
vec3 measureStep(sampler2D curImage,sampler2D oldImage,vec2 initial,
                  float zoom, float width,float delta,float bias,float eps,int count) {
    vec2 pix=zoom/pc.size.xy;
    vec2 ref=round(initial/zoom);
    vec2 step=mix(ref,initial/zoom,bias);
    vec3 m=vec3(0.),b=vec3(0.);
    [[dont_unroll]] for(int n=0;n<count;++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));
        vec2 point=(floor(site/pix)+.5*(ref-step+1.-width)+delta)*pix;
        vec4 nearY=drifts(curImage,point,zoom*width);
        vec4 farY=drifts(oldImage,point+step*pix,zoom*width);
        vec4 total=(.25/width)*(nearY+farY);
        vec2 g=vec2(total.y-total.x,total.z-total.x)+vec2(total.w-total.z,total.w-total.y);
        float e=dot(nearY-farY,vec4(.25));
        float w=1./(eps/65025.+dot(g,g)+e*e);
        m+=w*g.xyx*g.xyy;
        b+=w*e*vec3(g,e);
    }
    float d=m.x*m.y-m.z*m.z;
    vec2 v=(m.yx*b.xy-m.z*b.yx)/max(d,.0001);
    float trace=m.x+m.y;
    float error=2.*zoom*zoom*max(0.,b.z-dot(v,b.xy))/max(.01,trace);
    return vec3(zoom*(step+v),d>.025*trace*trace && trace>2. ? error : 100.);
}


// When the phase wraps, the last accepted image should be centred
// between two equal camera steps. Compare the two residuals with a
// common middle-image gradient. The unknown subpixel error in the
// estimated displacement cancels to first order. For near cancellation
// of one camera step by the next phase, test a single step instead:
// scale the older four-step residual by one quarter and remove jitter.
vec3 centered(vec2 jump, bool wrap) {
    float fraction=wrap?1.:.25;
    vec2 ahead=wrap?jump:fraction*jump+pc.jit.zw-pc.jit.xy;
    vec2 pix=1./pc.size.xy;
    float width=wrap?.75:1.;
    vec3 m=vec3(0.),b=vec3(0.);
    [[dont_unroll]] for(int n=0;n<128;++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));
        vec2 point=(floor(site/pix)+(wrap?1.:.5)-.5*width)*pix;
        vec4 y=drifts(u_before,point,width);
        vec4 d=drifts(u_camera,point-ahead*pix,width)-y+
               fraction*(drifts(u_repeat,point+jump*pix,width)-y);
        vec4 total=(.5/width)*y;
        vec2 g=vec2(total.y-total.x,total.z-total.x)+vec2(total.w-total.z,total.w-total.y);
        float e=dot(d,vec4(.25));
        float w=1./(1./65025.+dot(g,g)+.5*e*e);
        m+=w*g.xyx*g.xyy;
        b+=w*e*vec3(g,e);
    }
    float det=m.x*m.y-m.z*m.z;
    vec2 v=(m.yx*b.xy-m.z*b.yx)/max(det,.0001);
    float trace=m.x+m.y;
    float error=2.*max(0.,b.z-dot(v,b.xy))/max(.01,trace);
    return vec3(v,det>.025*trace*trace && trace>2. ? error : 100.);
}
vec4 earlyFit(int id) {
    vec2 ratio = pc.size.xy/pc.size.zw;
    float area=ratio.x*ratio.y;
    if (pc.cfg.w<.5 || pc.st.x<.5 || pc.st.y>.5 || pc.st.z<.5 || area<=.40 || area>=.50
        || min(pc.size.x/128.,pc.size.y/80.)<=6.) return vec4(0.);
    vec4 track=texelFetch(u_was,ivec2(11,0),0);
    float age=texelFetch(u_was,ivec2(10,0),0).z;
    // Cover every observable step of the baseline. The very first
    // projection has no flow. Until lock, the raw ring can be older
    // than the first available camera measurement.
    if (track.z+.45<pc.st.z-1.) return vec4(0.);
    vec2 v=track.xy*ratio;
    if (texelFetch(u_was,ivec2(0,0),0).z>.5 || abs(texelFetch(u_was,ivec2(8,0),0).y)>.5
        || (age>4.5 && track.z>5.1) || track.z<1.55 || track.w<.5 || length(v)<.5 || length(v)>1.65) return vec4(0.);
    vec2 origin=pc.jit.zw-pc.jit.xy;
    vec4 summary=vec4(0.);
    [[dont_unroll]] for(int i=0;i<24;i++){
        vec2 site=(vec2((5*i)%8,(i/8)*2+(i%2))+.5)/vec2(8,6);
        vec4 f=texelFetch(u_fine,ivec2(site*vec2(textureSize(u_fine,0))),0);
        vec2 flow=clamp(f.xy,vec2(-4.),vec2(4.))*ratio;
        if (f.w>.004)
            summary+=vec4(flow,1.,float(dot(flow,v)>1.55*dot(v,v)));
    }
    vec2 mean=summary.xy/max(1.,summary.z);
    // Compare the current exposure only after a coherent step.
    float ahead=dot(mean,v)/dot(v,v);
    bool closeStep=length(v+cur(1))<.33;
    if (summary.z<5. || (summary.w<2. && distance(mean,v)<(closeStep?.13:.23)) || ahead<.55)
        return vec4(0.);
    bool longStep = ahead>2.1;
    if (!longStep && id>2) return vec4(0.);
    if (id==2 && ahead>2.9) return vec4(0.);
    // Four ticks between observations at the same phase before this arrival.
    if (id==0) {
        vec3 coarse=measureStep(u_before,u_repeat,4.*v,1.5,.875,0.,.5,9.,56);
        vec3 fine=measureStep(u_before,u_repeat,coarse.xy,2.,.625,.5,.5,2.,96);
        if (distance(.25*fine.xy,v)>.255 || fine.z>1.15) return vec4(0.);
        ago.xyz=longStep || closeStep?centered(fine.xy,longStep):vec3(0.,0.,100.);
        ago.w=float(!longStep && closeStep);
        all.xy=mean;
        return vec4(fine,1.);
    }
    float factor=float(id);
    // Each hypothesis starts between a slip and a change of speed.
    vec2 seed=factor*v+.5*(origin+origin+cur(id-1));
    vec3 coarse=measureStep(u_camera,u_before,seed,1.5,.875,0.,.5,9.,56);
    vec3 fine=measureStep(u_camera,u_before,coarse.xy,1.,.875,0.,1.,2.,96);
    return vec4(fine.xy-origin,fine.z,1.);
}
"""
DECIDE = """
int opening(out vec2 nominal, bool faster) {
    vec4 prior=texelFetch(u_now,ivec2(2,9),0);
    nominal=.25*prior.xy;
    if (prior.w<.5 || prior.z>1.15 || length(nominal)<.49) return -1;
    vec4 two=texelFetch(u_now,ivec2(4,9),0);
    vec4 three=texelFetch(u_now,ivec2(5,9),0);
    vec4 four=texelFetch(u_now,ivec2(6,9),0);
    vec4 base=texelFetch(u_all,ivec2(2,9),0);
    // Unmeasured hypotheses carry w=0, including on the first valid draw.
    vec4 a=three.z+.025<four.z ? three : four;
    if (four.w<.5) a=two;
    if (two.w>.5 && two.z+.02<a.z) a=two;
    if (a.w<.5) return -1;
    if (a.z>1.) return -1;
    float multiplier=dot(a.xy,nominal)/dot(nominal,nominal);
    vec2 direct=clamp(multiplier,1.,4.)*nominal;
    float line=distance(a.xy,direct);
    float regular=distance(a.xy,round(clamp(multiplier,1.,4.))*nominal);
    float one=distance(a.xy,2.*nominal+cur(1));
    float pair=distance(a.xy,3.*nominal+cur(2));
    float lap=distance(a.xy,prior.xy+cur(3));
    float rest=min(one,pair);
    vec4 test=texelFetch(u_ago,ivec2(2,9),0);
    // A forward step may almost cancel a change in sample position.
    // Both the tile displacement and differential fit must support it.
    if (test.w>.5 && test.z<.82 && length(a.xy-nominal)<.48) {
        vec2 offset=nominal+cur(1);
        float gap=length(offset);
        if (gap>.085 && dot(test.xy,offset)>.65*gap*gap &&
           dot(base.xy-nominal,offset)>.44*gap*gap &&
           distance(test.xy,offset)<min(.14,length(test.xy))) return 1;
    }
    // A nearly straight acceleration can also fit the four-step estimate.
    if (lap<.36 && rest>.22) {
        if (test.w>.5) return -1;
        float gap=length(test.xy);
        float rival=distance(prior.xy+cur(3)+test.xy,3.*nominal);
        if (test.z<1.35 && gap<.15 && gap+.025<rival && (line>.12 || gap<.07))
            return 3;
        if (gap>.10 && line<.145 && regular<.27) return 0;
    }
    // A displacement far along the pan may also fit a missing pair.
    // Only the component perpendicular to the pan distinguishes it
    // from continuous acceleration. Check the registration and the
    // independent tile estimate on that axis before accepting it.
    if (pair<.34 && line<.28 && lap>.28) {
        vec2 side=cur(2)-nominal*(dot(cur(2),nominal)/dot(nominal,nominal));
        float width=dot(side,side);
        // With independent support for acceleration, require at least
        // half the expected transverse displacement on average.
        float floor=faster ? 1. : .75;
        if (width>.05 && dot(side,a.xy+base.xy)<floor*width && pair>.105) return 0;
    }
    if (line<.255 && line+.060<min(lap,rest)) return 0;
    if (one<.245 && one+.07<min(regular,min(lap,pair)) && one<line+.085) return 1;
    if (pair<.255 && pair+.07<min(regular,min(lap,one)) && pair<line+.080) return 2;
    if (lap<.21 && lap+.065<min(line,rest)) return 3;
    // The tile mean lags on a sudden speed change. A clear coarse
    // fit can reject a single loss if the independent source fit also
    // prefers faster motion and neither longer jump explains the image.
    if (faster && multiplier>2.4 && line+.12<one && min(pair,lap)>.21) return 0;
    return -1;
}
"""
CANCEL = """            // A four-phase pan can cancel the sample offset exactly.
            // Before interpreting an identical frame as a repeat, check
            // whether the preceding independent motion also predicts it.
            if (onHold && prior==0 && track.y<=0. && pc.st.y<.5 &&
                min(pc.size.x/128.,pc.size.y/80.)>6.) {
                vec2 ratio = pc.size.xy/pc.size.zw;
                float area = ratio.x*ratio.y;
                vec4 camera=texelFetch(u_was,ivec2(11,0),0);
                if (area>.40 && area<.50 && camera.z>1.65 && camera.w>.75 &&
                    memory.z>1.5 && distance(camera.xy*ratio,memory.xy)<.15 &&
                    length(camera.xy*ratio+seen-pc.jit.xy)<.125) {
                    onHold = false;
                    t = prior;
                    older = false;
                }
            }
"""

ACCEPT = """                    // During startup the tile mean alone can jump when the
                    // sampling phase changes. Require a matching independent
                    // camera step before accepting a two-loss interpretation.
                    if (prior==0 && t==2 && !following && pulse==-1 &&
                        memory.z<=3. && costs[2]>.39 &&
                        texelFetch(u_ago,ivec2(0,9),0).x==-2.) {
                        vec4 camera=texelFetch(u_now,ivec2(0,9),0);
                        if (camera.z>=2.8 && camera.w>.7 && spread<.48 &&
                            distance(camera.xy*ratio,pace)<.43) {
                            t = 0; older = false; chain = 0.; saved = pace/ratio;
                        }
                    }
                    if (prior==0 && !following) {
                        vec2 nominal;
                        int decision=opening(nominal, pulse==(FIRM|CLEAR));
                        if (decision>=0 && (t!=0 || distance(actual,nominal)>(decision==1?.18:.30))) {
                            bool rush=length(actual)>1.57*max(length(nominal),length(pace));
                            if (decision!=0 || t!=0 || rush) {
                                // Mark an independent long-baseline decision
                                // for one frame. The ordinary countdown then resumes.
                                t=decision; older=false;
                                chain=decision!=0 || rush ? -7. : 0.;
                                saved=nominal/ratio;
                                if (decision!=0 || rush) {pace=nominal;ready=true;}
                            }
                        }
                    }
                    // A jolt can leave a second false vote when the velocity
                    // has already returned to its pre-jump value.
                    if (track.y< -6.5 && t!=prior) {
                        vec4 direct=texelFetch(u_now,ivec2(0,9),0);
                        if (direct.w>.6 && distance(direct.xy*ratio,track.zw*ratio)<.19) {
                            t=prior; older=false; chain=-4.; saved=track.zw;
                        }
                    }
"""


# With no usable pan, the old filter is still appropriate on a static
# jitter cycle. Compare like projections so sampling phase cannot look
# like motion. Zero age already means an invalid camera observation.
# Its negative confidence affects only the filter's fallback choice.
# A negative value is valid only with zero observation age. Reserve
# -2 for startup, separately from a verified repeat (-1).
STILL = """
            // Refine only the first displacement after exact stationary
            // observations. Keep this separate from the phase estimate.
            if (at.x==0 && pc.st.z>.5 && now.z>.5 && now.z<1.5 &&
                texelFetch(u_was,ivec2(11,0),0).w==-1.) {
                vec2 origin=pc.jit.zw-pc.jit.xy;
                vec2 r=pc.size.xy/pc.size.zw;
                vec2 first=now.xy*r+origin;
                vec3 fit=measureStep(u_camera,u_before,first,1.5,.875,0.,.5,9.,56);
                all.xyz=vec3((fit.xy-origin)/r,fit.z);
            }
            if (at.x==0 && now.z==0. && pc.cfg.w>.5 &&
                min(pc.size.x/128.,pc.size.y/80.)>6.) {
                now.w=-2.;
                float area=(pc.size.x/pc.size.z)*(pc.size.y/pc.size.w);
                if (pc.st.z>.5 && pc.st.y<.5 && area>.40 && area<.50) {
                    int differences=0;
                    [[dont_unroll]] for (int i=0;i<16 && differences<4;i++) {
                        vec2 uv=.07+.86*fract(vec2(.754877666,.56984029)*(float(i)+.5));
                        ivec2 address=ivec2(uv*pc.size.xy);
                        vec3 a=texelFetch(u_before,address,0).rgb;
                        vec3 b=texelFetch(u_repeat,address,0).rgb;
                        differences+=int(any(notEqual(a,b)));
                    }
                    now.w=smoothstep(0.,4.,float(differences))-1.;
                }
            }"""


# Keep display age outside the camera estimate. The phase solver
# continues to see the original inputs and never reads this lane.
START = """    if (at.x == 12) {
        // The old exposures are still at the pre-pan position. Only
        // certify the first two draws after a verified stationary cycle.
        o=vec4(0.);
        if (pc.cfg.w>.5 && pc.st.x>.5 && pc.st.y<.5) {
            vec4 current=texelFetch(u_now,ivec2(0,9),0);
            vec4 last=texelFetch(u_was,ivec2(11,0),0);
            if (current.z>.5 && current.z<=2. && current.w>0.) {
                if (last.z==0. && last.w==-1. && current.z<1.5) {
                    o.x=1.;
                    o.yzw=texelFetch(u_all,ivec2(0,9),0).xyz;
                }
                else if (current.z>1.5 &&
                         texelFetch(u_was,ivec2(12,0),0).x==1.) {
                    o.x=2.;
                    vec4 first=texelFetch(u_was,ivec2(7,0),0);
                    float tight=(1.-smoothstep(.012,.070,first.z))*smoothstep(.85,.98,first.w);
                    o.yz=first.xy;
                    o.w=tight*min(last.w,current.w);
                }
            }
        }
        return;
    }
"""


def compose(files):
    """Extend the training layout only for the integrated replay."""
    files[core.v.PASS] = ring(files[core.v.PASS])
    tally = once(
        files[layout.TALLY], "vec4 observation;", SOURCES + "vec4 observation;"
    )
    tally = once(tally, "void main() {", FIT + "void main() {")
    tally = once(tally, "now = observation;", "now = observation;" + STILL)
    step = "        if (at.x < 2) {"
    files[layout.TALLY] = once(
        tally,
        step,
        "        if (at.x==2 || (at.x>=4 && at.x<=6)) now=earlyFit(at.x-2);\n" + step,
    )
    phase = once(files[core.PHASE], "void main() {", DECIDE + "void main() {")
    # Keep these independent exits in lane order. Reject older motion
    # histories before reading the previous opening. Both matter to
    # register allocation for the phase fragment on Adreno 740.
    entry = clock.SAVE + "\n"
    phase = once(phase, entry, entry + START)
    marker = "            if (onHold && prior != 0 && track.y <= 0. && pc.st.y < .5 &&"
    phase = once(phase, marker, CANCEL + marker)
    anchor = "                    // Learn pace on ordinary arrivals."
    files[core.PHASE] = once(phase, anchor, ACCEPT + anchor)
