// Blend motion predictions near a tile boundary. All neighbors read only
// the two captured reals. No thread reads another thread's output.
#pragma once
#include "warp.h"
#include "midpoint.h"

namespace zr::adaptive {
struct Plans {
    Plan p[ny][nx];
    Midpoints middle;
    void collect(const Field& field,int row,int mode=0) {
        choose_row<2>(field,row,p[row]);
        if(vote_radius(mode)==4)choose_row<4>(field,row,p[row]);
        else if(vote_radius(mode)==3)choose_row<3>(field,row,p[row]);
    }
    // The two votes can run at different barriers. The first writes
    // p with raw motion and this one merges the adjusted consensus.
    void finalize(const Job& job,int row,const View& camera) {
        // On repeated textures, shifts one period apart may both be
        // exact. Prefer the verified translation only when it also won
        // this neighborhood. Any strictly better exact match still wins.
        const bool translated=job.mode>=55 && camera.translation && camera.guide;
        const Move hint=translated?camera.motion(0,0):Move{};
        Plan adjusted[nx];
        choose_row<2>(middle.adjusted,row,adjusted);
        choose_row<3>(middle.adjusted,row,adjusted);
        for(int x=0;x<nx;x++){
            // Prefer the background vote where the original candidates
            // were matching the overlay. Stationary foreground can still
            // block either trajectory during synthesis.
            bool screen=job.mode>=40 && middle.screened[row][x];
            Plan v=screen?adjusted[x]:retain_layer(adjusted[x],p[row][x]);
            if(job.mode>=38)v=close_motion(job.s->fine,x,row,v,middle.adjusted[row][x]);
            if(screen){
                if(v.layers && !v.main.x && !v.main.y){
                    auto original=v.main;
                    v.main=v.second;
                    v.second=original;
                }
                v.layers=false;
                if(!v.second.x && !v.second.y)v.dual=false;
            }
            v.prefer_main=(hint.x||hint.y) && v.layers && v.dual && !distance(v.main,hint);
            p[row][x]=v;
        }
    }
    // Sides are left, right, above, below. Never borrow from a confirmed
    // two-layer tile. Its main vector can belong to the opposite surface.
    int neighbors(int i,int j,Move* other) const {
        if(p[j][i].dual || p[j][i].layers)return 0;
        int mask=0;
        for(int d=0;d<4;d++){
            int y=j+(d==3)-(d==2),x=i+(d==1)-(d==0);
            if(unsigned(x)>=nx || unsigned(y)>=ny)continue;
            auto q=p[y][x];
            if(q.layers || !distance(p[j][i].main,q.main))continue;
            other[d]=q.main;
            mask|=1<<d;
        }
        return mask;
    }
};

#ifdef __hexagon__
inline V feather(V base,V neighbor,V p,V q,HVX_VectorPred edge){
    V gap=Q6_V_vsplat_R(12);
    auto strong=Q6_Q_vcmp_gt_VwVw(p,add(add(q,q),gap));
    auto reject=Q6_Q_or_QQ(Q6_Q_vcmp_eq_VwVw(p,Q6_V_vzero()),
                           Q6_Q_vcmp_gt_VwVw(q,add(add(p,p),gap)));
    V mid=mean(base,neighbor);
    V soft=mean(mid,Q6_V_vmux_QVV(strong,neighbor,base));
    V mix=Q6_V_vmux_QVV(Q6_Q_xor_QQ(strong,edge),mid,soft);
    return Q6_V_vmux_QVV(reject,base,mix);
}
#else
inline int feather(int base,int neighbor,int p,int q,bool edge){
    if(!p || q>2*p+12)return base;
    return lerp(base,neighbor,1+int(edge)+int(p>2*q+12));
}
#endif

#ifdef __hexagon__
// Fast path for a fractional primary with integer neighbors. The two
// horizontal neighbors contribute opposite halves of the vector. Merge
// their real samples before computing the residual or time interpolation.
struct Sides {
    Interior side[4];
    bool bind(const Sample* samples,int mask,int y0,int y1){
        for(int d=0;d<4;++d)
            if((mask&(1<<d)) && !side[d].bind(samples[d],y0,y1))return false;
        if(!(mask&1))side[0]=side[1];
        if(!(mask&2))side[1]=side[0];
        return true;
    }
};
// Specialize the time fraction outside the inner loop. The two grids
// share the integer sample. Nonzero taps use the same grid as T.
template<int T>
inline V subpixel(V a,V b,int part) {
    if constexpr(!T)return lerp(a,b,part);
    if constexpr(T==2)return mean(a,b);
    if constexpr(T>=4)return lerp(a,b,part==4?4:5);
    V mid=mean(a,b);
    return part==2?mid:mean(mid,part==1?a:b);
}
template<int T,bool X>
inline V interpolate(const uint8_t* src,int part) {
    V a=load(src);
    if constexpr(X)return subpixel<T>(a,load(src+4),part);
    return a;
}
template<int T,bool X,bool Y>
__attribute__((noinline)) inline void soft_rows(const Job& j,int x,int y0,int y1,
                                                Sample s,const Sides& n,int mask,int k){
    constexpr int t=T;
    const int a=s.ay*pitch+s.ax*4,b=s.by*pitch+s.bx*4;
    V u{},v{};
    if constexpr(Y){
        u=interpolate<T,X>(j.a+(y0*pitch+a),s.fx);
        v=interpolate<T,X>(j.b+(y0*pitch+b),s.fx);
    }
    auto half=Q6_Q_vsetq_R(64);
    auto edge=Q6_Q_or_QQ(Q6_Q_vsetq_R(32),Q6_Q_not_Q(Q6_Q_vsetq_R(96)));
    V active=Q6_V_vmux_QVV(half,Q6_V_vsplat_R(-(mask&1)),Q6_V_vsplat_R(-((mask>>1)&1)));
    for(int y=y0;y<y1;y++){
        int base=y*pitch,dy=y-y0;
        V c=interpolate<T,X>(j.a+((y+Y)*pitch+a),s.fx);
        V d=interpolate<T,X>(j.b+((y+Y)*pitch+b),s.fx);
        if constexpr(Y){
            V l=c,r=d;
            c=subpixel<T>(u,l,s.fy);
            d=subpixel<T>(v,r,s.fy);
            u=l;v=r;
        }
        int at=base+x*4;
        V l=*reinterpret_cast<const V*>(j.a+at);
        V r=*reinterpret_cast<const V*>(j.b+at);
        V err=sad(c,d),fixed=sad(l,r),stat=lerp(l,r,t);
        V p=Q6_Vw_vmin_VwVw(err,fixed);
        V m=protect(lerp(c,d,t),stat,fixed,err);
        m=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(fixed,Q6_V_vzero()),m,stat);
        if(mask&3){
            auto& left=n.side[0];auto& right=n.side[1];
            V from=Q6_V_vmux_QVV(half,load(j.a+(base+left.a)),load(j.a+(base+right.a)));
            V to=Q6_V_vmux_QVV(half,load(j.b+(base+left.b)),load(j.b+(base+right.b)));
            m=feather(m,lerp(from,to,t),Q6_V_vand_VV(p,active),sad(from,to),edge);
        }
        int which=dy<16?2:3;
        if(mask&(1<<which)){
            V q;
            V rgb=n.side[which].predict(j,y,t,q);
            auto outer=Q6_Q_vcmp_eq_VwVw(Q6_V_vzero(),Q6_V_vsplat_R(dy<8 || dy>=24?0:1));
            m=feather(m,rgb,p,q,outer);
        }
        *reinterpret_cast<V*>(j.output(k)+at)=m;
    }
}
template<int T>
inline void specialized(const Job& j,int x,int y0,int y1,Sample s,const Sides& sides,int mask,int k) {
    if(s.fy){
        if(s.fx)soft_rows<T,true,true>(j,x,y0,y1,s,sides,mask,k);
        else soft_rows<T,false,true>(j,x,y0,y1,s,sides,mask,k);
    }else{
        if(s.fx)soft_rows<T,true,false>(j,x,y0,y1,s,sides,mask,k);
        else soft_rows<T,false,false>(j,x,y0,y1,s,sides,mask,k);
    }
}
#endif

