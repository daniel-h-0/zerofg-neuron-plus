"""Extend the phase vote for short tracks, consecutive disruptions and returns to steady motion."""

import kestrel_core as core

OPENING = """int opening(out vec2 nominal, bool faster, out int conditional) {
    conditional=0;
    vec4 prior=texelFetch(u_now,ivec2(2,9),0);
    nominal=.25*prior.xy;
    if (prior.w<.5 || prior.z>1.15 || length(nominal)<(prior.w>1.5?.31:.49)) return -1;
    vec4 two=texelFetch(u_now,ivec2(4,9),0);
    if (two.w< -1.5) {
        // A skipped phase must beat both constant pace and a speed
        // change before interrupting an ordinary observation.
        float projected=clamp(dot(two.xy,nominal)/dot(nominal,nominal),1.,4.);
        float direct=distance(two.xy,nominal*projected);
        float fast=distance(two.xy,nominal*round(projected));
        float gap=distance(two.xy,nominal*2.+cur(1));
        if (max(two.z,prior.z)<.30 && gap<.105 && gap+.080<mix(direct,fast,.50) &&
            gap+.08<min(distance(two.xy,3.*nominal+cur(2)),distance(two.xy,prior.xy+cur(3)))) {
            conditional=4;
            return 1;
        }
        return -1;
    }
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
    if (prior.w>1.5) {
        // Strong motion orthogonal to the ordinary step can be present
        // even when the length of the displacement barely changes.
        if (one<.083 && one+.095<min(regular,min(lap,pair)) &&
            max(prior.z,a.z)<.20 && line>.105) return 1;
        // Compare a speed increase against the closest sampled step
        // before assigning a new projection.
        if (prior.w>2.5 && regular<.067 && regular+.044<min(rest,lap) &&
            multiplier>1.65 && max(prior.z,a.z)<.21) return 0;
        if (length(a.xy)<1.28*length(nominal) || distance(a.xy,nominal)<.30) return -1;
        float fast=distance(a.xy,clamp(multiplier,1.,4.5)*nominal);
        float speed=mix(fast,regular,.28);
        float headroom=.30-.045*smoothstep(1.,4.,prior.w-1.);
        float pace=distance(a.xy,prior.xy);
        // The four-tick speed explanation agrees with the independent
        // baseline and both measurements. Avoid projecting an extra lag
        // from a short two-tick estimate with nearly parallel jitter.
        if (prior.w>=2.8 &&
            max(prior.z,a.z)<.21 && pace<.097 && pace+.016<lap && pace<rest+.05)
            return 0;
        if (max(prior.z,a.z)<.25 && multiplier>1.7 &&
            lap<.252 && lap+.080<min(pace,rest) &&
            lap<.09+.83*regular && lap<.052+1.45*fast) return 3;
        float marginSpeed=min(regular,.45*pace);
        float along=mix(fast,marginSpeed,.45);
        // With motion parallel to a phase shift, timing near a
        // whole number of steps is evidence for a genuine loss too.
        if (lap<.17 && lap<.075+.70*regular && lap+.075<min(pace,rest) && multiplier>1.65) return 3;
        if (pair<.13 && pair+.045<min(lap,one) && 1.45*pair+.008<regular) return 2;
        if (one<.13 && one+.045<min(lap,pair) && 1.45*one+.008<regular) return 1;
        // When a very short track sets the pace, uncertainty in
        // one step grows with the distance we extrapolate. Compare
        // the displaced clock with both smooth and stepped acceleration.
        float perTick=.75/(prior.w-1.);
        vec3 score=vec3(one,pair,lap)/(vec3(1.)+vec3(2.,3.,4.)*perTick);
        float cruise=mix(fast,regular,.24);
        float drift=cruise/(1.+clamp(multiplier,1.,4.)*perTick);
        float slip=min(score.x,score.y);
        float bound=.175+.12*perTick;
        if (multiplier>1.45 && max(prior.z,a.z)<.55) {
            if (one<bound && score.x+.025<min(drift,min(score.y,score.z))) return 1;
            if (pair<bound && score.y+.025<min(drift,min(score.x,score.z))) return 2;
            if (drift+.025<min(slip,score.z) && drift<.1 &&
                min(lap,rest)>(prior.w<2.5?.28:.20) && cruise<.12+.26667*perTick) {
                if (prior.w<2.5 && multiplier>3.5 && pace>.155) conditional=3;
                return 0;
            }
        }
        if (length(a.xy)<1.75*length(nominal) || distance(a.xy,nominal)<.54) return -1;
        if (prior.w<2.5 && pair<.45 && lap>.13 && a.z>.14 && pair<lap+.27) return -1;
        if (lap<headroom && lap+.012<min(max(speed,along),rest) && multiplier>1.65) return 3;
        if (prior.w<2.5 && pace<.19 && multiplier>3.6 && min(lap,pair)>.44)
            return 0;
        if (prior.w<2.5 && pace<.175 && multiplier>3.6 && lap>.42 &&
            prior.z<.135 && a.z<.09 && speed<.115)
            return 0;
        // A jump can follow the direction of motion. If the
        // phase evidence and the subpixel fit both contradict a
        // double skip, do not let an almost parallel shift hide it.
        if (pair>.43 && lap<.26 && one>.46 && pace>.41 &&
            multiplier>2.7 && lap+.18<pair && (regular>.18 || pace>.67))
            conditional=1;
        if (multiplier>3.7 && pace<.108 && pair>.155 &&
            lap>.35 && one>.30 && prior.w>2.5) conditional=2;
        if (pace<.39 && min(one,pair)>.25 && lap>.55 && speed<.17 && multiplier>3.5) return 0;
        float margin=.02+.23/(prior.w-1.);
        if (speed<.13 && multiplier>2.4 && speed+max(.11,margin)<min(lap,rest)
            && (pair>.30 || multiplier>3.3) && lap>.20+margin) return 0;
        if (prior.z<.26 && pair<.17 && pair+.051<min(speed,min(lap,one))) return 2;
        return -1;
    }

"""

