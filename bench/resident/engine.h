// Experimental resident interpolator, integer arithmetic on both hosts and HVX.
// A symmetric displacement at the middle of a 32x32 support. Each step is
// parallel over independent bands. The last tile row may be partial.
#pragma once
#include "adaptive/modes.h"
#include "adaptive/schedule.h"
#include <stdint.h>
#include <new>
#include <type_traits>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif

namespace zr {
#ifndef RESIDENT_HEIGHT
#define RESIDENT_HEIGHT 720
#endif
constexpr int H = RESIDENT_HEIGHT, W = H*16/9, pitch = W * 4, bytes = pitch * H;
static_assert(H==720 || H==1080);
static_assert(W%128==0 && H%8==0);
constexpr int nx = W / 32, ny = (H + 31) / 32;
constexpr int qw = W/4, qh = H/4, stride = H==720?640:768, edge = 128;
constexpr int hw = W/2, hh = H/2, hstride = H==720?896:1280, hedge = 128;
static_assert(stride>=edge+((qw+255)/256)*256);
static_assert(hstride>=2*hedge+hw);
constexpr int samples = 17, arena = (samples+outputs)*bytes;
constexpr int ring = (2+outputs)*bytes;
constexpr int S = 8, T = 6;
struct alignas(128) Grid {
    uint8_t y[qh][stride];
    const uint8_t* row(int j) const { return y[j<0?0:j>=qh?qh-1:j]+edge; }
};
struct alignas(128) Half {
    uint8_t y[hh][hstride];
    const uint8_t* row(int j) const { return y[j<0?0:j>=hh?hh-1:j]+hedge; }
};
struct Move { int x, y, cost; };
struct State {
    Grid g[2];
    Half h[2];
    Move coarse[ny][nx], fine[ny][nx];
    uint8_t stroke[ny][nx];
    // Persistent per-8x8-cell screen HUD density across consecutive pairs (Q2 fixed-point 0..255).
    // Resets automatically when slot == 0 or slot != hud_next.
    uint8_t hud_dens[H/8][W/8];
    uint8_t hud_active[H/8][W/8];
    uint8_t hud_tile[ny][nx];
    int hud_next;
    // The camera passes run serially. Each finishes all pool jobs before
    // returning and keeps only the fitted model. Their largest proposals
    // otherwise exceed the 16 KiB dispatch stack on some v73 devices.
    alignas(128) unsigned char camera[20*1024];
    template<class T> void* camera_storage(){
        static_assert(sizeof(T)<=sizeof(camera) && alignof(T)<=128);
        static_assert(std::is_trivially_destructible_v<T>);
        return camera;
    }
};
struct Job {
    State *s;
    const uint8_t *a,*b;
    uint8_t* dest;
    int src, mode, phase;
    bool cut;
    // The original replay packs the outputs consecutively. A compositor
    // can instead lend us distinct, already mapped presentation buffers.
    uint8_t* later[2]{};
    uint8_t* history{};
    bool reload{};
    // A high-resolution work window rebases real and output pointers.
    // Coarse motion and vote coordinates always stay global.
    int first_row{};
    Schedule schedule{};
    uint8_t* output(int k) const {
        return k && later[k-1] ? later[k-1] : dest+k*bytes;
    }
};
inline int bound(int i, int m) { return i<0?0:i>m?m:i; }
inline int diff(int a, int b) { return a>b?a-b:b-a; }
inline int avg(int a,int b){ return (a+b+1)/2; }
inline int rnd(int v, int d) { return v<0 ? -((-v+d/2)/d) : (v+d/2)/d; }
#ifdef __hexagon__
using V=HVX_Vector;
inline V load(const uint8_t* p) { return *reinterpret_cast<const HVX_UVector*>(p); }
inline V add(V a,V b) { return Q6_Vw_vadd_VwVw(a,b); }
inline V sad(V a,V b) {
    return Q6_Vuw_vrmpy_VubRub(Q6_Vub_vabsdiff_VubVub(a,b),0x01010101);
}
inline V mean(V a,V b) { return Q6_Vub_vavg_VubVub_rnd(a,b); }
template<bool Keep>
inline V luma32(const uint8_t* p,uint8_t* out,int delta,V* top_luma=nullptr,V* bot_luma=nullptr) {
    p+=delta;
    const auto* v = reinterpret_cast<const V*>(p);
    constexpr int step=W/32;
    V a=v[0],b=v[step],d=v[2*step],e=v[3*step];
    if constexpr(Keep){
        auto* target=reinterpret_cast<V*>(out+delta);
        target[0]=a;target[step]=b;target[2*step]=d;target[3*step]=e;
    }
    V ab=mean(a,b), de=mean(d,e);
    if(top_luma)*top_luma=Q6_Vuw_vrmpy_VubRub(ab,0x001d964d);
    if(bot_luma)*bot_luma=Q6_Vuw_vrmpy_VubRub(de,0x001d964d);
    V c=mean(ab,de);
    return Q6_Vuw_vrmpy_VubRub(c,0x001d964d);
}
template<bool Keep>
inline V reduce128(const uint8_t* p,uint8_t* out,int delta,V* half_top=nullptr,V* half_bot=nullptr) {
    if(half_top && half_bot){
        V t0,t1,t2,t3,b0,b1,b2,b3;
        V q0=luma32<Keep>(p,out,delta,&t0,&b0);
        V q1=luma32<Keep>(p,out,delta+128,&t1,&b1);
        V q2=luma32<Keep>(p,out,delta+256,&t2,&b2);
        V q3=luma32<Keep>(p,out,delta+384,&t3,&b3);
        *half_top=Q6_Vb_vpacko_VhVh(Q6_Vh_vpacke_VwVw(t3,t2),Q6_Vh_vpacke_VwVw(t1,t0));
        *half_bot=Q6_Vb_vpacko_VhVh(Q6_Vh_vpacke_VwVw(b3,b2),Q6_Vh_vpacke_VwVw(b1,b0));
        V a = Q6_Vh_vpacke_VwVw(q1,q0);
        V b = Q6_Vh_vpacke_VwVw(q3,q2);
        V y = Q6_Vb_vpacko_VhVh(b,a);
        return Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(y,0x01010101),2);
    }
    auto read=[&](int i){return luma32<Keep>(p,out,i+delta);};
    V a = Q6_Vh_vpacke_VwVw(read(128),read(0));
    V b = Q6_Vh_vpacke_VwVw(read(384),read(256));
    V y = Q6_Vb_vpacko_VhVh(b,a);
    return Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(y,0x01010101),2);
}
inline void prefetch(const void* p, int width, int rows) {
    const uint64_t cmd = (uint64_t(pitch)<<32)|(uint32_t(width)<<16)|uint32_t(rows);
    asm volatile("l2fetch(%0,%1)" :: "r"(p), "r"(cmd) : "memory");
}
#endif
template<bool Keep=false>
inline void shrink(const uint8_t* source,Grid& g,int j,uint8_t* history=nullptr,Half* half=nullptr) {
    const uint8_t* p=source+j*4*pitch;
    if constexpr(Keep) history+=j*4*pitch;
    uint8_t* q=g.y[j]+edge;
    uint8_t* ht=half?half->y[2*j]+hedge:nullptr;
    uint8_t* hb=half?half->y[2*j+1]+hedge:nullptr;
#ifdef __hexagon__
    if (j+4<qh) prefetch(p+16*pitch,pitch,4);
    auto pair_half=[](V lo,V hi){
        return mean(Q6_Vb_vpacke_VhVh(hi,lo),Q6_Vb_vpacko_VhVh(hi,lo));
    };
    for(int x=0;x<W;x+=512) {
        if(half){
            V t0,b0,t1,b1;
            V r0=reduce128<Keep>(p,history,4*x,&t0,&b0);
            V r1=reduce128<Keep>(p,history,4*x+512,&t1,&b1);
            *reinterpret_cast<V*>(ht+x/2)=pair_half(t0,t1);
            *reinterpret_cast<V*>(hb+x/2)=pair_half(b0,b1);
            V a=Q6_Vh_vpacke_VwVw(r1,r0);
            V b=Q6_V_vzero();
            if(x+512<=W){
                V t2,b2,t3,b3;
                V r2=reduce128<Keep>(p,history,4*x+1024,&t2,&b2);
                V r3=reduce128<Keep>(p,history,4*x+1536,&t3,&b3);
                *reinterpret_cast<V*>(ht+x/2+128)=pair_half(t2,t3);
                *reinterpret_cast<V*>(hb+x/2+128)=pair_half(b2,b3);
                b=Q6_Vh_vpacke_VwVw(r3,r2);
            }else if(x+384<=W){
                V t2,b2;
                V r2=reduce128<Keep>(p,history,4*x+1024,&t2,&b2);
                V z=Q6_V_vzero();
                V pt=pair_half(t2,z), pb=pair_half(b2,z);
                Q6_vmaskedstoreq_QAV(Q6_Q_vsetq_R(64),reinterpret_cast<V*>(ht+x/2+128),pt);
                Q6_vmaskedstoreq_QAV(Q6_Q_vsetq_R(64),reinterpret_cast<V*>(hb+x/2+128),pb);
                b=Q6_Vh_vpacke_VwVw(z,r2);
            }
            *reinterpret_cast<V*>(q+x/4)=Q6_Vb_vpacke_VhVh(b,a);
        }else{
            auto read=[&](int i){return reduce128<Keep>(p,history,4*x+i);};
            V a=Q6_Vh_vpacke_VwVw(read(512),read(0));
            // 1080p leaves three 128-pixel chunks. The third must still
            // reach both the pyramid and the optional local copy.
            V b=Q6_V_vzero();
            if(x+512<=W)b=Q6_Vh_vpacke_VwVw(read(1536),read(1024));
            else if(x+384<=W)b=Q6_Vh_vpacke_VwVw(Q6_V_vzero(),read(1024));
            *reinterpret_cast<V*>(q+x/4)=Q6_Vb_vpacke_VhVh(b,a);
        }
    }
#else
    if constexpr(Keep)memcpy(history,p,4*pitch);
    for(int x=0;x<W;x+=4) {
        int sum=0;
        for(int k=0;k<4;++k) {
            auto c=[&](int i){
                auto* t=p+(x+k)*4+i;
                return avg(avg(t[0],t[pitch]),avg(t[2*pitch],t[3*pitch]));
            };
            sum+=(77*c(0)+150*c(1)+29*c(2))>>8;
        }
        q[x/4]=sum/4;
        if(half){
            for(int k=0;k<2;++k){
                auto luma=[&](const uint8_t* r,int col){
                    auto c=[&](int i){return avg(r[col*4+i],r[pitch+col*4+i]);};
                    return (77*c(0)+150*c(1)+29*c(2))>>8;
                };
                int col=x+2*k;
                ht[col/2]=uint8_t(avg(luma(p,col),luma(p,col+1)));
                hb[col/2]=uint8_t(avg(luma(p+2*pitch,col),luma(p+2*pitch,col+1)));
            }
        }
    }
#endif
    memset(q-edge,q[0],edge);
    memset(q+qw,q[qw-1],stride-edge-qw);
    if(half){
        memset(ht-hedge,ht[0],hedge);
        memset(ht+hw,ht[hw-1],hstride-hedge-hw);
        memset(hb-hedge,hb[0],hedge);
        memset(hb+hw,hb[hw-1],hstride-hedge-hw);
    }
}

