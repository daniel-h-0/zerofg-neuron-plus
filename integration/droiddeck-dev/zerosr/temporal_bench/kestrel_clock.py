"""Distinguish missing exposures and acceleration in the continuous path.

Keep the ordinary Lark solve, including the hold and release decisions.
Only an additional continuous-velocity check can override a disputed
vote. Final selection still happens before storing history for this draw.
"""

import kestrel_core as core
import kestrel_layout as layout
from kestrel_observer import FLAGS, OBSERVER

once = core.once

SAVE = """
    if (at.x == 11) {
        o = pc.st.x < .5 ? vec4(0.) : texelFetch(u_now,ivec2(0,9),0);
        return;
    }"""

# A near cancellation of camera travel and phase displacement can
# produce an identical picture even when the clock has advanced.
HOLD = """            if (onHold && prior != 0 && track.y <= 0. && pc.st.y < .5 &&
                min(pc.size.x/128.,pc.size.y/80.) > 6.) {
                vec2 ratio = pc.size.xy/pc.size.zw;
                vec2 motion = mix(track.zw*ratio,memory.xy,float(memory.z>1.5));
                float area = ratio.x*ratio.y;
                if (area>.40 && area<.50 && length(motion+seen-pc.jit.xy+cur(prior))<.15) {
                    onHold = false;
                    t = prior;
                    older = false;
                }
            }
"""

DECISION = """                    // Read the tally after the long searches so their temporaries
                    // can share registers. This branch already requires valid history.
                    int pulse = int(texelFetch(u_ago,ivec2(1,9),0).x);
                    bool steadyPan = pulse==-2 && texelFetch(u_ago,ivec2(0,9),0).x==-2.;
                    if (pulse>=0 && prior==0) {
                        if ((pulse&PATCH)!=0 && !following) {
                            // On a sparse patch use measured motion, but keep the
                            // two-loss fit if the cheaper explanation holds up.
                            vec2 steady = texelFetch(u_was,ivec2(11,0),0).xy*ratio;
                            float doubleError = distance(actual,3.*steady+cur(2));
                            bool strong = length(actual)>2.12*length(steady)
                                       && distance(actual,steady)>.85
                                       && distance(actual,4.*steady)<1.78;
                            int option = (pulse&LAP)!=0 ? 3 : 0;
                            bool allow = t!=2 || doubleError>.21
                                      || ((pulse&MATURE)!=0 && (option==3 || doubleError>.115));
                            if ((pulse&SUPPORT)!=0)
                                allow = t==0 || (t==2 && doubleError>.32 && costs[3]<costs[2]+.095);
                            if ((pulse&DISPUTED)!=0)
                                allow = t==2 && costs[3]+.035<costs[2] && doubleError>.195;
                            if (strong && t!=option && allow) {
                                t = option; older = false;
                                // Mark the first draw after a sparse wrap separately.
                                chain = t==0 ? -4. : -6.;
                                saved = steady/ratio;
                                if (memory.z<3.) {
                                    pace = steady;
                                    ready = true;
                                    memory.z = max(memory.z,2.);
                                }
                            }
                        } else if ((pulse&SHORT)!=0 && !releasing && memory.z>=2. &&
                                   length(actual)>1.67*length(pace) && distance(actual,pace)>.82) {
                            int option = (pulse&ONE)!=0 ? 1 : 2;
                            if (t!=option) {
                                t = option; older = false;
                                chain = -5.; saved = pace/ratio;
                            }
                        } else if ((!following || (pulse&FIRM)!=0) && memory.z>=.99 &&
                                   length(pace)>.54 && distance(lastFlow.xy*ratio,pace)<.14 &&
                                   length(actual)>2.25*length(pace) && distance(actual,pace)>.90 &&
                                   distance(actual,4.*pace)<1.67) {
                            float pair = distance(actual,3.*pace+cur(2));
                            int choice = (pulse&SHORT)!=0 ? ((pulse&ONE)!=0 ? 1 : 2)
                                       : (pulse&LAP)!=0 ? 3 : 0;
                            bool normal = (pulse&LEAD)!=0 && (t!=0 || distance(actual,4.*pace)>.13) && t!=1;
                            bool allow = normal || (pulse&(LIKELY|CLEAR))!=0;
                            if (t==2) {
                                allow = (normal && spread<=1.60 && pair>=.22)
                                     || ((pulse&SUPPORT)!=0 && (pair>.145 || (pulse&WIDE)!=0))
                                     || ((pulse&CLOSE)!=0 && spread<1.35 && pair>(choice==3?.275:.25))
                                     || ((pulse&CLEAR)!=0 && pair>.145);
                                if (spread<.12 && costs[2]<.09 && (pulse&CLEAR)==0) allow = false;
                            }
                            if (choice!=t && (allow || (pulse&FIRM)!=0)) {
                                t = choice; older = false;
                                if (t==3 && (pulse&CLEAR)!=0 && memory.z<3.) {
                                    pace = texelFetch(u_was,ivec2(11,0),0).xy*ratio;
                                    ready = true;
                                }
                                chain = t==0 ? -4. : -5.;
                                saved = pace/ratio;
                            }
                        }
                    }
                    // Require independent agreement before vetoing a short skip.
                    if (steadyPan && prior==0 && t==1 && !releasing && distance(actual,pace)<.65) {
                        t = 0; older = false; chain = 0.; saved = pace/ratio;
                    }
                    // When the displacement at arrival was also consistent with
                    // acceleration, take the next observation as a tie breaker.
                    if (prior==0 && min(pc.size.x/128.,pc.size.y/80.)>6. && memory.z>1.5 && lastFlow.w>.8) {
                        vec2 expected = cur(3)-cur(2);
                        vec2 next = pace+expected+cur(3);
                        if (distance(pace,expected)<.19 && distance(lastFlow.xy*ratio,3.*expected)<.39 &&
                            distance(actual,next)<.33 && distance(actual,pace)>.72) {
                            t = 3; older = false; chain = -5.; saved = pace/ratio;
                        }
                    }
                    if ((track.y< -5.5 || (track.y< -.5 && memory.z<1.5)) && prior==3 && t==0 &&
                            (costs[prior]<.20 || (memory.z<1.5 && distance(actual,pace)<.33)) &&
                            spread<1.6 && distance(actual,pace)<.39) {
                        t = prior; older = false; chain = min(0.,max(-5.,track.y)+1.);
                        saved = pace/ratio;
                    }
"""


