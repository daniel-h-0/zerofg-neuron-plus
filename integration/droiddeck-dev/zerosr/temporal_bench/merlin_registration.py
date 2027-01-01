"""Register first arrivals and score competing speeds on shared raw exposures."""

import kestrel_core as core
import kestrel_layout as layout

PROFILE = """
// Four texel gathers give the gradients of the inner and outer
// cells at exactly the same pixel centre. Explicit order avoids
// rounding a bilinear displacement to the sampler's step.
vec4 profile(sampler2D src,vec2 base,vec2 inv,out vec2 highDiff) {
    vec4 a=textureGather(src,base,1);
    vec4 b=textureGather(src,base+vec2(2.*inv.x,0.),1);
    vec4 c=textureGather(src,base+vec2(0.,2.*inv.y),1);
    vec4 d=textureGather(src,base+2.*inv,1);
    vec4 q=vec4(a.y,b.x,c.z,d.w);
    vec4 rim=vec4(a.x,b.y,c.w,d.z);
    vec4 top=vec4(a.z,b.w,c.y,d.x);
    vec4 corners=vec4(a.w,b.z,c.x,d.y);
    vec4 g=q*((1.06708026)-(0.13599011)-(0.58502686)-(0.14200974))+rim*((0.58502686)/3.)+top*(0.13599011)+corners*((0.14200974)/3.);
    vec4 h=q*((1.06708026)-(0.13599011)-(0.58502686)-(0.14200974))+top*((0.58502686)/3.)+rim*(0.13599011)+corners*((0.14200974)/3.);

    vec4 dx=rim/3.-q+(-0.41795799)*(top-q);
    vec4 dy=top/3.-q+(-0.41795799)*(rim-q);
    highDiff=vec2(dot(dx,vec4(-.5,.5,-.5,.5)),dot(dy,vec4(-.5,-.5,.5,.5)));
    vec2 f=vec2(dot(g,vec4(-.5,.5,-.5,.5)),dot(h,vec4(-.5,-.5,.5,.5)));
    vec4 center=q*(1.-(0.37545663)-(0.02299699))+(.5*(0.37545663))*(rim+top)+(0.02299699)*corners;
    return vec4(f,dot(center,vec4(.25)),dot(q,vec4(1.,-1.,-1.,1.))*(0.02084100));
}
vec3 measureStep(sampler2D curImage,sampler2D oldImage,vec2 initial,
                  float zoom, float width,float delta,float bias,float eps,int count) {
    vec2 pix=zoom/pc.size.xy;
    vec2 ref=round(initial/zoom);
    vec2 inside=bias<0. ? -bias*(initial/zoom-ref):vec2(0.);
    vec2 step=mix(ref,initial/zoom,max(bias,0.));
    vec3 m=vec3(0.),b=vec3(0.);
    [[dont_unroll]] for(int n=0;n<count;++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));

        if(bias<0.) {
            vec2 pos=floor(site/pix)*pix;
            vec2 hi,oldHi;
            vec4 x=profile(curImage,pos,pix,hi);
            vec4 y=profile(oldImage,pos+step*pix,pix,oldHi);
            vec4 dif=x-y;
            vec2 g=(x.xy+y.xy)*.5-dif.w*inside.yx;
            float e=dif.z+dif.w*inside.x*inside.y-dot(.5*(x.xy+y.xy),inside);
            float power=dot(g,g);
            float cost=(10.*(15.33365726))/65025.+power+(10.*(4.85379934))*e*e+(38.28246307)*dot(dif.xy,dif.xy)+.25*(15.12949085)*dot(hi+oldHi,hi+oldHi);
            float w=16384.*pow(max(.000001,1./(200.*cost)),(1.97303784))*power/(power+10.*(13.79012680)/65025.);
            m+=w*g.xyx*g.xyy;
            b+=w*e*vec3(g,e);
            continue;
        }

        vec2 pos=(floor(site/pix)+.5*(ref-step+1.-width)+delta)*pix;
        vec4 curY=drifts(curImage,pos,zoom*width);
        vec4 wasY=drifts(oldImage,pos+step*pix,zoom*width);
        vec4 total=(.25/width)*(curY+wasY);
        vec2 g=vec2(total.y-total.x,total.z-total.x)+vec2(total.w-total.z,total.w-total.y);
        float e=dot(curY-wasY,vec4(.25));
        float w=1./(eps/65025.+dot(g,g)+e*e);
        m+=w*g.xyx*g.xyy;
        b+=w*e*vec3(g,e);
    }
    float d=m.x*m.y-m.z*m.z;
    vec2 v=(m.yx*b.xy-m.z*b.yx)/max(d,.0001);
    float trace=m.x+m.y;
    float error=2.*zoom*zoom*max(0.,b.z-dot(v,b.xy))/max(.01,trace);
    vec2 shift=inside+v;

    if (bias<0.) {
        shift=inside+(1.01428747)*v;
        shift*=1.+(0.07846488)+(-0.00063793)*abs(shift)+(-0.01445314)*abs(shift.yx);
        error*=7.0000000;
    }
    return vec3(zoom*(step+shift),d>.025*trace*trace && trace>2. ? error : 100.);
}


"""