inline void prepare(Job& job,int row) {
    Half* h0=job.mode>=70?&job.s->h[0]:nullptr;
    Half* hb=job.mode>=70?&job.s->h[(job.src+1)&1]:nullptr;
    if(job.history){
        if(!job.src)shrink<true>(job.a,job.s->g[0],row,job.history,h0);
        else if(job.reload){
            // Original real remains pinned. Refill the raw pixels only,
            // since the quarter luma image is kept outside local memory.
            auto* dst=job.history+(job.src&1)*bytes+row*4*pitch;
            auto* src=job.a+row*4*pitch;
#ifdef __hexagon__
            if(row+4<qh)prefetch(src+16*pitch,pitch,4);
            for(int i=0;i<4*pitch;i+=128)
                *reinterpret_cast<V*>(dst+i)=*reinterpret_cast<const V*>(src+i);
#else
            memcpy(dst,src,4*pitch);
#endif
        }
        int idx=(job.src+1)&1;
        shrink<true>(job.b,job.s->g[idx],row,job.history+idx*bytes,hb);
        return;
    }
    if (job.src==0) shrink(job.a,job.s->g[0],row,nullptr,h0);
    shrink(job.b,job.s->g[(job.src+1)&1],row,nullptr,hb);
}

// Score 16 tiles per vector, accumulating eight rows in 4-byte partial
// sums. Low bits implement deterministic tie breaking, including zero.
inline void search(Job& job,int j) {
    const auto& a=job.s->g[job.src&1];
    const auto& b=job.s->g[(job.src+1)&1];
    for(int col=0;col<qw;col+=128){
        alignas(128) int best[32];
#ifdef __hexagon__
        V minima=Q6_V_vsplat_R(0x7fffffff);
#else
        for(int& v:best) v=0x7fffffff;
#endif
        for(int dy=-T;dy<=T;dy++) for(int dx=-S;dx<=S;dx++) {
            int bias=(dx||dy)?32+4*(diff(dx,0)+diff(dy,0)):0;
            int key=(bias<<8)+(dy+T)*(2*S+1)+(dx+S);
            int ax=col-dx/2, ay=j*8-dy/2;
#ifdef __hexagon__
            V s=Q6_V_vzero();
#pragma clang loop unroll(full)
            for(int y=0;y<8;y++)
                s=add(s,sad(load(a.row(ay+y)+ax),load(b.row(ay+y+dy)+ax+dx)));
            s=add(s,Q6_V_vror_VR(s,4));
            V v=add(Q6_Vw_vasl_VwR(s,8),Q6_V_vsplat_R(key));
            minima=Q6_Vw_vmin_VwVw(minima,v);
#else
            for(int k=0;k<16 && col+k*8<qw;k++){
                int sum=0;
                for(int y=0;y<8;y++){
                    auto pa=a.row(ay+y)+ax+k*8;
                    auto pb=b.row(ay+y+dy)+ax+dx+k*8;
                    for(int x=0;x<8;x++) sum+=diff(pa[x],pb[x]);
                }
                int v=(sum<<8)+key;
                if(v<best[k*2]) best[k*2]=v;
            }
#endif
        }
#ifdef __hexagon__
        *reinterpret_cast<V*>(best)=minima;
#endif
        for(int k=0;k<16 && col+k*8<qw;k++){
            int id=best[2*k]&255;
            job.s->coarse[j][col/8+k]={4*(id%(2*S+1)-S),4*(id/(2*S+1)-T),best[2*k]>>8};
        }
    }
}