def phase(source):
    s = layout.phase_coordinates(source)
    s = once(s, "void main() {", FLAGS + "void main() {")
    where = "    ivec2 at = ivec2(gl_FragCoord.xy);"
    s = once(s, where, where + SAVE)
    s = once(s, "min(0.,track.y+1.)", "min(0.,max(-5.,track.y)+1.)")
    where = "            if (continuous && !gap && !onHold && (heldBack"
    s = once(s, where, HOLD + where)
    where = "                    // Learn pace on ordinary arrivals."
    s = once(s, where, DECISION + where)
    # Keep the order of the sums. Stop at the same threshold in smaller
    # groups. Only these loops require a hint for the target compiler.
    s = once(
        s,
        "for (int base = 0; base < 40; base+=4) [[unroll]] for (int j=0; j<4; j++) { int i=base+j;",
        "for (int i = 0; i < 40; ++i) {",
    )
    s = once(
        s,
        "changed<20.; base+=4)\n            [[unroll]] for (int j=0; j<4;",
        "changed<20.; base+=2)\n            [[unroll]] for (int j=0; j<2;",
    )
    for prefix in ("int h = 0", "int j = 0", "int q = 0", "int s=1"):
        term = "for (" + prefix
        s = once(s, term, "[[dont_unroll]] " + term)
    return s


def compose(files):
    files[core.v.PASS] = layout.layout(files[core.v.PASS])
    files[layout.TALLY] = layout.compose(OBSERVER)
    files[core.PHASE] = phase(files[core.PHASE])