MEASURE = """float alignment(vec2 shift) {
    vec2 foot=.5-.5*(shift-round(shift));
    vec2 step=shift/pc.size.xy;
    float total=0.;
    [[dont_unroll]] for(int n=0;n<64;++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));
        vec2 p=(floor(site*pc.size.xy)+foot+.5*float(n&1))/pc.size.xy;
        total+=min(18./255.,abs(readY(u_camera,p)-readY(u_before,p+step)));
    }
    return .001+total;
}

// A single fresh projection either follows the last accepted phase,
// lags it by another one to three ticks, or only accelerates. Compare
// those explanations on the same raw samples and with the same blur.
vec4 hypotheses(int label) {
    if (pc.cfg.w<.5 || pc.st.x<.5 || pc.st.y>.5 || pc.st.z<.5) return vec4(0.);
    vec2 ratio=pc.size.xy/pc.size.zw;
    float area=ratio.x*ratio.y;
    vec4 track=texelFetch(u_was,ivec2(8,0),0);
    vec2 velocity=track.zw*ratio;
    if (area<=.40 || area>=.50 || track.y> -2.5 || length(velocity)<.20 ||
        min(pc.size.x/128.,pc.size.y/80.)>6.) return vec4(0.);
    int prior=int(texelFetch(u_was,ivec2(0),0).z+.5)&3;
    float factor=float(1+((label-prior)&3));
    vec2 origin=pc.jit.zw-pc.jit.xy;
    vec2 base=velocity*factor+origin-old(prior);
    float ordinary=alignment(velocity+origin+cur(label)-old(label));
    float skipped=factor==1.?ordinary:alignment(base+cur(label));
    float quick=factor==1.?ordinary:alignment(base+cur(prior));
    return vec4(track.y< -3.5 ? ordinary:0.,skipped,min(ordinary,quick),quick);
}
vec4 earlyFit(int id) {
    vec2 ratio = pc.size.xy/pc.size.zw;
    float area=ratio.x*ratio.y;
    if (pc.cfg.w<.5 || pc.st.x<.5 || pc.st.y>.5 || pc.st.z<.5 || area<=.40 || area>=.50) return vec4(0.);

    vec4 priorFrame=texelFetch(u_was,ivec2(0,0),0);
    vec4 chain=texelFetch(u_was,ivec2(8,0),0);
    int activeLabel=int(priorFrame.z+.5)&3;
    bool after=activeLabel!=0 && chain.y<-.5 && chain.y>-6.5;
    if (after && id!=4) return vec4(0.);
    bool sparse=min(pc.size.x/128.,pc.size.y/80.)<=6.;
    float span=4.;
    vec4 shortTrack=texelFetch(u_was,ivec2(12,0),0);
    if (after) {
        sparse=true;
    } else if (!sparse && shortTrack.x>=1. && shortTrack.x<=3.) {
        // The stationary period establishes position before motion.
        // Only the one or two steps after this point contribute.
        if (id==2) return vec4(0.);
        sparse=true;
        span=shortTrack.x;
    } else if (sparse) {
        float age=-texelFetch(u_was,ivec2(12,0),0).w;
        if (age<.5) return vec4(0.);
        span=min(age,4.);
    }

    vec4 track=texelFetch(u_was,ivec2(11,0),0);
    float age=texelFetch(u_was,ivec2(10,0),0).z;
    // Cover every observable step of the baseline. The very first
    // projection has no flow. Until lock, the raw ring can be older
    // than the first available camera measurement.
    if (!sparse && track.z>5.1 && track.w>.80 && age>3.5) {
        vec2 priorPace=texelFetch(u_was,ivec2(10,0),0).xy;
        if (distance(priorPace,track.xy*ratio)<.16) {
            if (id==2) return vec4(0.);
            sparse=true;
        }
    }
    if (!sparse && track.z+.45<pc.st.z-1.) {
        if (age<3.5 || track.w<.70 || track.z<.9 ||
            distance(track.xy,texelFetch(u_was,ivec2(7,0),0).xy)>.35) return vec4(0.);
        if (id==2) return vec4(0.);
        sparse=true;
    }
    vec2 v=track.xy*ratio;
    if (shortTrack.x==1. && shortTrack.w<.33 &&
        distance(shortTrack.yz*ratio,v)<.41) v=mix(v,shortTrack.yz*ratio,.55);
    if (sparse && span<1.5 && track.z>=.9) {
        vec4 last=texelFetch(u_was,ivec2(7,0),0);
        if (last.w>.72 && distance(last.xy*ratio,v)<.33) v=mix(v,last.xy*ratio,.52);
    }
    if (sparse && shortTrack.x==2. && track.z<.9) {
        v=shortTrack.yz*ratio;
    } else if (sparse && (track.z<.9 || length(v)<.31 || length(v)>1.48)) {
        vec4 last=texelFetch(u_was,ivec2(7,0),0);
        if (last.w<.67) return vec4(0.);
        v=last.xy*ratio;
    }

    if (after) v=chain.zw*ratio;
    if ((!after && (activeLabel!=0 || abs(chain.y)>.5))
        || (!sparse && ((age>4.5 && track.z>5.1) || track.z<1.55 || track.w<.5 || length(v)<.5)) || length(v)>1.65 || length(v)<.31) return vec4(0.);
    vec2 origin=pc.jit.zw-pc.jit.xy;
    if (after) origin+=cur(activeLabel)-old(activeLabel);
    vec4 summary=vec4(0.);
    [[dont_unroll]] for(int i=0;i<24;i++){
        vec2 site=(vec2((5*i)%8,(i/8)*2+(i%2))+.5)/vec2(8,6);
        vec4 f=texelFetch(u_fine,ivec2(site*vec2(textureSize(u_fine,0))),0);
        vec2 flow=clamp(f.xy,vec2(-4.),vec2(4.))*ratio;
        if (f.w>.004)
            summary+=vec4(flow,1.,float(dot(flow,v)>1.55*dot(v,v)));
    }
    if (summary.z<5. && sparse && !after) {
        [[dont_unroll]] for(int i=0;i<32;i++) {
            vec2 site=.06+.88*fract((float(i)+.25)*vec2(.754877666,.56984029));
            vec4 f=texelFetch(u_fine,ivec2(site*vec2(textureSize(u_fine,0))),0);
            vec2 flow=clamp(f.xy,vec2(-4.),vec2(4.))*ratio;
            if (f.w>.004)
                summary+=vec4(flow,1.,float(dot(flow,v)>1.55*dot(v,v)));
        }
    }
    vec2 mean=summary.xy/max(1.,summary.z);
    // Compare the current exposure only after a coherent step.
    float ahead=dot(mean,v)/dot(v,v);
    bool closeStep=length(v+cur(1))<.33;
    // The camera may lose a single sample with very little net
    // motion. Reuse the two-step packet when no fast motion is visible.
    bool gentle=sparse && (ahead<1.36 || length(mean)<.74 || summary.w<2.);
    if (gentle) {
        if (id>2 || after || min(pc.size.x/128.,pc.size.y/80.)>6. ||
            length(v+cur(1))>1.48 || length(v)<.31 ||
            summary.z<5. || distance(mean,v)<.04) return vec4(0.);
    } else if (sparse && id==2) return vec4(0.);

    if (!gentle && (summary.z<5. || (summary.w<2. && distance(mean,v)<(closeStep?.13:.23)) || ahead<.55))
        return vec4(0.);
    bool longStep = ahead>2.1;
    if (!sparse && !longStep && id>2) return vec4(0.);
    if (id==2 && ahead>2.9) return vec4(0.);
    // Four ticks between observations at the same phase before this arrival.
    if (id==0) {
        vec3 coarse=gentle?vec3(span*v,0.):measureStep(u_before,u_repeat,span*v,1.5,.875,0.,.5,9.,56);
        vec3 fine=measureStep(u_before,u_repeat,coarse.xy,1.,1.,0.,-1.,9.,gentle?96:224);
        if (sparse) {
            if (distance(fine.xy/span,v)>(span<1.5?.31:.21) || fine.z>1.05) return vec4(0.);
            all.xy=mean;
            vec2 measured=fine.xy/span;
            if (track.z>=.85 && track.w>.70) {
                vec4 obs=texelFetch(u_was,ivec2(7,0),0);
                vec2 fused=track.xy*ratio;
                if (shortTrack.x==1. && shortTrack.w<.37 &&
                    distance(fused,shortTrack.yz*ratio)<.39) fused=mix(fused,shortTrack.yz*ratio,.75);
                if (obs.w>.85 && distance(obs.xy*ratio,fused)<.23) fused=mix(fused,obs.xy*ratio,span<1.5?.06:.20);
                // A short pan gives the raw four-phase comparison little baseline.
                // Use both velocity observers only while the estimates agree.
                float weight=(span<1.5?.065:.02)*(1.-smoothstep(.155,.26,distance(measured,fused)));
                measured=mix(measured,fused,weight);
                if (shortTrack.x==1. && shortTrack.w>0. &&
                    distance(measured,shortTrack.yz*ratio)<.19)
                    measured=mix(measured,shortTrack.yz*ratio,.34);
            }
            return vec4(4.*measured,fine.z,1.+span);
        }
        if (distance(.25*fine.xy,v)>.255 || fine.z>1.15) return vec4(0.);
        ago.xyz=longStep || closeStep?centered(fine.xy,longStep):vec3(0.,0.,100.);
        ago.w=float(!longStep && closeStep);
        all.xy=mean;
        return vec4(fine,1.);
    }
    float factor=float(id);
    // Each hypothesis starts between a slip and a change of speed.
    vec2 seed=factor*v+.5*(origin+origin+cur(id-1));
    if (after) seed=mix(4.*v+origin+cur((activeLabel+3)&3)-cur(activeLabel),mean+origin,.28);
    else if (sparse) seed=mix(seed,mean+origin,.24);
    vec3 coarse=gentle?vec3(2.*v+cur(1)+origin,0.):measureStep(u_camera,u_before,seed,1.5,.875,0.,.5,9.,56);
    vec3 fine=measureStep(u_camera,u_before,coarse.xy,1.,1.,0.,-1.,9.,gentle?96:224);
    return vec4(fine.xy-origin,fine.z,gentle?-2.:(after?-1.:1.));
}
"""