// Keep the two strips the same distance apart at the edges. Use no
// speculative load beyond the mapped frame, even on the rightmost tile.
inline int score(const Job& job,int x,int y,int dx,int dy) {
    int left=bound(x-dx/2+(dx<0?dx:0),W-32-diff(dx,0));
    int ax=left+(dx<0?-dx:0);
    int ay=y-dy/2;
#ifdef __hexagon__
    V val=Q6_V_vzero();
#else
    int total=0;
#endif
    const bool sparse=job.mode==5 || job.mode==6 || job.mode==7 || job.mode==9;
    for(int j=0;j<(sparse?2:4);j++){
        int u=ay+(sparse?7+16*j:4+8*j);
        int top=bound(u+(dy<0?dy:0),H-1-diff(dy,0));
        int row=top+(dy<0?-dy:0);
        auto* a=job.a+pitch*row+ax*4;
        auto* b=job.b+pitch*(row+dy)+(ax+dx)*4;
#ifdef __hexagon__
        val=add(val,sad(load(a),load(b)));
#else
        for(int k=0;k<128;k++) total+=diff(a[k],b[k]);
#endif
    }
#ifdef __hexagon__
    val=add(val,Q6_V_vror_VR(val,64));
    val=add(val,Q6_V_vror_VR(val,32));
    val=add(val,Q6_V_vror_VR(val,16));
    val=add(val,Q6_V_vror_VR(val,8));
    val=add(val,Q6_V_vror_VR(val,4));
    alignas(128) int out[32];
    *reinterpret_cast<V*>(out)=val;
    int total=out[0];
#endif
    return (sparse?total*2:total)+((dx||dy)?128+4*(diff(dx,0)+diff(dy,0)):0);
}

