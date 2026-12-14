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

template<int Count,int Width,bool Translucent=false>
#ifdef __hexagon__
__attribute__((noinline))
#endif
inline void restore(const Job& j,const Map<Width>& map,int i0,int y0,unsigned skip=0){
    static_assert(Width%group==0);
    constexpr int ceiling=Translucent?150:close_rgb;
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
                auto close=Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(ceiling),gap);
                V limit=Translucent?add(gap,Q6_V_vsplat_R(46)):
                    add(add(gap,gap),add(gap,Q6_V_vsplat_R(margin-1)));
                for(int k=0;k<Count;k++){
                    V* output=reinterpret_cast<V*>(j.output(k)+at);
                    V v=*output,still=lerp(a,b,phase(j,Count,k));
                    V distance=sad(v,still);
                    if constexpr(Translucent)distance=add(distance,distance);
                    auto far=Q6_Q_vcmp_gt_VwVw(distance,limit);
                    *output=Q6_V_vmux_QVV(Q6_Q_and_QQ(use,Q6_Q_and_QQ(close,far)),still,v);
                }
#else
                for(int i=0;i<32;i++)if(bits&(1<<(i/4))){
                    int p=at+4*i;
                    int gap=0;
                    for(int c=0;c<4;c++)gap+=diff(j.a[p+c],j.b[p+c]);
                    if(gap>=ceiling)continue;
                    for(int k=0;k<Count;k++){
                        auto out=j.output(k)+p;
                        uint8_t still[4];
                        int distance=0;
                        for(int c=0;c<4;c++){
                            still[c]=lerp(j.a[p+c],j.b[p+c],phase(j,Count,k));
                            distance+=diff(still[c],out[c]);
                        }
                        if(distance>=(Translucent?gap/2+24:3*gap+margin))memcpy(out,still,4);
                    }
                }
#endif
            }
        }
    }
}

// A translucent layer can retain a steep edge even when the scene seen
// through it changes. Look for several such edges, since one coincidence
// at a projected source coordinate can otherwise hide good background.
// Use the same four-pixel grid as Map, with a seven-cell centered window.
struct Overlay {
    static constexpr int groups=4,width=nx/groups;
    static_assert(nx%groups==0 && width%group==0);
    static_assert(8*width+7<=128 && edge+qw-8*width-3+128<=stride);
    static constexpr int contrast=38,slack=36,threshold=19;
    Map<width> part[ny][groups];
    uint8_t used[ny][groups];

#ifdef __hexagon__
    static V plus(V a,V b){return Q6_Vub_vadd_VubVub_sat(a,b);}
    static V strong(V a,V b,V p,V q){
        V left=delta(a,p),right=delta(b,q);
        V small=Q6_Vub_vmin_VubVub(left,right);
        V change=Q6_Vub_vmax_VubVub(delta(a,b),delta(p,q));
        auto steep=Q6_Q_vcmp_gt_VubVub(small,Q6_V_vsplat_R((contrast-1)*0x01010101));
        auto stable=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R(contrast*0x01010101),change);
        auto similar=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R((slack+1)*0x01010101),delta(left,right));
        return Q6_V_vmux_QVV(Q6_Q_and_QQ(Q6_Q_and_QQ(steep,stable),similar),
                              Q6_V_vsplat_R(0x01010101),Q6_V_vzero());
    }
    static V evidence(const State& s,int x,int y){
        if(y<0 || y>=qh-1)return Q6_V_vzero();
        V a=load(s.g[0].row(y)+x),b=load(s.g[1].row(y)+x);
        V down=strong(a,b,load(s.g[0].row(y+1)+x),load(s.g[1].row(y+1)+x));
        V scores=plus(strong(a,b,shift(a),shift(b)),down);
        if(x<0)scores=Q6_V_vmux_QVV(Q6_Q_vsetq_R(-x),Q6_V_vzero(),scores);
        if(qw-1-x<128)scores=Q6_V_vmux_QVV(Q6_Q_vsetq_R(qw-1-x),scores,Q6_V_vzero());
        return scores;
    }