ONSET = """            if (min(pc.size.x/128.,pc.size.y/80.)<=6.) {
                o=texelFetch(u_now,ivec2(3,9),0);
                return;
            }
            vec4 current=texelFetch(u_now,ivec2(0,9),0);
            vec4 last=texelFetch(u_was,ivec2(11,0),0);
            // If the tile estimate failed for one observation, preserve the
            // independent first step with zero display weight. The same
            // phase is exactly two or three steps behind a moving start.
            vec4 start=texelFetch(u_was,ivec2(12,0),0);
            if (start.x==1. && current.z<.5 && length(start.yz)>.40 && start.w>.15)
                o=vec4(2.,start.yz,0.);
            if (start.x==2. && current.z>2.1 && current.w>.7)
                o=vec4(3.,current.xy,0.);
"""

PATH = """                        vec4 path = vec4(.75);
                        if (pc.cfg.w > .5 && pc.st.y < .5)
                            path = texelFetch(u_was, ivec2(9, 0), 0);
"""

VOTE = """                    // A jump inferred from the tiles alone conflicts
                    // with two consistent observations of ordinary motion.
                    if (prior==0 && !following && (t==1 || t==2) &&
                        min(pc.size.x/128.,pc.size.y/80.)>6.) {
                        vec4 a0=texelFetch(u_now,ivec2(0,9),0);
                        vec4 b0=texelFetch(u_was,ivec2(11,0),0);
                        if (min(a0.w,b0.w)>.8 && b0.z>=2.7 && a0.z>b0.z &&
                            distance(a0.xy*ratio,b0.xy*ratio)<.103 &&
                            distance(a0.xy*ratio,pace)<.23) {
                            t=0; chain=0.; older=false; saved=b0.xy;
                        }
                    }
                    vec2 nominal;
                    int conditional;
                    int sampleChoice=opening(nominal,int(texelFetch(u_ago,ivec2(1,9),0).x)==(FIRM|CLEAR),conditional);
                    if (prior==0 && !following) {
                        int decision=(conditional==4 && t!=0)?-1:(conditional==3 && t==3) ? -1 :
                                     (conditional==1 && t==2) ? 3 :
                                     (conditional==2 && t!=0) ? 0 : sampleChoice;
                        if (min(pc.size.x/128.,pc.size.y/80.)<=6. ||
                            texelFetch(u_was,ivec2(12,0),0).x>=1.) {
                            if (decision==t || (t==3 && decision==2)) decision=-1;
                            if (decision==0 && t==1 && memory.z>3.5 &&
                                distance(nominal,memory.xy)>.087) decision=-1;
                        }
                        // A long camera track also supports single-step motion
                        // when the new estimate continues it without a break.
                        if (decision==1 && t==0 && memory.z>=3.5) {
                            vec4 a0=texelFetch(u_now,ivec2(0,9),0);
                            vec4 b0=texelFetch(u_was,ivec2(11,0),0);
                            if (min(a0.w,b0.w)>.8 && b0.z>=3.5 && a0.z>b0.z &&
                                distance(a0.xy*ratio,b0.xy*ratio)<.055 &&
                                distance(a0.xy*ratio,memory.xy)<.093)
                                decision=-1;
                        }
                        if (decision>=0 && (t!=0 || conditional==4 || distance(actual,nominal)>(decision==1?.18:.30))) {
"""

