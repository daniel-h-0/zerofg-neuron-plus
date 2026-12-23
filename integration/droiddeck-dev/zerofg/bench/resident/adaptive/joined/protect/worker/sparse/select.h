// Rank persistent-looking detail on the renderer's existing quarter luma.
// No scratch shared across tasks. Local tags prevent history moving between tiles.
#pragma once
#include "../../five.h"
#include "../../../../../engine.h"
namespace sparse {
static_assert(zr::W==1920 && zr::H==1080);
constexpr int rows=16, bands=(zr::H-8)/rows, columns=15;
constexpr int group=8, lanes=4, tasks=lanes*((bands+group-1)/group);
constexpr int tolerance=16, busy=4, crowded=16;
#ifdef ZFG_DETAIL
constexpr int threshold=48, anchor=96, floor_luma=12, variation=6;
#else
constexpr int threshold=20, anchor=threshold;
#endif
struct alignas(128) Slot {
    uint8_t cells[rows][128];
};
struct alignas(128) Zone {
    Slot slot[2];
    int tag[2];
#ifdef ZFG_DETAIL
    uint8_t age[2];
#endif
};
struct Storage {
    Zone zones[tasks];
    uint64_t last;
    bool valid;
};

struct Best {
    int candidates=0;
    int score[2]={threshold-1,threshold-1};
    int key[2]={-1,-1};
    void offer(int s,int x){
        candidates+=s>=anchor;
        if(s<=score[1])return;
        if(s>score[0]){
            score[1]=score[0];key[1]=key[0];
            score[0]=s;key[0]=x;
        }else{
            score[1]=s;key[1]=x;
        }
    }
};
#ifdef __hexagon__
using namespace five;
struct Range {V lo,hi;};
inline Range range(const zr::Grid* g,int y,int x){
    V a=zr::load(g[0].row(y)+x);
    V b=zr::load(g[1].row(y)+x);
    return {min8(a,b),max8(a,b)};
}
inline V strength(Range c,Range a,Range b){
    return max8(sub(c.lo,max8(a.hi,b.hi)),sub(min8(a.lo,b.lo),c.hi));
}
#endif
inline void rank(const zr::Grid* g,int band,int first,Best& best){
    const int top=1+4*band, x=first*32;
#ifdef ZFG_DETAIL
    // Sum stable horizontal contrast over the tile. Vertical stems often
    // have no vertical extremum, and several weak stems can back one another.
#ifdef __hexagon__
    V total=Q6_V_vzero();
    const V t=Q6_V_vsplat_R(0x01010101*tolerance);
    for(int y=top;y<top+4;y++){
        Range c=range(g,y,x);
        V h=strength(c,range(g,y,x-1),range(g,y,x+1));
        V s=sub(h,Q6_V_vsplat_R(0x01010101*floor_luma));
        s=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VubVub(sub(c.hi,c.lo),t),Q6_V_vzero(),s);
        total=Q6_Vw_vadd_VwVw(total,Q6_Vuw_vrmpy_VubRub(s,0x01010101));
    }
    // Extract aligned 32-byte groups only. No contribution from right padding.
    for(int d=4;d<32;d*=2)total=Q6_Vw_vadd_VwVw(total,Q6_V_vror_VR(total,d));
    for(int k=0;k<4 && k+first<columns;k++)
        best.offer(Q6_R_vextract_VR(total,32*k),band*columns+first+k);
#else
    for(int k=0;k<4 && k+first<columns;k++){
        int total=0;
        for(int y=top;y<top+4;y++){
            auto lo=[&](int p){return stroke::low(g[0].row(y)[p],g[1].row(y)[p]);};
            auto hi=[&](int p){return stroke::high(g[0].row(y)[p],g[1].row(y)[p]);};
            for(int i=x+k*32;i<x+k*32+32;i++)if(hi(i)-lo(i)<=tolerance){
                int h=stroke::high(lo(i)-stroke::high(hi(i-1),hi(i+1)),
                                   stroke::low(lo(i-1),lo(i+1))-hi(i));
                total+=stroke::high(0,h-floor_luma);
            }
        }
        best.offer(total,band*columns+first+k);
    }
#endif
#else
#ifdef __hexagon__
    V maximum=Q6_V_vzero();
    Range up=range(g,top-1,x),cur=range(g,top,x);
    for(int y=top;y<top+4;++y){
        Range down=range(g,y+1,x);
        V v=strength(cur,up,down);
        V h=strength(cur,range(g,y,x-1),range(g,y,x+1));
        V s=min8(h,v);
        V t=Q6_V_vsplat_R(0x01010101*tolerance);
        maximum=max8(maximum,Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VubVub(sub(cur.hi,cur.lo),t),Q6_V_vzero(),s));
        up=cur;cur=down;
    }
    // The first byte of each 32-byte group is its maximum. Padded samples
    // after x=479 are never candidates.
    for(int d=1;d<32;d*=2)maximum=max8(maximum,Q6_V_vror_VR(maximum,d));
    for(int k=0;k<4 && k+first<columns;k++)
        best.offer(Q6_R_vextract_VR(maximum,32*k)&255,band*columns+first+k);
