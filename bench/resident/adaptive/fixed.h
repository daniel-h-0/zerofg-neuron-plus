// A fixed overlay can be sharply defined even when transparency or
// compression makes the two real frames disagree by a few levels.
#pragma once
#include "warp.h"

namespace zr::adaptive {
namespace fixed {
// Require four stable 4x4 luma cells. A strong straight edge can count
// on its own. Weaker edges must repeat in both directions. This reduces false
// matches when a moving grille lines up again in the next frame.
// The final decision still depends on the individual real pixels.
constexpr int quiet=10,edge_level=64,texture=16,stable=12;
constexpr int close_rgb=80,margin=64;

#ifdef __hexagon__
inline V shift(V v){return Q6_V_valign_VVR(v,v,1);}
inline V delta(V x,V y){return Q6_Vub_vabsdiff_VubVub(x,y);}
struct Line {
    V a,b,change,across;
    Line(const State& state,int x,int y){
        a=load(state.g[0].row(y)+x);
        b=load(state.g[1].row(y)+x);
        V d=delta(a,b);
        change=Q6_Vub_vmax_VubVub(d,shift(d));
        across=Q6_Vub_vmin_VubVub(delta(a,shift(a)),delta(b,shift(b)));
    }
    V squares(const Line& next)const{
        V down=Q6_Vub_vmin_VubVub(delta(a,next.a),delta(b,next.b));
        V h=Q6_Vub_vmin_VubVub(across,next.across);
        V v=Q6_Vub_vmin_VubVub(down,shift(down));
        V d=Q6_Vub_vmax_VubVub(change,next.change);
        auto test=[&](V strength,int threshold,int limit){
            auto strong=Q6_Q_vcmp_gt_VubVub(strength,Q6_V_vsplat_R((threshold-1)*0x01010101));
            auto calm=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R(limit*0x01010101),d);
            return Q6_Q_and_QQ(strong,calm);
        };
        auto line=test(Q6_Vub_vmax_VubVub(h,v),edge_level,quiet);
        auto patch=test(Q6_Vub_vmin_VubVub(h,v),texture,stable);
        return Q6_V_vmux_QVV(Q6_Q_or_QQ(line,patch),Q6_V_vsplat_R(0x01010101),Q6_V_vzero());
    }
};
struct alignas(128) Expand {
    int bit[32]{};
    constexpr Expand(){
        for(int i=0;i<32;i++)bit[i]=1<<(i/4);
    }
};
inline constexpr Expand lanes{};
#else
inline bool square(const State& state,int x,int y){
    int change=0,h=255,v=255;
    for(int i=0;i<2;i++)for(int k=0;k<2;k++)
        change=high(change,diff(state.g[0].row(y+i)[x+k],state.g[1].row(y+i)[x+k]));
    if(change>=high(quiet,stable))return false;
    for(auto& g:state.g){
        auto a=g.row(y)+x,b=g.row(y+1)+x;
        h=low(h,low(diff(a[0],a[1]),diff(b[0],b[1])));
        v=low(v,low(diff(a[0],b[0]),diff(a[1],b[1])));
    }
    return (high(h,v)>=edge_level && change<quiet) || (low(h,v)>=texture && change<stable);
}
#endif

// Four independent jobs share a tile row. Save the flags for one job
// in a single vector. Each word represents four columns over eight rows,
// with the top row in the low nibble. Unused bottom rows stay clear.
template<int Width>
struct Map {
    uint32_t value[32];
    void make(const State& state,int i0,int row){
        const int rows=low(8,qh-row*8);
        int x=i0*8,y=row*8;
#ifdef __hexagon__
        static_assert(Width*8+2<=128 && edge+qw-Width*8-1+128<=stride);
        Line top(state,x-1,y-1);
        V above=Q6_V_vzero(),packed=above;
        for(int r=-1;r<rows;r++){
            Line bottom(state,x-1,y+r+1);
            V below=top.squares(bottom);
            if(r>=0){
                V q=Q6_V_vor_VV(above,below);
                V flags=Q6_V_vor_VV(q,shift(q));
                V nibble=Q6_Vuw_vrmpy_VubRub(flags,0x08040201);
                packed=Q6_V_vor_VV(packed,Q6_Vw_vasl_VwR(nibble,r*4));
            }
            above=below;
            top=bottom;
        }
        memcpy(value,&packed,sizeof(packed));
#else
        memset(value,0,sizeof(value));
        for(int r=0;r<rows;r++)for(int tile=0;tile<Width;tile++){
            unsigned bits=0;
            for(int col=0;col<8;col++){
                int u=x+tile*8+col,v=y+r;
                if(square(state,u-1,v-1) || square(state,u,v-1) ||
                   square(state,u-1,v) || square(state,u,v))bits|=1u<<col;
            }
            value[2*tile]|=(bits&15)<<(4*r);
            value[2*tile+1]|=(bits>>4)<<(4*r);
        }
#endif
    }
};

template<int Count,int Width>
#ifdef __hexagon__
__attribute__((noinline))
#endif
inline void restore(const Job& j,const Map<Width>& map,int i0,int y0,unsigned skip=0){
    static_assert(Width%group==0);
    for(int tile=0;tile<group;tile++){
        if(skip&(1u<<tile))continue;
        const int slot=(i0%Width+tile)*2;
        unsigned left=map.value[slot],right=map.value[slot+1];
        unsigned used=left|right;
        while(used){
#ifdef __hexagon__
            int r=__builtin_ctz(used)/4;
#else
            int r=0;
            while(!(used&(15u<<(4*r))))++r;
#endif
            int bits=((left>>(r*4))&15) | (((right>>(r*4))&15)<<4);
            used&=~(15u<<(r*4));
#ifdef __hexagon__
            V cells=Q6_V_vand_VV(*reinterpret_cast<const V*>(lanes.bit),Q6_V_vsplat_R(bits));
            auto use=Q6_Q_vcmp_gt_VwVw(cells,Q6_V_vzero());
#endif
            for(int dy=0;dy<4;dy++){
                int at=(y0+4*r+dy)*pitch+(i0+tile)*128;
#ifdef __hexagon__
                V a=*reinterpret_cast<const V*>(j.a+at),b=*reinterpret_cast<const V*>(j.b+at);
                V gap=sad(a,b);
                auto close=Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(close_rgb),gap);
                V limit=add(add(gap,gap),add(gap,Q6_V_vsplat_R(margin-1)));
                for(int k=0;k<Count;k++){
                    V* output=reinterpret_cast<V*>(j.output(k)+at);
                    V v=*output,still=lerp(a,b,phase(j,Count,k));
                    auto far=Q6_Q_vcmp_gt_VwVw(sad(v,still),limit);
                    *output=Q6_V_vmux_QVV(Q6_Q_and_QQ(use,Q6_Q_and_QQ(close,far)),still,v);
                }
#else
                for(int i=0;i<32;i++)if(bits&(1<<(i/4))){
                    int p=at+4*i;
                    int gap=0;
                    for(int c=0;c<4;c++)gap+=diff(j.a[p+c],j.b[p+c]);
                    if(gap>=close_rgb)continue;
                    for(int k=0;k<Count;k++){
                        auto out=j.output(k)+p;
                        uint8_t still[4];
                        int distance=0;
                        for(int c=0;c<4;c++){
                            still[c]=lerp(j.a[p+c],j.b[p+c],phase(j,Count,k));
                            distance+=diff(still[c],out[c]);
                        }
                        if(distance>=3*gap+margin)memcpy(out,still,4);
                    }
                }
#endif
            }
        }
    }
}
} // namespace fixed
} // namespace zr::adaptive