inline void refine(Job& job,int j) {
    for (int i=0;i<nx;++i) {
        Move v=job.s->coarse[j][i];
        if(job.mode>=2 && v.cost && !(job.mode>=4 && v.cost<=22)){
            int x=i*32,y=j*32;
            v.cost=score(job,x,y,v.x,v.y);
            auto test=[&](int u,int w) {
                if(u==v.x && w==v.y) return;
                int cost=score(job,x,y,u,w);
                if(cost<v.cost) v={u,w,cost};
            };
            if(job.mode>=3 && job.mode!=6){
                if(i>0){const auto& n=job.s->coarse[j][i-1];test(n.x,n.y);}
                if(i+1<nx){const auto& n=job.s->coarse[j][i+1];test(n.x,n.y);}
                if(j>0){const auto& n=job.s->coarse[j-1][i];test(n.x,n.y);}
                if(j+1<ny){const auto& n=job.s->coarse[j+1][i];test(n.x,n.y);}
            }
            if(v.cost>(job.mode>=4?240:128)) for(int step=2;step>=1;step/=2) {
                int sx=v.x,sy=v.y;
                for(int k=-step;k<=step;k+=step)
                    for(int l=-step;l<=step;l+=step)
                        if((k||l) && (job.mode!=6 || !(k&&l))) test(sx+l,sy+k);
            }
            test(0,0);
        }
        job.s->fine[j][i]=v;
    }
}