PACKET = """        if (at.x==3 && pc.cfg.w>.5 && pc.st.x>.5 && pc.st.y<.5 && pc.st.z>.5 &&
            min(pc.size.x/128.,pc.size.y/80.)<=6.) {
            vec2 summary=vec2(0.);
            [[dont_unroll]] for(int i=0;i<16;i++) {
                vec2 uv=.07+.86*fract(vec2(.754877666,.56984029)*(float(i)+.5));
                vec3 rgb=texelFetch(u_camera,ivec2(uv*pc.size.xy),0).rgb;
                float y=dot(rgb,vec3(.25,.5,.25));
                summary+=vec2(1.,i%2==0?1.:-1.)*y;
            }
            // Carry three sparse appearances during the stationary cycle.
            // A possible repeat or drop must still have that appearance.
            now.xyz=vec3(-1.-abs(summary.x+2.*summary.y),texelFetch(u_was,ivec2(12,0),0).xy);
            int diffs=0;
            [[dont_unroll]] for (int i=0;i<16 && diffs<3;i++) {
                vec2 uv=.07+.86*fract(vec2(.754877666,.56984029)*(float(i)+.5));
                ivec2 address=ivec2(uv*pc.size.xy);
                vec3 a=texelFetch(u_before,address,0).rgb;
                vec3 b=texelFetch(u_repeat,address,0).rgb;
                diffs+=int(any(notEqual(a,b)));
            }
            float age=texelFetch(u_was,ivec2(12,0),0).w;
            now.w=diffs==0 ? -1. : (diffs==3 && age<0. ? max(-5.,age-1.) : 0.);
        }
        if (at.x==2 || (at.x>=4 && at.x<=6)) now=earlyFit(at.x-2);
        if (at.x>=3 && at.x<=6) ago=hypotheses(at.x-3);
"""


def substitute(src, first, last, change):
    """Replace only complete, uniquely delimited regions of the pinned Kestrel source."""
    if (
        src.count(first) != 1
        or src.count(last) != 1
        or src.index(first) >= src.index(last)
    ):
        raise ValueError("changed shader anchors")
    return src[: src.index(first)] + change + src[src.index(last) :]


def compose(files):
    name = layout.TALLY
    t = files[name]
    t = substitute(t, "vec3 measureStep(", "// When the phase wraps", PROFILE)
    t = substitute(t, "vec4 earlyFit(", "void main()", MEASURE)
    t = substitute(
        t,
        "        if (at.x==2 || (at.x>=4 && at.x<=6))",
        "        if (at.x < 2) {",
        PACKET,
    )
    files[name] = core.once(
        t,
        "measureStep(u_camera,u_before,first,1.5,.875,0.,.5,9.,56)",
        "measureStep(u_camera,u_before,first,1.,1.,0.,-1.,9.,128)",
    )
