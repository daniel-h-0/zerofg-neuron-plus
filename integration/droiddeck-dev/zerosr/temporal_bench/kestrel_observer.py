"""One shared camera solve and an optional long-step solve in the tally pass.

The two invocations consume only the previous phase strip and current
pyramid, before the new clock is known. The motion observation lives in
the next phase strip. The second invocation supplies evidence to that
frame alone. No timestamps, reported gap count or content IDs enter it.
"""

FLAGS = """
// Flags travel as one exact half float. Negative values mean
// abstain (-1) or support ordinary motion (-2). LAP distinguishes
// a four-tick wrap from a faster pan at the submitted phase.
const int LAP=1, LEAD=2, LIKELY=4, CLEAR=8, SUPPORT=16, CLOSE=32, WIDE=64;
const int FIRM=128, SHORT=256, PATCH=512, MATURE=1024;
// SHORT and PATCH are mutually exclusive packet types.
const int ONE=MATURE, DISPUTED=LIKELY;
"""

OBSERVER = (
    FLAGS
    + """
// Align the previous and current levels symmetrically. Each of the four
// bilinear corners covers two by two texels. The residual uses the same
// tent as the spatial gradient. Fit in level texels then return source pixels.
vec3 registration(vec2 prediction,int taps) {
    vec2 unit = 1./vec2(textureSize(u_present,0));
    vec2 coarse = round(.5*prediction);
    vec2 bias = .5*(coarse+.5*prediction);
    const float width = .75;
    vec3 matrix=vec3(0.);
    vec3 rhs=vec3(0.);
    [[dont_unroll]] for (int n=0; n<taps; ++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));
        vec2 a=(floor(site/unit)+.5*(coarse-bias+1.-width))*unit;
        vec2 b=a+bias*unit;
        vec2 du=vec2(width*unit.x,0.),dv=vec2(0.,width*unit.y);
        vec4 x=vec4(textureLod(u_present,a,0.).r, textureLod(u_present,a+du,0.).r,
                    textureLod(u_present,a+dv,0.).r, textureLod(u_present,a+width*unit,0.).r);
        vec4 y=vec4(textureLod(u_past,b,0.).r, textureLod(u_past,b+du,0.).r,
                    textureLod(u_past,b+dv,0.).r, textureLod(u_past,b+width*unit,0.).r);
        vec4 m=(.25/width)*(x+y);
        vec2 g=vec2(m.y-m.x,m.z-m.x)+vec2(m.w-m.z,m.w-m.y);
        float e=dot(x-y,vec4(.25));
        float w=1./(1./65025.+dot(g,g)+e*e);
        matrix+=w*g.xyx*g.xyy;
        rhs+=w*e*vec3(g,e);
    }
    float d=matrix.x*matrix.y-matrix.z*matrix.z;
    vec2 v=(matrix.yx*rhs.xy-matrix.z*rhs.yx)/max(d,.0001);
    float loss=max(0.,rhs.z-dot(v,rhs.xy));
    float trace=matrix.x+matrix.y;
    float err=8.*loss/max(.01,trace);
    return vec3(2.*(bias+v),d>.025*trace*trace && trace>2. ? err : 100.);
}


int observe(bool observer) {
    observation=vec4(0.);
    vec2 scale=pc.size.xy/pc.size.zw;
    float area=scale.x*scale.y;
    if (pc.cfg.w<=.5 || pc.st.x<.5 || pc.st.y>=.5 || area<=.40 || area>=.50) return -1;
    bool broad=min(pc.size.x/128.,pc.size.y/80.)>6.;
    vec2 origin=pc.jit.zw-pc.jit.xy;
    vec4 last=texelFetch(u_was,ivec2(11,0),0);
    vec2 pace=vec2(0.);
    float count=0.,variance=0.;
    bool early=false;
    bool alternate=false;
    bool locked=false;
    // The first invocation needs no old velocity. Accumulate reliable
    // tile flow, rejecting a stationary frame before the long solve.
    if (observer) {
        vec4 sum=vec4(0.);
        [[dont_unroll]] for (int i=0; i<(broad?128:40); ++i) {
            vec2 uv=.07+.86*fract(vec2(.754877666,.56984029)*(float(i)+.5));
            if (!broad) uv=(vec2(i%8,i/8)+.5)/vec2(8,5);
            vec4 f=texelFetch(u_fine,ivec2(uv*vec2(textureSize(u_fine,0))),0);
            vec2 v=clamp(f.xy,vec2(-4.),vec2(4.));
            float w=f.w>.004?(broad ? min(1.,12.5*f.w):1.):0.;
            sum+=w*vec4(v,1.,dot(v,v));
            if (broad && i==15 && sum.w<.04*max(1.,sum.z)) return -1;
        }
        count=max(1.,sum.z);
        pace=sum.xy/count;
        variance=max(0.,sum.w/count-dot(pace,pace));
        if (broad ? (length(pace)<.45 || length(pace)>2.3 || count<=10. || variance>=1.6) : (count<8. || length(pace)<.25 || length(pace)>2.6)) return -1;
    } else {
        bool leap=false;
        // The second invocation tests a jump only on a plausible track.
        // Use the independent estimate on a sparse patch when recent
        // phase or flow makes the longer prediction unreliable.
        vec4 was=texelFetch(u_was,ivec2(0,0),0);
        vec4 memory=texelFetch(u_was,ivec2(10,0),0);
        float chain=texelFetch(u_was,ivec2(8,0),0).y;
        vec2 prev=texelFetch(u_was,ivec2(7,0),0).xy*scale;
        if (was.z>.5 || chain>.5 || (!broad && chain<-.5)) return -1;
        bool fresh=memory.z<2. || last.z<1.5;
        bool possible=last.z>=.99 && last.w>=.5 && memory.z>=.99 && length(memory.xy)>0.54 &&
              distance(prev,memory.xy)<(fresh?.10:.14) &&
              distance(last.xy*scale,memory.xy)<=(fresh?.12:.17);
        locked=last.z>2.5;
        bool fallback=!broad && last.z>=.99 && last.w>=.5 && length(last.xy*scale)>.54 &&
                      length(last.xy*scale)<1.65 && (locked || (memory.z>=.99 && distance(memory.xy,last.xy*scale)<.19));
        alternate=!possible;
        if (possible || fallback) {
            pace=mix(last.xy*scale,memory.xy,broad?0.12:0.15);
            if (alternate) pace=last.xy*scale;
            vec2 apart=vec2(textureSize(u_fine,0))/vec2(8,5);
            float support=0.;
            [[dont_unroll]] for(int i=0;i<40;i+=5) {
                vec4 f=texelFetch(u_fine,ivec2((vec2(i%8,i/8)+.5)*apart),0);
                support+=float(f.w>.004 && dot(f.xy*scale,pace)>1.65*dot(pace,pace));
            }
            if (support<2.) alternate=true;
            leap=support>=2. || (fallback && support>=1.);
            early=fresh || (broad && memory.z<3.);
        }
        if (!leap) return broad && last.z>=4. && last.w>=.78 ? -2 : -1;
    }
    // Work in source pixels. The two large-jump hypotheses differ
    // by origin. Put the registration seed halfway between them.
    vec2 seed=observer ? (pace*scale+origin)
                          : 4.*pace+.5*origin;
    int taps=observer && broad ? 64 : 128;
    vec3 camera=registration(seed,taps);
    vec2 seen=camera.xy-origin;
    if (observer) {
        if (!broad) {
            if (camera.z<=1.95 && length(seen)>=.21 && length(seen)<=1.5) {
                float age=min(6.,last.z)*(1.-smoothstep(.31,.55,distance(seen,scale*last.xy)));
                observation=vec4((seen/scale+age*last.xy)/(1.+age),1.+age,1.);
            }
            return -1;
        }
        float trust=smoothstep(10.,34.,count)*(1.-smoothstep(.64,1.6,variance));
        if (trust<.1) return -1;
        vec2 pan=seen/scale;
        float agree=1.-smoothstep(.42,.95,distance(pace,pan));
        float useMotion=agree*(1.-smoothstep(.65,1.85,camera.z));
        pace=mix(pace,pan,mix(.35,.52,smoothstep(0.,3.,last.z))*useMotion);
        float history=min(7.,last.z)*smoothstep(.2,.7,dot(last.xy,pace))*(1.-smoothstep(.68,1.12,distance(last.xy,pace)));
        vec2 estimate=(pace+history*last.xy)/(1.+history);
        float firm=smoothstep(7.,16.,count)*(1.-smoothstep(.46,1.0,variance));
        trust=mix(trust,max(trust,firm),smoothstep(.1,2.,history));
        observation=vec4(estimate,1.+history,trust);
        vec2 run=last.xy*scale;
        float steady=distance(seen,run);
        float slip=distance(seen,2.*run+cur(1));
        return camera.z<1.25 && steady<.40 && steady+.16<slip ? -2 : -1;
    }
    if (camera.z>=1.6) return -1;
    // A triple loss returns to the previous phase. Acceleration keeps
    // the current projection and may take a fractional step. Test both
    // against genuine one- and two-loss alternatives before voting.
    float lap=distance(camera.xy,4.*pace);
    float fast=distance(seen,4.*pace);
    float win=min(lap,fast);
    float single=distance(seen,2.*pace+cur(1));
    float pair=distance(seen,3.*pace+cur(2));
    float other=min(min(distance(seen,3.*pace),distance(seen,2.*pace)),min(single,pair));
    float line=distance(seen,pace*clamp(dot(seen,pace)/dot(pace,pace),3.,4.));
    // Keep a near-exact short match. Otherwise it also has to explain
    // the jump about as well as continuous acceleration along the pan.
    if (broad && !early && camera.z<1.45) {
        float slow=min(distance(seen,3.*pace),distance(seen,2.*pace));
        if (pair<.3 && (pair<.12 || pair<line+.025) &&
                pair+.21<min(min(lap,fast),single) && pair+.06<slow) return FIRM | SHORT;
        if (single<.21 && single+.21<min(min(lap,fast),pair) && single+.115<slow) return FIRM | SHORT | ONE;
    }
    if (broad && camera.z<1.20) {
        if (early && line<.32 && abs(length(seen)-3.5*length(pace))<.37 &&
            (pair>.18 || camera.z>.96) && lap>.58 && single>.8) return FIRM | CLEAR;
        float next=min(single,pair);
        if ((line<.185 && line+.095<min(lap,next)) || (line<.10 && lap<.16 && line<=lap+.06)) return FIRM | CLEAR;
        if (fast<.49 && fast+.115<min(lap,next)) return FIRM | CLEAR;
        if (lap<(early?.60:.38) && lap+(early?.27:.17)<min(fast,next) && lap+.065<line) return FIRM | CLEAR | LAP;
    }
    if (lap<fast) other=min(other,line+(broad?.18:2.));
    float gap=min(other,max(lap,fast))-win;
    // Sparse observations must pass a second test in the phase shader.
    if (!broad && locked && length(pace)>.55 && camera.z<.56 &&
            line>lap+.075 && lap<.17 && gap>-.018 && pair<.255 && lap<fast) return PATCH | DISPUTED | LAP;
    if (!broad && locked && length(pace)>.54 && camera.z<1.17 &&
            win<.22 && gap>(lap<fast?.052:.11) &&
            (fast<lap || (line>lap && (pair>.215 || gap>.18))))
        return PATCH | MATURE | int(lap<fast);
    if (!broad && length(pace)>.54 && camera.z<1.10 && win<.215 &&
          gap>(locked?.09:.19) && (fast<lap || line>lap+.02))
        if (alternate || gap<.245 || early) return PATCH | int(lap<fast);
    // A low residual at the same phase can also describe a change
    // of speed. Test the entire segment of continuous accelerations.
    // For early estimates require evidence far from the shorter jump.
    int rescue = -1;
    if (!broad && lap<fast && length(pace)>.59 && camera.z<1.05 &&
        line>lap+.03 && gap>.02 && lap<(locked?.315:.29) &&
        (locked || pair>.395))
        rescue = PATCH | SUPPORT | LAP;
    if (alternate || win>=.31) return rescue;
    bool loop=lap<fast;
    bool clear=gap>.33 && win<.21 && camera.z<1.25;
    if (broad) {
        if (gap>.27 && win<.235 && camera.z<1.10) return FIRM | CLEAR | int(loop);
        if (early || (loop && (win>.20 || gap<=.18))) return -1;
    } else if (early && !clear) return rescue;
    int flags=int(loop);
    if (gap>.23) flags|=LEAD;
    if ((gap>.245 && win<.265) || (gap>0.118 && win<0.25 && camera.z<1.3)) flags|=LIKELY;
    if (clear) flags|=CLEAR;
    if (camera.z<1.3 && gap>0.215 && win<0.25) flags|=SUPPORT;
    if (win<.18 && gap>(loop?.16:.15) && (!loop || camera.z<1.)) flags|=CLOSE;
    if (gap>.30 && pair>.38) flags|=WIDE;
    if (clear && gap>.43) flags|=FIRM;
    return flags>1 ? flags : rescue;
}
"""
)