#ifdef __hexagon__
inline V strip(const uint8_t* image,int x,int y) {
    const uint8_t* p=image+pitch*bound(y,H-1);
    if(x<0){
        V a=Q6_V_vsplat_R(*reinterpret_cast<const int*>(p));
        return x<=-32?a:Q6_V_vlalign_VVR(load(p),a,-x*4);
    }
    if(x>W-32){
        V b=Q6_V_vsplat_R(*reinterpret_cast<const int*>(p+pitch-4));
        return x>=W?b:Q6_V_valign_VVR(b,load(p+pitch-128),(x-W+32)*4);
    }
    return load(p+4*x);
}
inline V protect(V c,V g,V d,V r) {
    V bias=add(d,Q6_V_vsplat_R(12));
    V half=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(r,bias),mean(c,g),c);
    return Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(r,add(bias,d)),g,half);
}

// Mode 9 computes the same three images as mode 7. The unshifted
// source pixels and their disagreement are independent of phase.
inline void paint_three(Job& job,int j) {
    for(int y=j*8;y<j*8+8;y++){
        if(y+4<H){
            prefetch(job.a+(y+4)*pitch,pitch,1);
            prefetch(job.b+(y+4)*pitch,pitch,1);
        }
        if(job.cut){
            for(int k=0;k<3;k++) memcpy(job.dest+k*bytes+y*pitch,job.b+y*pitch,pitch);
            continue;
        }
        for(int i=0;i<nx;i++){
            const Move v=job.s->fine[y/32][i];
            int x=i*32, at=y*pitch+x*4;
            V u=load(job.a+at), w=load(job.b+at);
            V m=mean(u,w), d=sad(u,w);
#pragma clang loop unroll(full)
            for(int t=1;t<=3;t++){
                V c=t==2?m:mean(m,t<2?u:w);
                if(v.x || v.y){
                    V a=strip(job.a,x-rnd(t*v.x,4),y-rnd(t*v.y,4));
                    V b=strip(job.b,x+rnd((4-t)*v.x,4),y+rnd((4-t)*v.y,4));
                    V g=mean(a,b);
                    c=protect(t==2?g:mean(g,t<2?a:b),c,d,sad(a,b));
                }
                *reinterpret_cast<V*>(job.dest+(t-1)*bytes+at)=c;
            }
        }
    }
}
#endif

