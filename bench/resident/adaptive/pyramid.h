// 32-pixel blocks, with up to 192 pixels of horizontal motion between
// real frames. Both levels use the same convention: displacement A -> B.
#pragma once
#include "../engine.h"

namespace zr::adaptive {
constexpr int ew=W/8, eh=H/8, ex=20, ey=8;
constexpr int choices=(2*ex+1)*(2*ey+1);
static_assert(choices<=1024);
using Field=Move[ny][nx];

struct alignas(128) Eighth {
    // Each row is addressable by two unaligned 128-byte vectors even at
    // the extremes of the search. Fill the unused part by replicating.
    uint8_t y[eh][512];
    const uint8_t* row(int j) const { return y[bound(j,eh-1)]+128; }
    void reduce(const Grid& q,int j) {
        const uint8_t* a=q.row(2*j);
        const uint8_t* b=q.row(2*j+1);
        uint8_t* d=y[j]+128;
#ifdef __hexagon__
        for(int x=0;x<ew;x+=128) {
            V u=mean(load(a+2*x),load(b+2*x));
            V v=mean(load(a+2*x+128),load(b+2*x+128));
            u=mean(u,Q6_V_vror_VR(u,1));
            v=mean(v,Q6_V_vror_VR(v,1));
            *reinterpret_cast<V*>(d+x)=Q6_Vb_vpacke_VhVh(v,u);
        }
#else
        for(int x=0;x<ew;x++)
            d[x]=avg(avg(a[2*x],b[2*x]),avg(a[2*x+1],b[2*x+1]));
#endif
        memset(d-128,d[0],128);
        memset(d+ew,d[ew-1],512-128-ew);
    }
};

inline void shrink8(Job& j,Eighth* levels,int row,bool local=false) {
    prepare(j,2*row);
    prepare(j,2*row+1);
    int a=j.src&1;
    if(j.src==0 || local) levels[a].reduce(j.s->g[a],row);
    int b=(j.src+1)&1;
    levels[b].reduce(j.s->g[b],row);
}

// Match the patch around the real position in BOTH directions. Keeping
// each endpoint fixed for half the cost avoids scoring a pair of unrelated
// flat regions particularly well simply because they agree with each other.
// A checkerboard outside the central 15x9 rectangle. The last two
// vertical steps are limited to 64 pixels of horizontal translation.
constexpr int start(int dy) {
    return (dy<-6 || dy>6 ? -8 : -24)+(dy&1);
}
constexpr int advance(int dx,int dy) {
    return dx+1+((dx<-8 || dx>=7 || dy<-4 || dy>4) && !((dx+dy)&1));
}
#ifdef __hexagon__
// Mode 19 and later test the same sparse set on every row. Each row
// contains at most 33 horizontal offsets. Keep the full rectangular id
// so both the tie break and the output decode stay unchanged.
struct WideSearch {
    static constexpr int extent=24;
    struct Row {
        int count=0;
        struct Trial {int16_t dx;uint16_t key;} trials[33]{};
    };
    Row rows[2*ey+1]{};
    constexpr WideSearch(){
        static_assert(2*extent<128 && (2*extent+1)*(2*ey+1)<=1024);
        static_assert(8+extent+ey<64);
        for(int dy=-ey;dy<=ey;dy++){
            auto& row=rows[dy+ey];
            int end=(dy>6 || dy<-6)?8:extent;
            for(int dx=start(dy);dx<=end;dx=advance(dx,dy)){
                int bias=dx||dy?8+(dx<0?-dx:dx)+(dy<0?-dy:dy):0;
                int id=(dy+ey)*(2*extent+1)+dx+extent;
                row.trials[row.count++]={int16_t(dx),uint16_t((bias<<10)+id)};
            }
        }
    }
};
#endif
template<bool Wide=false>
inline void anchored(const Eighth& a,const Eighth& b,Field& field,int row) {
    constexpr int sx=Wide?24:ex;
    static_assert((2*sx+1)*(2*ey+1)<=1024);
    const int y=row*4;
    for(int x=0;x<ew;x+=128){
        alignas(128) int best[32];
#ifdef __hexagon__
        V low=Q6_V_vsplat_R(0x7fffffff);
        V left[4],right[4];
#pragma clang loop unroll(full)
        for(int j=0;j<4;j++){
            left[j]=load(a.row(y+j)+x);
            right[j]=load(b.row(y+j)+x);
        }
#else
        for(int& v:best) v=0x7fffffff;
#endif
#ifdef __hexagon__
        if constexpr(Wide){
            static_assert(sx==WideSearch::extent);
            // Two 128-byte loads cover every shift in the row. The
            // right end of the second load fits the eighth-grid padding.
            // An opposite alignment consumes the same positive shift.
            // Never encode an endpoint as a zero or width shift.
            constexpr int origin=sx+1;
            static_assert(128+128*((ew-1)/128)-origin+256<=sizeof(Eighth::y[0]));
            static_assert(128+128*((ew-1)/128)+origin+128<=sizeof(Eighth::y[0]));
            static_assert(2*sx+1<128);
            static constexpr WideSearch search{};
            for(int dy=-ey;dy<=ey;dy++){
                V p[4],q[4],r[4],s[4];
#pragma clang loop unroll(full)
                for(int j=0;j<4;j++){
                    auto u=b.row(y+j+dy)+x-origin;
                    auto v=a.row(y+j-dy)+x+origin-128;
                    p[j]=load(u);q[j]=load(u+128);
                    r[j]=load(v);s[j]=load(v+128);
                }
                const auto& list=search.rows[dy+ey];
                for(int k=0;k<list.count;k++){
                    int dx=list.trials[k].dx;
                    int key=list.trials[k].key;
                    auto accumulate=[](V acc,V a,V b){
                        return Q6_Vuw_vrmpyacc_VuwVubRub(acc,Q6_Vub_vabsdiff_VubVub(a,b),0x01010101);
                    };
                    V forward{},backward{};
#pragma clang loop unroll(full)
                    for(int j=0;j<4;j++){
                        forward=accumulate(forward,left[j],Q6_V_valign_VVR(q[j],p[j],origin+dx));
                        backward=accumulate(backward,right[j],Q6_V_vlalign_VVR(s[j],r[j],origin+dx));
                    }
                    V cost=add(forward,backward);
                    V value=Q6_Vw_vaslacc_VwVwR(Q6_V_vsplat_R(key),Q6_Vuw_vlsr_VuwR(cost,1),10);
                    low=Q6_Vw_vmin_VwVw(low,value);
                }
            }
        }else
#endif
        for(int dy=-ey;dy<=ey;dy++){
          const int end=Wide && diff(dy,0)>6?8:sx;
          for(int dx=Wide?start(dy):-sx;dx<=end;dx=Wide?advance(dx,dy):dx+1){
            int bias=(dx||dy)?8+diff(dx,0)+diff(dy,0):0;
            int id=(dy+ey)*(2*sx+1)+dx+sx;
            int key=(bias<<10)+id;
#ifdef __hexagon__
            V cost=Q6_V_vzero();
#pragma clang loop unroll(full)
            for(int j=0;j<4;j++){
                cost=add(cost,sad(left[j],load(b.row(y+j+dy)+x+dx)));
                cost=add(cost,sad(right[j],load(a.row(y+j-dy)+x-dx)));
            }
            V value=add(Q6_Vw_vasl_VwR(Q6_Vuw_vlsr_VuwR(cost,1),10),Q6_V_vsplat_R(key));
            low=Q6_Vw_vmin_VwVw(low,value);
#else
            for(int k=0;k<32 && x+4*k<ew;k++){
                int cost=0;
                for(int j=0;j<4;j++){
                    auto u=x+4*k;
                    const auto *l=a.row(y+j)+u, *r=b.row(y+j)+u;
                    const auto *p=b.row(y+j+dy)+u+dx, *q=a.row(y+j-dy)+u-dx;
                    for(int c=0;c<4;c++) cost+=diff(l[c],p[c])+diff(r[c],q[c]);
                }
                int v=((cost>>1)<<10)+key;
                if(v<best[k])best[k]=v;
            }
#endif
          }
        }
#ifdef __hexagon__
        *reinterpret_cast<V*>(best)=low;
#endif
        for(int k=0;k<32 && x+4*k<ew;k++){
            int index=best[k]&1023;
            field[row][x/4+k]={8*(index%(2*sx+1)-sx),8*(index/(2*sx+1)-ey),4*(best[k]>>10)};
        }
    }
}
} // namespace zr::adaptive