RECOVERY = """                    // If movement starts at the same time as a skip,
                    // there is no older camera step to extrapolate. The
                    // next displacement can confirm the missed phase.
                    if (prior==0 && !following && !onHold && !repeat &&
                        min(pc.size.x/128.,pc.size.y/80.)<=6. &&
                        texelFetch(u_was,ivec2(12,0),0).w==-1. &&
                        texelFetch(u_now,ivec2(3,9),0).w==-2.) {
                        vec2 event=lastFlow.xy*ratio;
                        vec2 fit=.25*(event-old(3));
                        vec2 advance=actual-(cur(3)-old(3));
                        float miss=distance(advance,fit);
                        float speed=min(distance(actual,.25*event),distance(actual,event));
                        bool wide=lastFlow.z>1.7 && length(advance)>.33 && speed>miss+.48;
                        if (length(event)>1.14 && length(fit)>(wide?.16:.27) && length(fit)<1.21 &&
                            lastFlow.w>.64 && miss<.62 && speed>miss+.20) {
                            t=3; older=true;
                            pace=mix(fit,advance,mix(.26,.91,smoothstep(.35,1.5,lastFlow.z)));
                            saved=pace/ratio;
                            ready=true;chain=-5.;
                        } else if (t!=0 && length(event)>1.12 && speed<.21 && miss>.62 &&
                                   lastFlow.w>.78 && length(actual)<1.3) {
                            t=0; older=false;
                            saved=raw; ready=false; pace=actual; chain=0.;
                        }
                    }
                    // An independent registration of consecutive frames can
                    // corroborate the earlier speed for another observation.
                    // Keep near-cancellation separate from an acceleration.
                    if (prior==0 && t==1 && track.y< -3.5) {
                        vec4 instant=texelFetch(u_now,ivec2(0,9),0);
                        if (instant.z>=1.5 && instant.w>.88 &&
                            distance(instant.xy,track.zw)*max(ratio.x,ratio.y)<.10) {
                            t=prior; older=false; chain=-3.; saved=track.zw;
                        }
                    }
                    // Some labels share one displacement. A tie
                    // cannot establish which of the two was lost.
                    if (track.y< -3.5 && !repeat && !onHold) {
                        float cost0=texelFetch(u_ago,ivec2(3,9),0).x;
                        float cost1=texelFetch(u_ago,ivec2(4,9),0).x;
                        float cost2=texelFetch(u_ago,ivec2(5,9),0).x;
                        float cost3=texelFetch(u_ago,ivec2(6,9),0).x;
                        float a0=min(cost0,cost1);
                        float a1=min(cost2,cost3);
                        float best=min(a0,a1);
                        float nextCost=min(max(a0,a1),min(max(cost0,cost1),max(cost2,cost3)));
                        int candidate=a0<=a1?(cost0<=cost1?0:1):(cost2<=cost3?2:3);
                        if (best<.68*nextCost && best>0. && t!=candidate) {
                            t=candidate; older=false;
                            chain=min(0.,max(track.y,-5.)+1.);
                            saved=track.zw;
                        }
                    }
                    // A new loss can follow before the four old samples
                    // cycle out. Compare just the two latest observations
                    // at the last confirmed pace.
                    if (recent && prior!=0 && !onHold && !repeat) {
                        vec4 check=texelFetch(u_now,ivec2(6,9),0);
                        if (check.w<-.5 && check.z<.52) {
                            vec2 v=track.zw*ratio;
                            int turn=(prior+3)&3;
                            int duo=(prior+2)&3;
                            vec2 four=4.*v+cur(turn)-cur(prior);
                            vec2 three=3.*v+cur(duo)-cur(prior);
                            vec2 two=2.*v+cur((prior+1)&3)-cur(prior);
                            float fast=distance(check.xy,4.*v);
                            float tail=distance(check.xy,four);
                            float pair=distance(check.xy,three);
                            float first=min(distance(check.xy,two),distance(check.xy,v));
                            float shift=distance(check.xy,v);
                            if (tail<.24 && tail+.055<min(fast,min(first,pair)) &&
                                shift>.65) {
                                t=turn; older=false; chain=-5.; saved=track.zw;
                            }
                        }
                    }

                    // If another picture goes missing during recovery,
                    // a constant phase at the same or a higher speed
                    // competes with the new displacement. Require a clear
                    // winner against all three rival phases as well.
                    if (track.y< -2.5 && !repeat && !onHold) {
                        vec2 j0=texelFetch(u_ago,ivec2(3,9),0).yz;
                        vec2 j1=texelFetch(u_ago,ivec2(4,9),0).yz;
                        vec2 j2=texelFetch(u_ago,ivec2(5,9),0).yz;
                        vec2 j3=texelFetch(u_ago,ivec2(6,9),0).yz;
                        vec2 left=min(j0,j1);
                        vec2 right=min(j2,j3);
                        float best=min(left.x,right.x);
                        float nextCost=min(max(left.x,right.x),min(max(j0.x,j1.x),max(j2.x,j3.x)));
                        int answer=left.x<=right.x?(j0.x<=j1.x?0:1):(j2.x<=j3.x?2:3);
                        if (best<0.710*min(nextCost,min(left.y,right.y)) && best>0. &&
                            t!=answer && answer!=prior) {
                            t=answer; older=false; chain=-5.; saved=track.zw;
                        }
                        // A changing pan can surge more than once with
                        // an uninterrupted clock. When one of those
                        // speeds explains the picture best, keep its label.
                        if (prior==0 && t!=0 && best>0.) {
                            float fast=min(texelFetch(u_ago,ivec2(4,9),0).w,
                                      min(texelFetch(u_ago,ivec2(5,9),0).w,
                                          texelFetch(u_ago,ivec2(6,9),0).w));
                            if (fast<0.580*best) {
                                t=prior; older=false; chain=-4.; saved=track.zw;
                            }
                        }
                    }
"""