#else
    for(int k=0;k<4 && k+first<columns;k++){
        int strongest=0;
        for(int y=top;y<top+4;y++)for(int i=x+k*32;i<x+k*32+32;i++){
            auto lo=[&](int j,int p){return stroke::low(g[0].row(j)[p],g[1].row(j)[p]);};
            auto hi=[&](int j,int p){return stroke::high(g[0].row(j)[p],g[1].row(j)[p]);};
            const int low=lo(y,i),high=hi(y,i);
            if(high-low>tolerance)continue;
            auto axis=[&](int dx,int dy){
                return stroke::high(low-stroke::high(hi(y+dy,i+dx),hi(y-dy,i-dx)),
                                    stroke::low(lo(y+dy,i+dx),lo(y-dy,i-dx))-high);
            };
            strongest=stroke::high(strongest,stroke::low(axis(1,0),axis(0,1)));
        }
        best.offer(strongest,band*columns+first+k);
    }
#endif
#endif
}

#ifdef ZFG_DETAIL
// Count supported pixels and the subset showing modest endpoint variation
// in a single reduction. A fully occupied row wraps to zero in the low
// seven bits with nonzero high bits and must still veto the tile.
inline bool plausible(const int (&count)[rows],int brighter){
    int occupied=0, mass=0, varied=0;
    unsigned shapes=0;
    for(int packed:count)if(packed){
        int n=packed&127;
        if(!n || n>=crowded)return false;
        shapes|=1u<<n;
        ++occupied;
        mass+=n;
        varied+=packed>>7;
    }
    // Dots occupy few rows. Repeating bars have uniform populations.
    // Look for a mix of stable ink and partially covered strokes against
    // a changing background. Refuse both a perfectly invariant pattern
    // and one whose whole surface changes brightness at once. Also
    // reject one-way lighting changes that affect only some strokes.
    return occupied>=6 && __builtin_popcount(shapes)>=3 && mass<5*rows &&
           varied>=4 && 4*varied>=mass && 4*varied<=3*mass &&
           4*brighter>=varied && 4*(varied-brighter)>=varied;
}
#endif