inline void paint(Job& job,int j) {
    const int t=job.phase;
    for (int y=j*8;y<j*8+8;++y){
        auto* out=job.dest+y*pitch;
#ifdef __hexagon__
        if (y+4<H) {
            prefetch(job.a+(y+4)*pitch,pitch,1);
            prefetch(job.b+(y+4)*pitch,pitch,1);
        }
#endif
        if(job.cut){memcpy(out,job.b+y*pitch,pitch);continue;}
        for(int i=0;i<nx;i++){
            const Move v=job.s->fine[y/32][i];
            int x=i*32;
            int ax=x-rnd(t*v.x,4), ay=y-rnd(t*v.y,4);
            int bx=ax+v.x,by=ay+v.y;
            // The same rounding direction at both endpoints shifts the
            // picture by half a pixel for odd velocities at the midpoint.
            // Instead bracket the true position symmetrically with the
            // two available samples. Keep quarter phases consistent.
            if(job.mode>=4){
                bx=x+rnd((4-t)*v.x,4);
                by=y+rnd((4-t)*v.y,4);
            }
#ifdef __hexagon__
            V a=strip(job.a,ax,ay), b=strip(job.b,bx,by);
            V m=mean(a,b);
            V c=t==2?m:mean(m,t<2?a:b);
            // Per-pixel agreement at the original and motion-shifted
            // addresses. Use a single decision for all colour channels.
            if(job.mode>=7 && (v.x || v.y)){
                V u=load(job.a+y*pitch+4*x), w=load(job.b+y*pitch+4*x);
                V d=sad(u,w), r=sad(a,b);
                V g=mean(u,w);
                if(t!=2) g=mean(g,t<2?u:w);
                c=protect(c,g,d,r);
            }
            *reinterpret_cast<V*>(out+4*x)=c;
#else
            for(int k=0;k<32;k++) {
                int ia=bound(ay,H-1)*pitch+bound(ax+k,W-1)*4;
                int ib=bound(by,H-1)*pitch+bound(bx+k,W-1)*4;
                int at=y*pitch+(x+k)*4;
                int r=0,d=0;
                if(job.mode>=7) for(int h=0;h<4;h++) {
                    r+=diff(job.a[ia+h],job.b[ib+h]);
                    d+=diff(job.a[at+h],job.b[at+h]);
                }
                for(int h=0;h<4;h++) {
                    auto mix=[&](int a,int b){int m=avg(a,b);return t==2?m:avg(m,t<2?a:b);};
                    int c=mix(job.a[ia+h],job.b[ib+h]);
                    if(r>d+12) {
                        int g=mix(job.a[at+h],job.b[at+h]);
                        c=r>2*d+12?g:avg(g,c);
                    }
                    out[(x+k)*4+h]=c;
                }
            }
#endif
        }
    }
}

inline bool is_cut(const Job& job) {
    // Reject a large residual across most of the screen. Threshold is
    // experimental. A wipe or local occlusion should not invalidate a pair.
    int bad=0;
    for(auto& row:job.s->coarse) for(auto& v:row) bad+=v.cost>24*64;
    return bad>nx*ny*3/4;
}
} // namespace zr