STATIONARY = """            // Just after the end of a stationary cycle a coherent pan can
            // simulate a skipped projection. Check the earlier projections.
            if (t!=prior && prior==0 && !onHold && !gap && continuous && pc.st.y<.5 &&
                track.y==0. && min(pc.size.x/128.,pc.size.y/80.)<=6.) {
                vec4 frame=texelFetch(u_now,ivec2(3,9),0);
                vec4 oldframes=texelFetch(u_was,ivec2(12,0),0);
                vec4 obs=texelFetch(u_now,ivec2(0,9),0);
                vec3 difference=abs(frame.xxx-oldframes.xyz);
                if (frame.w==-1. && oldframes.w==-1. && oldframes.z<0. &&
                    min(difference.x,min(difference.y,difference.z))>.003 &&
                    ((obs.w>.7 && obs.z>=.99) ||
                     (valid>=8. && length(driftSum/valid*pc.size.xy/pc.size.zw)>1.10))) {
                    t=prior; older=false; chain=0.;
                    saved=obs.xy;
                    forecast=vec4(obs.xy*pc.size.xy/pc.size.zw,1.,0.);
                }
            }
"""


def compose(files):
    from merlin_registration import substitute

    p = files[core.PHASE]
    p = substitute(
        p, "int opening(", "    vec4 test=texelFetch(u_ago,ivec2(2,9),0);", OPENING
    )
    p = substitute(
        p,
        "            vec4 current=texelFetch(u_now,ivec2(0,9),0);",
        "            if (current.z>.5 && current.z<=2.",
        ONSET,
    )
    # Read the phase costs only on the path that actually uses them.
    p = core.once(p, "path = vec4(.75), memory =", "memory =")
    p = core.once(p, "        path = texelFetch(u_was, ivec2(9, 0), 0);\n", "")
    loop = "                        [[dont_unroll]] for (int h = 0; h < 4; h++)"
    p = core.once(p, loop, PATH + loop)
    # An established pan can have zero apparent displacement on small
    # surfaces too. Keep Kestrel's velocity checks for real duplicates.
    for condition, limit in (
        (
            "onHold && prior==0 && track.y<=0. && pc.st.y<.5",
            "min(pc.size.x/128.,pc.size.y/80.)>6.",
        ),
        (
            "onHold && prior != 0 && track.y <= 0. && pc.st.y < .5",
            "min(pc.size.x/128.,pc.size.y/80.) > 6.",
        ),
    ):
        p = core.once(p, condition + " &&\n                " + limit, condition)
    p = substitute(
        p,
        "                    if (prior==0 && !following) {\n                        vec2 nominal;",
        "                            bool rush=length(actual)",
        VOTE,
    )
    marker = "                    // Learn pace on ordinary arrivals."
    p = core.once(p, marker, RECOVERY + marker)
    marker = "            if (t != prior) { sum = vec4(-COOL); doubt = true; }"
    files[core.PHASE] = core.once(p, marker, STATIONARY + marker)