#else
    static int evidence(const State& s,int x,int y){
        if(x<0 || x>=qw-1 || y<0 || y>=qh-1)return 0;
        auto& a=s.g[0];auto& b=s.g[1];
        int f=a.row(y)[x],g=b.row(y)[x];
        if(diff(f,g)>=contrast)return 0;
        auto strong=[&](int p,int q){
            int l=diff(f,p),r=diff(g,q);
            // Similar gradients cannot have opposite signs when both
            // endpoints change by less than the minimum contrast.
            return low(l,r)>=contrast && diff(p,q)<contrast && diff(l,r)<=slack;
        };
        return strong(a.row(y)[x+1],b.row(y)[x+1])+strong(a.row(y+1)[x],b.row(y+1)[x]);
    }
#endif
    void fill(const State& s,int index,int threshold_cells){
        int r=index/groups,col=index%groups;
        int rows=low(8,qh-r*8),x=col*width*8-3,y=r*8-3;
        auto& dst=part[r][col];
#ifdef __hexagon__
        V ring[7],sum=Q6_V_vzero(),packed=sum;
        for(int k=0;k<rows+6;k++){
            // Subtract only a line still present in this column sum.
            // No byte can borrow, and the largest window sum is 98.
            if(k>=7)sum=Q6_Vw_vsub_VwVw(sum,ring[k%7]);
            ring[k%7]=evidence(s,x,y+k);
            sum=plus(sum,ring[k%7]);
            if(k<6)continue;
            V pair=plus(sum,shift(sum));
            V four=plus(pair,Q6_V_valign_VVR(pair,pair,2));
            V three=plus(pair,Q6_V_valign_VVR(sum,sum,2));
            V energy=plus(four,Q6_V_valign_VVR(three,three,4));
            auto take=Q6_Q_vcmp_gt_VubVub(energy,Q6_V_vsplat_R((threshold-1)*0x01010101));
            auto flags=Q6_V_vmux_QVV(take,Q6_V_vsplat_R(0x01010101),Q6_V_vzero());
            V nibble=Q6_Vuw_vrmpy_VubRub(flags,0x08040201);
            packed=Q6_V_vor_VV(packed,Q6_Vw_vasl_VwR(nibble,4*(k-6)));
        }
        memcpy(dst.value,&packed,sizeof(packed));
#else
        constexpr int span=width*8;
        int columns[span+6]{};
        memset(dst.value,0,sizeof(dst.value));
        for(int k=0;k<rows+6;k++){
            int energy=0;
            for(int u=0;u<span+6;u++){
                if(k>=7)columns[u]-=evidence(s,x+u,y+k-7);
                columns[u]+=evidence(s,x+u,y+k);
                energy+=columns[u];
                if(u>=7)energy-=columns[u-7];
                if(k>=6 && u>=6 && energy>=threshold)
                    dst.value[(u-6)/4]|=1u<<((k-6)*4+(u-6)%4);
            }
        }
#endif
        int any=0,supported=0;
        for(int i=0;i<2*width;i++){
            auto& cells=dst.value[i];
            if(!cells)continue;
            int n=__builtin_popcount(cells);
            if(n<threshold_cells){cells=0;continue;}
            any=1;supported+=n>=16;
        }
        used[r][col]=any+supported;
    }
    struct Build {
        Overlay& mask;
        const State& state;
        int threshold_cells;
        static void task(void* ctx,int k,int){
            auto& w=*static_cast<Build*>(ctx);
            w.mask.fill(w.state,k,w.threshold_cells);
        }
    };
    bool empty(int minimum)const{
        int total=0;
        for(auto& row:used)for(int value:row){
            if(!value)continue;
            total+=value-1;
            if(total>=minimum)return false;
        }
        return true;
    }
    bool includes(int x,int y)const{
        if(unsigned(x)>=W || unsigned(y)>=H)return false;
        int i=x/(32*width),word=(x/16)%(2*width);
        return (part[y/32][i].value[word]>>((y&28)+((x>>2)&3)))&1;
    }
    template<int Count>
    void paint(const Job& j,int i0,int row)const{
        int c=i0/width;
        if(used[row][c])restore<Count,width,true>(j,part[row][c],i0,row*32-j.first_row);
    }
    void paint(const Job& j,int count,int k)const{
        int i0=k%(nx/group)*group,row=k/(nx/group);
        if(count==1)paint<1>(j,i0,row);
        else if(count==2)paint<2>(j,i0,row);
        else paint<3>(j,i0,row);
    }
};
} // namespace fixed
} // namespace zr::adaptive