inline void tile(Slot& slot,int key,bool chain,bool ready,const uint8_t* a,const uint8_t* b,uint8_t* m){
    int k=key%columns, top=4+rows*(key/columns);
    int count[rows]={};
#ifdef ZFG_DETAIL
    int brighter=0;
#endif
#ifdef __hexagon__
    // Keep the exact full-pass test. Only the selected 128 samples and
    // three neighboring greens on each side need to be present in a row.
    const auto* srcA=reinterpret_cast<const V*>(a);
    const auto* srcB=reinterpret_cast<const V*>(b);
    auto* dest=reinterpret_cast<V*>(m);
    five::Scratch scratch;
    V mask[rows];
#ifdef ZFG_DETAIL
    V firstHigher[7], positive=Q6_V_vzero();
    const V cutoff=Q6_V_vsplat_R(0x01010101*(variation-1));
#endif
    auto load=[&](int y){
        auto& r=scratch.rows[y%7];
        int at=y*(zr::W/32)+k*4;
        auto* p=srcA+at;
        auto* q=srcB+at;
        V a0=greens(p),b0=greens(q);
        r.lo[k]=min8(a0,b0);r.hi[k]=max8(a0,b0);
#ifdef ZFG_DETAIL
        if(ready)firstHigher[y%7]=Q6_V_vand_QR(Q6_Q_vcmp_gt_VubVub(sub(a0,b0),cutoff),-1);
#endif
        auto side=[&](int delta,int index){
            V u=p[delta],v=q[delta];
            V s=pick(u,u,u,u),t=pick(v,v,v,v);
            r.lo[index]=min8(s,t);r.hi[index]=max8(s,t);
        };
        if(k)side(-1,k-1);
        if(k+1<columns)side(4,k+1);
        auto same=[&](int i){
            V e=sub(Q6_Vub_vabsdiff_VubVub(p[i],q[i]),Q6_V_vsplat_R(0x18181818));
            return Q6_V_vand_QR(Q6_Q_vcmp_eq_VwVw(both(e,Q6_V_vsplat_R(0xffffff)),Q6_V_vzero()),-1);
        };
        r.same[k]=pick(same(0),same(1),same(2),same(3));
    };
    for(int y=top-3;y<top+3;y++)load(y);
    for(int y=top;y<top+rows;y++){
        load(y+3);
        auto& r=scratch.rows[y%7];
        V s=mark(r,scratch.rows[(y-3)%7],scratch.rows[(y+3)%7],k);
        auto* history=reinterpret_cast<V*>(slot.cells[y-top]);
        V prev=chain?*history:Q6_V_vzero();
        *history=either(s,both(Q6_Vw_vasl_VwR(prev,2),Q6_V_vsplat_R(0xfcfcfcfc)));
        if(ready){
            V t=both(prev,Q6_Vub_vlsr_VubR(prev,2));
            V active=both(s,both(t,Q6_Vub_vlsr_VubR(prev,4)));
            mask[y-top]=active;
            V flags=min8(active,Q6_V_vsplat_R(0x01010101));
#ifdef ZFG_DETAIL
            positive=Q6_Vb_vadd_VbVb(positive,both(flags,firstHigher[y%7]));
            auto varied=Q6_Q_vcmp_gt_VubVub(sub(r.hi[k],r.lo[k]),cutoff);
            flags=either(flags,Q6_V_vand_QV(varied,Q6_Vw_vasl_VwR(flags,7)));
#endif
            V sums=Q6_Vuw_vrmpy_VubRub(flags,0x01010101);
            for(int d=4;d<128;d*=2)sums=Q6_Vw_vadd_VwVw(sums,Q6_V_vror_VR(sums,d));
            count[y-top]=Q6_R_vextract_VR(sums,0);
        }
    }
#ifdef ZFG_DETAIL
    if(ready){
        V sums=Q6_Vuw_vrmpy_VubRub(positive,0x01010101);
        for(int d=4;d<128;d*=2)sums=Q6_Vw_vadd_VwVw(sums,Q6_V_vror_VR(sums,d));
        brighter=Q6_R_vextract_VR(sums,0);
    }
#endif
#else
    for(int y=0;y<rows;y++)for(int px=0;px<128;px++){
        int x=k*128+px, d=zr::pitch*(top+y)+4*x;
        int s=(x<4 || x>=zr::W-4)?0:stroke::mark(a+d,b+d,zr::pitch);
        uint8_t& cell=slot.cells[y][px];
        int prev=chain?cell:0;
        cell=uint8_t(s|(prev<<2));
        if(ready && (s&prev&(prev>>2)&(prev>>4))){
            ++count[y];
#ifdef ZFG_DETAIL
            int delta=int(a[d+1])-int(b[d+1]);
            if(delta>=variation || delta<=-variation)count[y]+=128;
            brighter+=delta>=variation;
#endif
        }
    }
#endif
    // Repeated foreground at an integer period can look perfectly still.
    // Reject the entire crowded patch before writing any output. Only real
    // endpoint observations have entered history, even on this path.
    if(!ready)return;
#ifdef ZFG_DETAIL
    if(!plausible(count,brighter))return;
#else
    for(int n:count)if(n>=crowded)return;
#endif
    for(int y=0;y<rows;y++)if(count[y]){
#ifdef __hexagon__
        int i=(top+y)*(zr::W/32)+k*4;
        auto& r=scratch.rows[0];
        V u=greens(srcA+i),v=greens(srcB+i);
        r.lo[k]=min8(u,v);r.hi[k]=max8(u,v);
        paint(srcA+i,srcB+i,dest+i,r,k,mask[y]);
#else
        for(int px=0;px<128;px++){
            int d=zr::pitch*(top+y)+4*(128*k+px);
            int h=slot.cells[y][px];
            int sign=h&(h>>2)&(h>>4)&(h>>6);
            if(stroke::displaced(sign,a[d+1],b[d+1],m[d+1]))
                for(int c=d;c<d+4;c++)m[c]=uint8_t((a[c]+b[c]+1)/2);
        }
#endif
    }
}

inline void zone(Storage& state,const zr::Grid* g,int index,bool chain,
                 const uint8_t* a,const uint8_t* b,uint8_t* m){
    Best best;
    int start=index/lanes*group;
    for(int j=start;j<start+group && j<bands;j++)rank(g,j,4*(index%lanes),best);
    if(!best.candidates || best.candidates>busy)best.key[0]=best.key[1]=-1;
    Zone& z=state.zones[index];
    // Choose the permutation preserving existing keys, including an incoming
    // winner displacing a tile while the runner-up remains in its old slot.
    bool swap=chain && ((best.key[0]>=0 && best.key[0]==z.tag[1]) ||
                       (best.key[1]>=0 && best.key[1]==z.tag[0]));
    for(int k=0;k<2;k++){
        int id=best.key[k^int(swap)];
        if(id>=0){
            bool keep=chain && z.tag[k]==id;
#ifdef ZFG_DETAIL
            // Age occupies existing padding. Never reuse evidence after a gap.
            z.age[k]=keep?stroke::low(4,z.age[k]+1):1;
            bool ready=z.age[k]==4;
#else
            bool ready=keep;
#endif
            tile(z.slot[k],id,keep,ready,a,b,m);
        }
        z.tag[k]=id;
    }
}
} // namespace sparse
