// Isolated midpoint experiment. No RPC or inline contract changes.
#pragma once
#include "stroke.h"
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif

namespace five {
constexpr int width=1920,height=1080,blocks=width/128;
struct alignas(128) State {
    uint8_t cells[height][width];
    // Stream owner supplies a monotonically increasing real endpoint ID,
    // with an explicit break on a cut, mode change or projection reset.
    uint64_t last;
    bool valid;
};

#ifdef __hexagon__
using V=HVX_Vector;
struct Row { V lo[blocks], hi[blocks], same[blocks]; };
struct Scratch { Row rows[7]; };
inline V pick(V a,V b,V c,V d) {
    return Q6_Vb_vpacko_VhVh(Q6_Vh_vpacke_VwVw(d,c),Q6_Vh_vpacke_VwVw(b,a));
}
inline V greens(const V* p) {return pick(p[0],p[1],p[2],p[3]);}
inline V min8(V a,V b){return Q6_Vub_vmin_VubVub(a,b);}
inline V max8(V a,V b){return Q6_Vub_vmax_VubVub(a,b);}
inline V sub(V a,V b){return Q6_Vub_vsub_VubVub_sat(a,b);}
inline V both(V a,V b){return Q6_V_vand_VV(a,b);}
inline V either(V a,V b){return Q6_V_vor_VV(a,b);}

inline void prepare(const V* a,const V* b,Row& r){
    for(int k=0;k<blocks;k++,a+=4,b+=4){
        V u=greens(a),v=greens(b);
        r.lo[k]=min8(u,v);
        r.hi[k]=max8(u,v);
        auto close=[](V x,V y){
            V e=sub(Q6_Vub_vabsdiff_VubVub(x,y),Q6_V_vsplat_R(0x18181818));
            return Q6_V_vand_QR(Q6_Q_vcmp_eq_VwVw(both(e,Q6_V_vsplat_R(0xffffff)),Q6_V_vzero()),-1);
        };
        r.same[k]=pick(close(a[0],b[0]),close(a[1],b[1]),close(a[2],b[2]),close(a[3],b[3]));
    }
}

inline V mark(const Row& r,const Row& up,const Row& down,int k){
    const int l=k?k-1:0, t=k+1==blocks?k:k+1;
    V lo=r.lo[k],hi=r.hi[k];
    V h1=max8(Q6_V_valign_VVR(hi,r.hi[l],125),Q6_V_valign_VVR(r.hi[t],hi,3));
    V h2=min8(Q6_V_valign_VVR(lo,r.lo[l],125),Q6_V_valign_VVR(r.lo[t],lo,3));
    V plus=min8(h1,max8(up.hi[k],down.hi[k]));
    V minus=max8(h2,min8(up.lo[k],down.lo[k]));
    V thr=Q6_V_vsplat_R(0x2f2f2f2f);
    V pos=Q6_V_vand_QR(Q6_Q_vcmp_gt_VubVub(sub(lo,plus),thr),0x01010101);
    V neg=Q6_V_vand_QR(Q6_Q_vcmp_gt_VubVub(sub(minus,hi),thr),0x02020202);
    V s=both(either(pos,neg),r.same[k]);
    if(!k)s=Q6_V_vmux_QVV(Q6_Q_vsetq_R(4),Q6_V_vzero(),s);
    if(k==blocks-1)s=Q6_V_vmux_QVV(Q6_Q_vsetq_R(124),s,Q6_V_vzero());
    return s;
}

inline void paint(const V* a,const V* b,V* m,const Row& r,int k,V s){
    V center=greens(m);
    V margin=Q6_V_vsplat_R(0x1f1f1f1f);
    V light=Q6_V_vand_QR(Q6_Q_vcmp_gt_VubVub(sub(r.lo[k],center),margin),0x01010101);
    V dark=Q6_V_vand_QR(Q6_Q_vcmp_gt_VubVub(sub(center,r.hi[k]),margin),0x02020202);
    V take=both(s,either(light,dark));
    // Replicate each decision over its four channels. Input alpha is opaque.
    auto halves=Q6_W_vshuff_VVR(take,take,-1);
    auto store=[&](int i,V flags){
        Q6_vmem_QRIV(Q6_Q_vcmp_gt_VubVub(flags,Q6_V_vzero()),m+i,Q6_Vub_vavg_VubVub_rnd(a[i],b[i]));
    };
    auto words=[&](int i,V v){
        auto q=Q6_W_vshuff_VVR(v,v,-2);
        store(i,Q6_V_lo_W(q));
        store(i+1,Q6_V_hi_W(q));
    };
    words(0,Q6_V_lo_W(halves));
    words(2,Q6_V_hi_W(halves));
}
#else
struct Scratch {};
#endif

// One exclusive scratch area per active band, one history per stream.
// The caller serializes real pairs, partitions [4,height-4) without overlap
// and synchronizes workers before committing the new pair identity.
inline void band(const uint8_t* a,const uint8_t* b,uint8_t* m,
                 State& state,Scratch& scratch,int begin,int end,bool continuous){
#ifdef __hexagon__
    auto srcA=reinterpret_cast<const V*>(a);
    auto srcB=reinterpret_cast<const V*>(b);
    auto out=reinterpret_cast<V*>(m);
    constexpr int pitch=4*blocks;
    auto load=[&](int y){prepare(srcA+y*pitch,srcB+y*pitch,scratch.rows[y%7]);};
    for(int i=begin-3;i<begin+3;i++)load(i);
    for(int y=begin;y<end;y++){
        load(y+3);
        const Row& row=scratch.rows[y%7];
        V* history=reinterpret_cast<V*>(state.cells[y]);
        for(int k=0;k<blocks;k++){
            V s=mark(row,scratch.rows[(y-3)%7],scratch.rows[(y+3)%7],k);
            V prev=continuous?history[k]:Q6_V_vzero();
            history[k]=either(s,both(Q6_Vw_vasl_VwR(prev,2),Q6_V_vsplat_R(0xfcfcfcfc)));
            if(!continuous)continue;
            V q=both(prev,Q6_Vub_vlsr_VubR(prev,2));
            V active=both(s,both(q,Q6_Vub_vlsr_VubR(prev,4)));
            int i=y*pitch+4*k;
            paint(srcA+i,srcB+i,out+i,row,k,active);
        }
    }
#else
    (void)scratch;
    for(int y=begin;y<end;y++)for(int x=0;x<width;x++){
        int d=4*(y*width+x);
        int s=(x<4 || x>=width-4)?0:stroke::mark(a+d,b+d,width*4);
        int prev=continuous?state.cells[y][x]:0;
        state.cells[y][x]=uint8_t((prev<<2)|s);
        int active=s&prev&(prev>>2)&(prev>>4);
        if(stroke::displaced(active,a[d+1],b[d+1],m[d+1]))
            for(int j=d;j<d+4;j++)m[j]=uint8_t((a[j]+b[j]+1)/2);
    }
#endif
}

// Call only after successful mode 70 rendering of the single 1/2 phase.
// Exclusively owned, packed 1080p RGBA8 buffers with alpha 255.
inline bool apply(State& state,Scratch& scratch,const uint8_t* a,const uint8_t* b,
                  uint8_t* m,uint64_t first,bool discontinuity){
    if(discontinuity || !a || !b || !m || a==b || a==m || b==m ||
       ((uintptr_t(a)|uintptr_t(b)|uintptr_t(m))&127) || first==UINT64_MAX){
        state.valid=false;
        return false;
    }
    const bool chain=state.valid && state.last==first;
    band(a,b,m,state,scratch,4,height-4,chain);
    state.last=first+1;
    state.valid=true;
    return true;
}
} // namespace five