template<bool Fractional,bool Smooth>
inline void crossfade(const Job& j,int x,int y0,int y1,Move own,Move* other,int mask,int k,int t){
    Sample s=location<Fractional>(x,t,own),side[4]{};
    for(int d=0;d<4;d++)if(mask&(1<<d))side[d]=location<Smooth>(x,t,other[d]);
#ifdef __hexagon__
    if constexpr(!Smooth){
        Sides sides{};
        if(t<=5 && inside(s,y0,y1) && sides.bind(side,mask,y0,y1)){
            switch(t){
            case 1:specialized<1>(j,x,y0,y1,s,sides,mask,k);break;
            case 2:specialized<2>(j,x,y0,y1,s,sides,mask,k);break;
            case 3:specialized<3>(j,x,y0,y1,s,sides,mask,k);break;
            case 4:specialized<4>(j,x,y0,y1,s,sides,mask,k);break;
            default:specialized<5>(j,x,y0,y1,s,sides,mask,k);break;
            }
            return;
        }
    }
#endif
    for(int y=y0;y<y1;y++){
        int at=y*pitch+x*4,dy=y-y0;
        const int v=dy<16?2:3;
        auto* out=j.output(k)+at;
#ifdef __hexagon__
        V a=*reinterpret_cast<const V*>(j.a+at),b=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(a,b),still=lerp(a,b,t),r;
        V own_rgb=predict<Fractional>(j,s,y,t,r);
        V m=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(d,Q6_V_vzero()),protect(own_rgb,still,d,r),still);
        V p=Q6_Vw_vmin_VwVw(r,d);
        if(mask&3){
            V left=Q6_V_vzero(),right=left;
            V l=Q6_V_vsplat_R(2048),h=l;
            if(mask&1)left=predict<Smooth>(j,side[0],y,t,l);
            if(mask&2)right=predict<Smooth>(j,side[1],y,t,h);
            auto half=Q6_Q_vsetq_R(64);
            auto edge=Q6_Q_or_QQ(Q6_Q_vsetq_R(32),Q6_Q_not_Q(Q6_Q_vsetq_R(96)));
            m=feather(m,Q6_V_vmux_QVV(half,left,right),p,Q6_V_vmux_QVV(half,l,h),edge);
        }
        if(mask&(1<<v)){
            V q;
            V neighbor=predict<Smooth>(j,side[v],y,t,q);
            auto edge=Q6_Q_vcmp_eq_VwVw(Q6_V_vzero(),Q6_V_vsplat_R(dy<8 || dy>=24?0:1));
            m=feather(m,neighbor,p,q,edge);
        }
        *reinterpret_cast<V*>(out)=m;
#else
        Pixels center,adjacent[4];
        predict(j,s,y,t,center);
        for(int d=0;d<4;d++)if((d<2 || d==v) && (mask&(1<<d)))predict(j,side[d],y,t,adjacent[d]);
        for(int i=0;i<32;i++){
            int z=at+4*i,d=0;
            for(int c=0;c<4;c++)d+=diff(j.a[z+c],j.b[z+c]);
            int h=i>=16,r=center.cost[i],p=low(d,r);
            for(int c=0;c<4;c++){
                int u=lerp(j.a[z+c],j.b[z+c],t),m=center.rgba[i][c];
                m=(!d || r>2*d+12)?u:r>d+12?avg(u,m):m;
                if(mask&(1<<h))m=feather(m,adjacent[h].rgba[i][c],p,adjacent[h].cost[i],i<8||i>=24);
                if(mask&(1<<v))m=feather(m,adjacent[v].rgba[i][c],p,adjacent[v].cost[i],dy<8||dy>=24);
                out[4*i+c]=uint8_t(m);
            }
        }
#endif
    }
}

template<int Count>
inline void overlap(Job& j,const Plans& plans,int task){
    int row=task/(nx/group),i0=(task%(nx/group))*group;
    int y0=row*32-j.first_row,y1=low(H-j.first_row,y0+32);
    for(int i=i0;i<i0+group;i++){
        const Plan& p=plans.p[row][i];
        Move other[4];
        int mask=plans.neighbors(i,row,other);
        if(!mask){
            if(j.mode==26)render_tile<Count,false,true>(j,i,y0,y1,p);
            else render_tile<Count,true,true>(j,i,y0,y1,p);
            continue;
        }
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            if(j.mode==24)crossfade<true,true>(j,i*32,y0,y1,p.main,other,mask,k,t);
            else if(j.mode==26)crossfade<false,false>(j,i*32,y0,y1,p.main,other,mask,k,t);
            else crossfade<true,false>(j,i*32,y0,y1,p.main,other,mask,k,t);
        }
    }
}
} // namespace zr::adaptive
