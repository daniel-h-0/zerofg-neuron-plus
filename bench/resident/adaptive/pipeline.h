#pragma once
#include "warp.h"
#include "change.h"
#include "overlap.h"
#include "stagger.h"
#include "sheets.h"
#include "envelope.h"
#include "view.h"
#include "project.h"
#include "scroll.h"
#include "meridian.h"
#include "compass.h"
#include "translation.h"
#include "hud_memory.h"
#ifdef __hexagon__
#include <hexagon_circ_brev_intrinsics.h>
#endif

namespace zr::adaptive {
inline int camera_cost(Partial d){
#ifdef __hexagon__
    return Coats::total(d);
#else
    return d;
#endif
}
// Check ambiguous endpoint matches once more on the midpoint taps.
// Recompute the ordinary endpoint cost of an accepted move so the
// confidence and cut checks retain the same units.
inline void View::propose(Job& j,int row,int begin,int end,const Move* centers) const{
    if(!valid || !guide)return;
    int y=row*32;
    const Rays rays(model);
    for(int i=begin;i<end;i++){
        int x=i*32;
        auto& old=j.s->fine[row][i];
        Move m=centers?centers[i]:rounded(rays,x+16,y+16);
        if(diff(m.x,0)>167||diff(m.y,0)>71||!distance(m,old))continue;
        int a=camera_cost(middle_taps(j,x,y,m))+regularizer(m.x,m.y);
        int b=camera_cost(middle_taps(j,x,y,old))+regularizer(old.x,old.y);
        if(a+512<b){
            m.cost=camera_cost(stripes<4>(j,x,y,m.x,m.y))+regularizer(m.x,m.y);
            old=m;
        }
    }
}

// A center can repeat while an object crosses it between exposures.
// Use one corroborated displacement for this correction. Never release
// a display mark merely because a different point has a plausible color.
struct Passage {
    // Capture only the real pair's original timing. A split render
    // inherits this decision and still uses the original phase.
    static bool enabled(const Job& j,unsigned elapsed){
        return j.mode==70 && !j.schedule.d && !j.schedule.partial &&
               elapsed>0 && elapsed<=33333334u;
    }
    // A lower-cost gate. Four luma-grid sites are available before the RGBA fetches.
    static bool evidence(const Job& j, int x0, int y0, int ax, int ay, int bx, int by) {
        const auto& a = j.s->g[j.src & 1];
        const auto& b = j.s->g[(j.src+1) & 1];
        int dx = (ax+2)>>2, dy = (ay+2)>>2, ex = (bx+2)>>2, ey = (by+2)>>2;
        for (int i : {1,5}) for (int k : {1,5}) {
            int x=x0/4+i, y=y0/4+k;
            int u=a.row(y)[x], v=b.row(y)[x];
            if (diff(u,v) > 8) continue;
            int left=a.row(y+dy)[x+dx], right=b.row(y+ey)[x+ex];
            int later=b.row(y+dy)[x+dx], earlier=a.row(y+ey)[x+ex];
            int rise=low(low(left,right)-high(u,v),low(left-later,right-earlier));
            int fall=low(low(u,v)-high(left,right),low(later-left,earlier-right));
            if (high(rise,fall) >= 12) return true;
        }
        return false;
    }
    static bool clear(const State& s,int x,int y){
        // The union of the nine axial masks is a 5x5 neighborhood
        // without its four corners. Its center is an interior tile.
        unsigned bits=0;
        int first=high(0,x-2);
        for(int k=y-1;k<=y+1;k++){
            uint32_t row;
            memcpy(&row,&s.stroke[k][first],sizeof row);
            bits|=row;
            bits|=s.stroke[k][low(nx-1,x+2)];
        }
        auto center=[&](int k){
            auto p=s.stroke[k]+x;
            return unsigned(p[-1]|p[0]|p[1]);
        };
        if(y>=2)bits|=center(y-2);
        if(y+2<ny)bits|=center(y+2);
        return bits==0;
    }
#ifdef __hexagon__
    static V minimum(V a,V b){return Q6_Vub_vmin_VubVub(a,b);}
    static V maximum(V a,V b){return Q6_Vub_vmax_VubVub(a,b);}
    static V excess(V a,V b){return Q6_Vub_vsub_VubVub_sat(a,b);}
    static V distance(V a,V b){return Q6_Vub_vabsdiff_VubVub(a,b);}
    // Clearing alpha first makes the test a positive signed word.
    static HVX_VectorPred any(V value,int threshold){
        V cap=Q6_V_vsplat_R(int(0xff000000u|unsigned(threshold-1)*0x010101u));
        return Q6_Q_vcmp_gt_VwVw(excess(value,cap),Q6_V_vzero());
    }
    static HVX_VectorPred common(V a,V left,V right,V next,V previous){
        // In one channel both projected taps depart by at least 48,
        // and both changed by at least 32 in the same direction.
        V pad=Q6_V_vsplat_R(0x10101010);
        V brighter=excess(minimum(left,right),a);
        V darker=excess(a,maximum(left,right));
        V rise=minimum(excess(left,next),excess(right,previous));
        V fall=minimum(excess(next,left),excess(previous,right));
        return any(maximum(minimum(excess(brighter,pad),rise),
                           minimum(excess(darker,pad),fall)),32);
    }
#endif
    // Candidate sites are drawn from the untouched image. Require
    // corroboration inside this tile before writing a correction.
    // Local travel stays inside the surrounding nine-tile veto.
    // Seek a partner along the larger motion component. On a tie
    // or a longer projection require a partner along each axis.
    static uint32_t supported(uint32_t row,uint32_t vertical,int mx,int my,bool local){
        uint32_t horizontal=(row<<1)|(row>>1);
        uint32_t cross=horizontal&vertical;
        uint32_t along=mx>my?horizontal:my>mx?vertical:cross;
        return row&(local?along:cross);
    }
    // Work only on rows containing a corrected color or a direct neighbor.
    // The second operation never supplies another vote.
    struct Changes {
        uint32_t active=0,row[32]{};
        void add(int y,uint32_t value){
            if(value){active|=1u<<y;row[y]=value;}
        }
        uint32_t next(int y,int n)const{
            return (row[y]<<1)|(row[y]>>1)|(y?row[y-1]:0u)|(y+1<n?row[y+1]:0u);
        }
    };
    __attribute__((noinline)) static void soften(const uint8_t* a,const uint8_t* b,
                                                  uint8_t* output,int rows,const Changes& change){
        uint32_t selected=change.active;
        uint32_t around=selected|(selected>>1)|(selected<<1);
        if(rows<32)around&=(1u<<rows)-1;
#ifdef __hexagon__
        auto view=[](const uint8_t* p,int y){return *reinterpret_cast<const V*>(p+y*pitch);};
        auto stored=[&](int y){return reinterpret_cast<V*>(output+y*pitch);};
        auto left=[](V p){return Q6_V_vlalign_VVR(p,p,4);};
        auto right=[](V p){return Q6_V_valign_VVR(p,p,4);};
        auto fixed=[](V x,V y,V z){
            return Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(x,y),Q6_Q_vcmp_eq_VwVw(x,z));
        };
        V zero=Q6_V_vzero(),ones=Q6_V_vsplat_R(-1),margin=Q6_V_vsplat_R(0x1f1f1f1f);
        auto rgb=Q6_Q_vcmp_eq_VbVb(Q6_V_vsplat_R(int(0xff000000u)),zero);
        V pending=zero;
        int last=-1;
        // Limit a correction beside a nearby color already in motion.
        // Defer a row so both directions observe the same initial proposal.
        for(uint32_t ys=selected;ys;ys&=ys-1){
            int y=__builtin_ctz(ys);
            V x=view(a,y),z=view(b,y),fresh=*stored(y);
            V lo=ones,hi=zero;
            auto include=[&](V p,V q,V old){
                auto skip=Q6_Q_or_QQ(fixed(p,q,old),any(distance(x,old),32));
                lo=minimum(lo,Q6_V_vmux_QVV(skip,ones,old));
                hi=maximum(hi,Q6_V_vmux_QVV(skip,zero,old));
            };
            if(y)include(view(a,y-1),view(b,y-1),*stored(y-1));
            if(y+1<rows)include(view(a,y+1),view(b,y+1),*stored(y+1));
            auto first=[&](V p){return Q6_V_vmux_QVV(Q6_Q_vsetq_R(4),p,left(p));};
            auto final=[&](V p){return Q6_V_vmux_QVV(Q6_Q_vsetq_R(124),right(p),p);};
            include(first(x),first(z),first(fresh));
            include(final(x),final(z),final(fresh));
            V upper=maximum(x,minimum(fresh,Q6_Vub_vadd_VubVub_sat(lo,margin)));
            V lower=minimum(x,maximum(fresh,excess(hi,margin)));
            V result=excess(upper,excess(x,lower));
            if(last>=0)*stored(last)=pending;
            pending=Q6_V_vmux_QVV(Q6_Q_and_QQ(rgb,Foreground::mask_pred(change.row[y])),result,fresh);
            last=y;
        }
        if(last>=0)*stored(last)=pending;
        for(uint32_t ys=around;ys;ys&=ys-1){
            int y=__builtin_ctz(ys);
            uint32_t receive=change.next(y,rows)&~change.row[y];
            if(!receive)continue;
            V here=*stored(y),lo=ones,hi=zero;
            auto join=[&](uint32_t bits,V peer){
                auto mask=Foreground::mask_pred(bits);
                lo=minimum(lo,Q6_V_vmux_QVV(mask,peer,ones));
                hi=maximum(hi,Q6_V_vmux_QVV(mask,peer,zero));
            };
            if(y)join(change.row[y-1],*stored(y-1));
            if(y+1<rows)join(change.row[y+1],*stored(y+1));
            join(change.row[y]<<1,left(here));
            join(change.row[y]>>1,right(here));
            V rise=excess(excess(hi,here),margin);
            V fall=excess(excess(here,lo),margin);
            V up=minimum(margin,excess(rise,fall));
            V down=minimum(margin,excess(fall,rise));
            V value=excess(Q6_Vub_vadd_VubVub_sat(here,up),down);
            auto held=fixed(view(a,y),view(b,y),here);
            auto mask=Q6_Q_and_QQ(rgb,Q6_Q_and_QQ(held,Foreground::mask_pred(receive)));
            *stored(y)=Q6_V_vmux_QVV(mask,value,here);
        }
#else
        // Both scalar stages gather from cardinal neighbors within this tile.
        uint8_t pending[2][128];
        int last=-1;
        for(uint32_t ys=selected;ys;ys&=ys-1){
            int y=__builtin_ctz(ys);
            auto original=output+y*pitch;
            auto saved=pending[y&1];
            if(last>=0&&last+1<y){memcpy(output+last*pitch,pending[last&1],128);last=-1;}
            memcpy(saved,original,128);
            for(uint32_t bits=change.row[y];bits;bits&=bits-1){
                int i=__builtin_ctz(bits),at=y*pitch+4*i;
                int lower[3]={0,0,0},upper[3]={255,255,255};
                auto include=[&](int other){
                    auto peer=output+other;
                    if(!memcmp(a+other,b+other,4)&&!memcmp(a+other,peer,4))return;
                    for(int c=0;c<3;c++)if(diff(peer[c],a[at+c])>=32)return;
                    for(int c=0;c<3;c++){
                        lower[c]=high(lower[c],peer[c]-31);
                        upper[c]=low(upper[c],peer[c]+31);
                    }
                };
                if(i)include(at-4);
                if(i<31)include(at+4);
                if(y)include(at-pitch);
                if(y+1<rows)include(at+pitch);
                for(int c=0;c<3;c++){
                    int before=a[at+c],after=output[at+c];
                    saved[4*i+c]=uint8_t(after>before?high(before,low(after,upper[c])):
                                                     low(before,high(after,lower[c])));
                }
            }
            if(last>=0)memcpy(output+last*pitch,pending[last&1],128);
            last=y;
        }
        if(last>=0)memcpy(output+last*pitch,pending[last&1],128);
        for(uint32_t ys=around;ys;ys&=ys-1){
            int y=__builtin_ctz(ys);
            for(uint32_t bits=change.next(y,rows)&~change.row[y];bits;bits&=bits-1){
                int i=__builtin_ctz(bits),at=y*pitch+4*i;
                if(memcmp(output+at,a+at,4)||memcmp(output+at,b+at,4))continue;
                for(int c=0;c<3;c++){
                    int here=output[at+c],rise=0,fall=0;
                    auto join=[&](int h,int k){
                        if(!(change.row[h]&(1u<<k)))return;
                        int d=output[h*pitch+4*k+c]-here;
                        rise=high(rise,d-31);fall=high(fall,-d-31);
                    };
                    if(i)join(y,i-1);
                    if(i<31)join(y,i+1);
                    if(y)join(y-1,i);
                    if(y+1<rows)join(y+1,i);
                    output[at+c]=uint8_t(here+low(31,high(-31,rise-fall)));
                }
            }
        }
#endif
    }
    __attribute__((noinline)) static void strip(const uint8_t* a,const uint8_t* b,uint8_t* output,
                      int rows,int u,int v,int t,int mx,int my,bool local){
        Changes change{};
#ifdef __hexagon__
        V pending=Q6_V_vzero();
        uint32_t previous=0,prior=0;
        auto flush=[&](int y,uint32_t below){
            if(!previous)return;
            uint32_t bits=supported(previous,prior|below,mx,my,local);
            if(bits){
                auto rgb=Q6_Q_vcmp_eq_VbVb(Q6_V_vsplat_R(int(0xff000000u)),Q6_V_vzero());
                auto* target=reinterpret_cast<V*>(output+y*pitch);
                V original=*target;
                // A boundary lane has no neighbor across this independent tile.
                V pad=Q6_V_vsplat_R(0x1c1c1c1c);
                V soft=maximum(excess(original,pad),minimum(pending,Q6_Vub_vadd_VubVub_sat(original,pad)));
                auto border=Foreground::mask_pred(0x80000001u);
                V value=(!y||y+1==rows)?soft:Q6_V_vmux_QVV(border,soft,pending);
                uint32_t changed=bits&Coats::pack(any(distance(original,value),1));
                change.add(y,changed);
                Q6_vmaskedstoreq_QAV(Q6_Q_and_QQ(rgb,Foreground::mask_pred(bits)),target,value);
            }
        };
        // Bit y in lane x identifies an untouched RGBA hold at (x,y).
        // Reduce the occupied rows once per tile. No correction has
        // been written yet, including the two vertical neighbors.
        V possible=Q6_V_vzero();
        for(int y=0;y<rows;y++){
            int index=pitch*y;
            V center=*reinterpret_cast<const V*>(a+index);
            V other=*reinterpret_cast<const V*>(b+index);
            auto* dst=reinterpret_cast<V*>(output+index);
            V current=*dst;
            auto held=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(center,other),Q6_Q_vcmp_eq_VwVw(current,center));
            possible=Q6_V_vandor_VQR(possible,held,int(1u<<y));
        }
        for(int d=64;d>=4;d/=2)possible=Q6_V_vor_VV(possible,Q6_V_vror_VR(possible,d));
        uint32_t active=uint32_t(Q6_R_vextract_VR(possible,0));
        if(!active)return;
        int last=-1;
        for(uint32_t chosen=active;chosen;chosen&=chosen-1){
            int y=__builtin_ctz(chosen);
            // A gap closes the previous run with no support below it.
            // Consecutive rows wait until both have read the original.
            if(last+1<y && previous){
                flush(last,0);
                previous=0;
            }
            int index=pitch*y;
            V center=*reinterpret_cast<const V*>(a+index);
            V other=*reinterpret_cast<const V*>(b+index);
            auto* dst=reinterpret_cast<V*>(output+index);
            V current=*dst;
            auto held=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(center,other),Q6_Q_vcmp_eq_VwVw(current,center));
            V left=load(a+index+u),right=load(b+index+v);
            V mirror_left=load(b+index+u),mirror_right=load(a+index+v);
            auto fit=Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(17),sad(left,right));
            auto consistent=common(center,left,right,mirror_left,mirror_right);
            auto permit=Q6_Q_and_QQ(held,Q6_Q_and_QQ(fit,consistent));
            V color=lerp(left,right,t);
            // Existing output must support the new color at a neighbor.
            // Within a task read the original row, never a previous correction.
            V previous_row=y?dst[-W/32]:current;
            V following_row=y+1<rows?dst[W/32]:current;
            V leftward=Q6_V_vmux_QVV(Q6_Q_vsetq_R(4),current,Q6_V_vlalign_VVR(current,current,4));
            V rightward=Q6_V_vmux_QVV(Q6_Q_vsetq_R(124),Q6_V_valign_VVR(current,current,4),current);
            auto distant=[&](V peer){return any(distance(color,peer),25);};
            auto isolated=Q6_Q_and_QQ(Q6_Q_and_QQ(distant(previous_row),distant(following_row)),
                                     Q6_Q_and_QQ(distant(leftward),distant(rightward)));
            permit=Q6_Q_and_QQn(permit,isolated);
            // Hold one row so both neighbor decisions see original colors.
            uint32_t bits=0;
            if(Coats::pack(permit)){
                auto contrast=[&](int offset){
                    return maximum(distance(center,load(a+index+offset)),distance(center,load(b+index+offset)));
                };
                auto cross=[&](int r){
                    V horizontal=maximum(contrast(-4*r),contrast(4*r));
                    V vertical=maximum(contrast(-pitch*r),contrast(pitch*r));
                    return maximum(horizontal,vertical);
                };
                auto reject=any(maximum(maximum(cross(1),cross(2)),maximum(cross(4),cross(8))),24);
                bits=Coats::pack(Q6_Q_and_QQn(permit,reject));
            }
            if(previous)flush(last,bits);
            last=y;
            prior=previous;previous=bits;
            // Defer the RGB limit until some lane can use it. Weak
            // proposals still participate in the original support vote.
            if(bits){
                V amplitude=distance(color,center);
                auto valid=Q6_Q_and_QQn(any(amplitude,64),any(amplitude,160));
                auto all=[&](V a,V b){
                    auto positive=Q6_Q_vcmp_gt_VubVub(a,b);
                    V missing=Q6_V_vmux_QVV(positive,Q6_V_vzero(),Q6_V_vsplat_R(0x00010101));
                    return Q6_Q_vcmp_eq_VwVw(missing,Q6_V_vzero());
                };
                auto same=Q6_Q_or_QQ(all(color,center),all(center,color));
                auto clear=Q6_Q_or_QQ(same,any(amplitude,96));
                V bound=Q6_V_vmux_QVV(clear,Q6_V_vsplat_R(0x3c3c3c3c),Q6_V_vsplat_R(0x10101010));
                V floor=excess(center,bound),ceiling=Q6_Vub_vadd_VubVub_sat(center,bound);
                pending=Q6_V_vmux_QVV(valid,minimum(maximum(mean(color,center),floor),ceiling),center);
            }
        }
        if(previous)flush(last,0);
#else
        uint8_t colors[2][128];
        uint32_t previous=0,prior=0;
        auto flush=[&](int y,uint32_t below){
            uint32_t bits=supported(previous,prior|below,mx,my,local);
            for(;bits;bits&=bits-1){
                int at=4*__builtin_ctz(bits);
                auto target=output+y*pitch+at;
                bool edge=!y||y+1==rows||!at||at==124;
                bool touched=false;
                for(int c=0;c<3;c++){
                    int original=target[c],value=colors[y&1][at+c];
                    if(edge)value=low(original+28,high(original-28,value));
                    touched|=value!=original;
                    target[c]=uint8_t(value);
                }
                if(touched){
                    change.row[y]|=1u<<(at/4);
                    change.active|=1u<<y;
                }
            }
        };
        for(int y=0;y<rows;y++){
          uint32_t bits=0;
          for(int i=0;i<32;i++){
            int index=y*pitch+4*i;
            const auto l=a+index,r=b+index;
            if(memcmp(l,r,4)||memcmp(l,output+index,4))continue;
            int cost=0;
            for(int c=0;c<4;c++)cost+=diff(l[u+c],r[v+c]);
            if(cost>16)continue;
            bool match=false;
            for(int c=0;c<3;c++){
                int p=l[u+c],q=r[v+c],z=l[c];
                match|=(low(p,q)-z>=48 && p-r[u+c]>=32 && q-l[v+c]>=32) ||
                       (z-high(p,q)>=48 && r[u+c]-p>=32 && l[v+c]-q>=32);
            }
            if(!match)continue;
            bool detail=false;
            for(int radius:{1,2,4,8})for(int direction:{-4,4,-pitch,pitch})
                for(int c=0;c<3;c++)
                    detail|=diff(l[c],l[c+radius*direction])>=24 || diff(l[c],r[c+radius*direction])>=24;
            if(detail)continue;
            int color[3];
            for(int c=0;c<3;c++)color[c]=lerp(l[u+c],r[v+c],t);
            auto agrees=[&](const uint8_t* q){
                for(int c=0;c<3;c++)if(diff(color[c],q[c])>24)return false;
                return true;
            };
            const uint8_t* now=output+index;
            bool adjacent=(i&&agrees(now-4)) || (i<31&&agrees(now+4)) ||
                           (y&&agrees(now-pitch)) ||
                           (y+1<rows&&agrees(output+index+pitch));
            if(adjacent){
                bits|=1u<<i;
                int amplitude=0,above=0,below=0;
                for(int c=0;c<3;c++){
                    amplitude=high(amplitude,diff(l[c],color[c]));
                    above+=color[c]>l[c];
                    below+=color[c]<l[c];
                }
                int bound=(above==3||below==3||amplitude>=96)?60:16;
                if(amplitude<64||amplitude>=160)bound=0;
                for(int c=0;c<3;c++){
                    int q=avg(l[c],color[c]);
                    colors[y&1][4*i+c]=uint8_t(high(l[c]-bound,low(l[c]+bound,q)));
                }
            }
          }
          if(y)flush(y-1,bits);
          prior=previous;previous=bits;
        }
        flush(rows-1,0);
#endif
        if(change.active)soften(a,b,output,rows,change);
    }
    // Keep the nonzero vote intact. A matching opaque center may move
    // only if the old result is also identical and a nearby real changes.
    // Run after the held-color repair. Read only this destination pixel,
    // using the immutable real frames for all neighbors and both donors.
    __attribute__((noinline)) static void travel(const uint8_t* a,const uint8_t* b,
                                                 uint8_t* output,int rows,int u,int v,int t){
#ifdef __hexagon__
        // Bit y of each word records the entire center test for that
        // lane. Reduce occupied rows once and recover the original vote
        // from the bits. Each lane is used only at its original position.
        V votes=Q6_V_vzero();
#endif
        for(int y=0;y<rows;y++){
            const auto* l=a+y*pitch;
            const auto* r=b+y*pitch;
            auto* out=output+y*pitch;
#ifdef __hexagon__
            V left=*reinterpret_cast<const V*>(l),right=*reinterpret_cast<const V*>(r);
            auto* dst=reinterpret_cast<V*>(out);
            V old=*dst;
            V raw=distance(left,right);
            // At a step of at most 16 the two intervals of radius 16
            // overlap. Their union is the allowed center bracket plus
            // 16 on each side. Apply the nearest-endpoint test per byte.
            V near=minimum(distance(left,old),distance(right,old));
            auto repeated=Q6_Q_vcmp_eq_VwVw(left,right);
            auto altered=Q6_Q_and_QQn(repeated,Q6_Q_vcmp_eq_VwVw(old,left));
            auto reject=Q6_Q_or_QQ(altered,any(maximum(raw,near),17));
            V p=load(l+u),q=load(r+v);
            // Both projected samples must stand apart from the two real
            // center colors and the current result in one shared channel.
            V rise=excess(minimum(p,q),maximum(maximum(left,right),old));
            V fall=excess(minimum(minimum(left,right),old),maximum(p,q));
            auto permit=Q6_Q_and_QQn(any(maximum(rise,fall),8),reject);
            votes=Q6_V_vandor_VQR(votes,permit,int(1u<<y));
        }
        V possible=votes;
        for(int d=64;d>=4;d/=2)possible=Q6_V_vor_VV(possible,Q6_V_vror_VR(possible,d));
        uint32_t active=uint32_t(Q6_R_vextract_VR(possible,0));
        for(;active;active&=active-1){
            int y=__builtin_ctz(active);
            V mask=Q6_V_vsplat_R(int(1u<<y));
            V reject=Q6_V_vxor_VV(Q6_V_vand_VV(votes,mask),mask);
            const auto* l=a+y*pitch;
            const auto* r=b+y*pitch;
            V left=*reinterpret_cast<const V*>(l),right=*reinterpret_cast<const V*>(r);
            auto* dst=reinterpret_cast<V*>(output+y*pitch);
            V old=*dst;
            V raw=distance(left,right);
            V alpha=Q6_V_vsplat_R(int(0xff000000u));
            V p=load(l+u),q=load(r+v);
            // A nearly uniform projection may come from a stationary
            // patch. Check both sample locations at the opposite time.
            V next=load(r+u),previous=load(l+v);
            auto moved=Q6_Q_and_QQ(any(distance(p,next),16),any(distance(q,previous),16));
            auto update=Q6_Q_or_QQ(moved,any(distance(p,q),24));
            reject=Q6_V_vor_VV(reject,Q6_V_vand_QnV(update,mask));
            // Clamp each contrast test to a nonnegative RGB word.
            // Word min detects two positive witnesses even when the
            // high-contrast channels at the two times differ.
            // At a repeated color require agreement on the motion
            // estimate and on its signed change at both sample sites.
            auto repeated=Q6_Q_vcmp_eq_VwVw(left,right);
            auto fit=Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(17),sad(p,q));
            auto agree=Q6_Q_and_QQ(fit,common(left,p,q,next,previous));
            V detail=Q6_V_vzero(),activity=Q6_V_vzero();
            V threshold=Q6_V_vsplat_R(int(0xff1f1f1fu));
            for(int d:{-4,4,-pitch,pitch}){
                V x=load(l+d),z=load(r+d);
                V a=load(l+2*d),b=load(r+2*d);
                V near=maximum(distance(left,x),distance(right,z));
                V far=maximum(distance(left,a),distance(right,b));
                detail=maximum(detail,maximum(near,far));
                activity=maximum(activity,maximum(distance(x,z),distance(a,b)));
                V close=excess(distance(left,x),threshold);
                V edge=Q6_V_vand_QnV(any(distance(x,z),1),close);
                V other=excess(distance(right,z),threshold);
                edge=Q6_V_vor_VV(edge,Q6_Vw_vmin_VwVw(close,other));
                V fa=excess(distance(left,a),threshold);
                V fb=excess(distance(right,b),threshold);
                V wide=Q6_Vw_vmin_VwVw(fa,fb);
                reject=Q6_V_vor_VV(reject,Q6_V_vor_VV(edge,wide));
            }
            // Replicate the largest byte in each RGBA word. Permitted
            // centers have two opaque alpha bytes, hence zero alpha delta.
            V level=maximum(raw,Q6_V_vdelta_VV(raw,Q6_V_vsplat_R(0x01010101)));
            level=maximum(level,Q6_V_vdelta_VV(level,Q6_V_vsplat_R(0x02020202)));
            // A result already outside the real pair has less room
            // to move. Subtract any departure beyond twice its step.
            V prior=maximum(excess(minimum(left,right),old),excess(old,maximum(left,right)));
            prior=maximum(prior,Q6_V_vdelta_VV(prior,Q6_V_vsplat_R(0x01010101)));
            prior=maximum(prior,Q6_V_vdelta_VV(prior,Q6_V_vsplat_R(0x02020202)));
            V twice=Q6_Vub_vadd_VubVub_sat(level,level);
            V room=excess(Q6_V_vsplat_R(0x1c1c1c1c),excess(prior,twice));
            V bound=minimum(Q6_V_vsplat_R(0x1a1a1a1a),
                            Q6_Vub_vadd_VubVub_sat(level,Q6_V_vsplat_R(0x18181818)));
            // Reserve larger steps for channels with two motion
            // samples on the same side of the original result.
            V gap=maximum(excess(minimum(p,q),old),excess(old,maximum(p,q)));
            V support=Q6_Vub_vadd_VubVub_sat(gap,Q6_V_vsplat_R(0x08080808));
            bound=minimum(bound,minimum(room,support));
            auto surface=Q6_Q_and_QQn(any(activity,1),any(detail,24));
            auto release=Q6_Q_and_QQ(agree,surface);
            auto stop=Q6_Q_and_QQn(repeated,release);
            reject=Q6_V_vor_VV(reject,Q6_V_vand_QV(stop,mask));
            V proposed=lerp(p,q,t);
            // Taper from 60 to 28 as the projection leaves the center.
            // A one-code amplitude change cannot jump between the caps.
            V amp=distance(old,Q6_V_vor_VV(proposed,alpha));
            amp=maximum(amp,Q6_V_vdelta_VV(amp,Q6_V_vsplat_R(0x01010101)));
            amp=maximum(amp,Q6_V_vdelta_VV(amp,Q6_V_vsplat_R(0x02020202)));
            V limit=excess(Q6_V_vsplat_R(int(0xb4b4b4b4u)),amp);
            limit=maximum(Q6_V_vsplat_R(0x1c1c1c1c),minimum(Q6_V_vsplat_R(0x3c3c3c3c),limit));
            bound=Q6_V_vmux_QVV(repeated,limit,bound);
            V value=Q6_V_vmux_QVV(repeated,proposed,mean(old,proposed));
            value=maximum(excess(old,bound),minimum(Q6_Vub_vadd_VubVub_sat(old,bound),value));
            // The row filter admits extra words if alpha differs.
            // Require all three current alpha bytes before any store.
            V bits=Q6_V_vand_VV(Q6_V_vand_VV(left,right),old);
            auto opaque=Q6_Q_vcmp_gt_VuwVuw(bits,Q6_V_vsplat_R(int(0xfeffffffu)));
            auto permit=Q6_Q_and_QQ(opaque,Q6_Q_vcmp_eq_VwVw(reject,Q6_V_vzero()));
            *dst=Q6_V_vmux_QVV(permit,Q6_V_vor_VV(value,alpha),old);
#else
            for(int x=0;x<32;x++,l+=4,r+=4,out+=4){
                auto delta=[](const uint8_t* p,const uint8_t* q){
                    return high(diff(p[0],q[0]),high(diff(p[1],q[1]),diff(p[2],q[2])));
                };
                int step=delta(l,r);
                if(step>16||l[3]!=255||r[3]!=255||out[3]!=255)continue;
                if(!step){
                    if(delta(l,out))continue;
                    const auto* p=l+u;
                    const auto* q=r+v;
                    bool supported=false;
                    int cost=diff(p[3],q[3]),amplitude=0,color[3];
                    for(int c=0;c<3;c++){
                        int a=p[c],b=q[c],z=l[c];
                        cost+=diff(a,b);
                        supported|=(low(a,b)-z>=48&&a-r[u+c]>=32&&b-l[v+c]>=32) ||
                                   (z-high(a,b)>=48&&r[u+c]-a>=32&&l[v+c]-b>=32);
                        color[c]=lerp(a,b,t);
                        amplitude=high(amplitude,diff(color[c],z));
                    }
                    if(cost>16||!supported)continue;
                    bool active=false,edge=false;
                    for(int d:{-4,4,-pitch,pitch})for(int offset:{d,2*d}){
                        active|=delta(l+offset,r+offset)>0;
                        edge|=high(delta(l,l+offset),delta(r,r+offset))>=24;
                    }
                    if(!active||edge)continue;
                    int cap=high(28,low(60,180-amplitude));
                    for(int c=0;c<3;c++)
                        out[c]=uint8_t(high(l[c]-cap,low(l[c]+cap,color[c])));
                    continue;
                }
                auto gap=[&](const uint8_t* p,const uint8_t* q){
                    int peak=0;
                    for(int c=0;c<3;c++){
                        int z=out[c];
                        peak=high(peak,high(z-high(p[c],q[c]),low(p[c],q[c])-z));
                    }
                    return peak;
                };
                int departure=gap(l,r);
                if(departure>16)continue;
                const auto* p=l+u;
                const auto* q=r+v;
                bool apart=false;
                for(int c=0;c<3;c++){
                    int top=high(out[c],high(l[c],r[c])),bottom=low(out[c],low(l[c],r[c]));
                    apart|=low(p[c],q[c])-top>=8 || bottom-high(p[c],q[c])>=8;
                }
                if(!apart)continue;
                if(delta(p,q)<24 && low(delta(p,r+u),delta(q,l+v))<16)continue;
                bool avoid=false;
                for(int d:{-4,4,-pitch,pitch}){
                    if(delta(l,l+d)>=32&&(!delta(l+d,r+d)||delta(r,r+d)>=32))avoid=true;
                    if(low(delta(l,l+2*d),delta(r,r+2*d))>=32)avoid=true;
                }
                if(avoid)continue;
                int room=low(low(24+step,26),28+2*step-departure);
                for(int c=0;c<3;c++){
                    int z=out[c],x=p[c],y=q[c];
                    int support=high(0,high(low(x,y)-z,z-high(x,y)));
                    int bound=low(room,8+support);
                    out[c]=uint8_t(high(z-bound,low(z+bound,avg(z,lerp(x,y,t)))));
                }
            }
#endif
        }
    }
    __attribute__((noinline)) static void apply(const Job& j,const Job* source,const Plans& plans,int count,
                      int k,unsigned skip,int window){
        if(j.mode!=70 || j.cut)return;
        int y=k/(nx/group),start=32*y,stop=low(start+32,H);
        if(start<8 || stop>H-8)return;
        int first=group*(k%(nx/group));
        for(int i=first;i<first+group;i++){
            if(!i || i+1==nx || (skip&(1u<<(i-first))))continue;
            const Plan& p=plans.p[y][i];
            auto m=p.main;
            if(p.bracket || high(diff(m.x,0),diff(m.y,0))<=4)continue;
            bool checked=false;
            int x=32*i;
            for(int slot=0;slot<count;slot++){
                int t=phase(j,count,slot);
                auto s=location<true>(0,t,m);
                // Both endpoints share the same rounding, including
                // exact half pixels. Preserve the original displacement.
                int dx=s.ax+(s.fx==3||s.fx==5),dy=s.ay+(s.fy==3||s.fy==5);
                int ex=dx+m.x,ey=dy+m.y;
                if(x+low(dx,ex)<0 || x+32+high(dx,ex)>W)continue;
                int top=start+low(-8,low(dy,ey)),end=stop+high(8,high(dy,ey));
                if(top<0 || end>H)continue;
                bool pass=evidence(j,x,start,dx,dy,ex,ey);
                if(!checked){
                    if(!clear(*j.s,i,y))break;
                    checked=true;
                }
                bool missing=top<j.first_row || end>j.first_row+window;
                // A band submission always supplies the original unwindowed
                // pair. A full-frame submission already has every row.
                if(!source && j.first_row && missing)continue;
                const auto& read=source && missing?*source:j;
                int index=(start-read.first_row)*pitch+4*x;
                auto dst=j.output(slot)+(start-j.first_row)*pitch+4*x;
                int mx=diff(m.x,0),my=diff(m.y,0);
                int extent=high(high(diff(dx,0),diff(ex,0)),high(diff(dy,0),diff(ey,0)));
                bool local=extent<32;
                if(pass)strip(read.a+index,read.b+index,dst,stop-start,dy*pitch+4*dx,ey*pitch+4*ex,t,mx,my,local);
                travel(read.a+index,read.b+index,dst,stop-start,dy*pitch+4*dx,ey*pitch+4*ex,t);
            }
        }
    }
};

// Reuse the original frame ring and synchronous worker pool. Motion
// and output generation stay on the vector processor.
struct Work {
    Job& job;
    Eighth* levels;
    int count;
    bool local_levels=false;
    Plans* plans=nullptr;
    Pair kind=Pair::Motion;
    bool same[eh]{};
    Sheets sheets{};
    Envelope line{};
    View camera{};
    Scroll scroll{};
    bool projected=false, panel_bounds=false, hud_mem=false;
    const fixed::Overlay* overlay=nullptr;
    const Foreground* fg=nullptr;
    const Foreground* rejected=nullptr;
    Acceleration acceleration{};
    bool passage=false;
    void follow(CameraSequence& seq,unsigned elapsed){
        passage=Passage::enabled(job,elapsed);
        seq.advance(job.src,projected && !job.cut && job.mode>=Schedule::clock_mode,camera,acceleration,elapsed);
    }
    void prepare_row(int j){ shrink8(job,levels,j,local_levels); }
    void prepared(){
        if(job.history){
            job.a=job.history+(job.src&1)*bytes;
            job.b=job.history+((job.src+1)&1)*bytes;
        }
        if(job.mode>=27)kind=inspect_pair(levels[job.src&1],levels[(job.src+1)&1]);
        else kind=Pair::Motion;
        job.cut=false;
        sheets={};
        line.valid=false;
        camera={};
        scroll={};
        projected=false;hud_mem=false;overlay=nullptr;fg=nullptr;rejected=nullptr;acceleration.active=false;
    }
    void compare(int j){
        int at=j*8*pitch;
        same[j]=equal_band(job.a+at,job.b+at);
    }
    void checked(){
        if(kind==Pair::Maybe){
            kind=Pair::Same;
            for(bool row:same)if(!row){kind=Pair::Motion;break;}
        }
        if(!moving()) {
            memset(job.s->coarse,0,sizeof(job.s->coarse));
            memset(job.s->fine,0,sizeof(job.s->fine));
            if(job.src && job.s->hud_next==job.src)job.s->hud_next=job.src+1;
        }
    }
    bool fitted() const {return sheets.active || projected || scroll.active;}
    bool moving() const {return kind==Pair::Motion && !fitted();}
    void search_row(int j){
        auto& a=levels[job.src&1];
        auto& b=levels[(job.src+1)&1];
        if(job.mode>=19)anchored<true>(a,b,job.s->coarse,j);
        else anchored(a,b,job.s->coarse,j);
    }
    void searched(){
        job.cut=job.mode<23 && is_cut(job);
    }
    // A short, continuous fit already supplies a rotation center.
    // Stay below the recenter and wide-lens polish thresholds. A
    // fast roll or a large flick can need an independent second fit.
    static bool centered(const View& v){
        const auto& m=v.model;
        const auto& p=m.p;
        if(!(v.valid && v.continuity && !v.translation && !v.paired && !v.partial &&
               !m.twist && !m.oblique && !m.rim && m.shape==View::Model::General && !Project{v}.strong() &&
               View::absf(p[0])+View::absf(p[1])<W/12 &&
               View::absf(p[2])<=W*.02f && View::absf(p[3])<W*.0125f &&
               View::absf(p[4])+View::absf(p[5])<=W*.08f))return false;
        // In the middle half of the center row the zoom term
        // contributes up to half its coefficient. Vertical translation
        // and the cross-axis term can add another |ty| + |by|/4.
        // Even with a plausible yaw, leave a full pixel of this
        // unexplained motion to the independent center measurement.
        if(View::absf(p[1])+.5f*View::absf(p[2])+.25f*View::absf(p[7])>=1.f)return false;
        // Only use an earlier solve when the existing classifier
        // independently recognizes a perspective yaw. Classify a
        // copy so the rotation still starts at the original fit.
        View::Model axis=m;
        return axis.classify() && axis.shape==View::Model::Perspective;
    }
    static bool same_center(const View& v,const float* original){
        // With a weak, general seed the constrained fit depends only
        // on its eight coefficients and the unmodified source planes.
        return centered(v) && !memcmp(v.model.p,original,sizeof(v.model.p));
    }
    static bool resolved_turn(const View& seed,const View& trial){
        // Preserve the final constrained-fit margins. A new projection
        // without an already consistent camera still needs the overlap
        // test and the full recovery sequence.
        return trial.valid && Project{trial}.consistent() &&
               trial.ratio<seed.ratio*.90f && trial.relative<seed.relative*.99f &&
               (Project{seed}.consistent() || !Project{trial}.strong());
    }
    // A weak rotation can fall just short of displacing an equally
    // weak original fit. When the two models agree on
    // the center and rim within half a quarter-resolution cell, keep
    // the original one. Neither is a whole-frame projection.
    static bool matching_turn(const View& seed,const View& trial){
        if(!trial.valid || !trial.continuity || !trial.model.twist || trial.partial ||
           trial.model.rim || trial.translation || trial.paired ||
           !(seed.relative<.67f && trial.relative<seed.relative*.99f &&
             trial.ratio<.50f && trial.ratio<seed.ratio*.95f &&
             trial.ratio>=seed.ratio*.90f) ||
           Project{seed}.strong() || Project{trial}.strong())return false;
        View::Rays first(seed.model),second(trial.model);
        for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++){
            float x=View::coord(i*(W/2)),y=View::coord(j*(H/2));
            float a,b,c,d;
            first.at(x,y,a,b);
            second.at(x,y,c,d);
            if(!(View::absf(a-c)<2 && View::absf(b-d)<2))return false;
        }
        return true;
    }
    template<class Run>
    int finish_turn(View& v,View& trial,Run run,Bank::Stencil* edges,bool direct=false,
                    bool resolved=false,const float* seed=nullptr){
        int rc=0;
        bool measured=seed!=nullptr;
        if(!rc && !direct && !resolved && job.mode>=63)rc=Bank::settle(job,v,levels,run,edges);
        if(!rc && !direct && job.mode>=65 && v.valid && !v.model.twist){
            // A rejected early proposal can reach this point after
            // every recovery path missed. Do not fit it twice.
            if(!measured || !same_center(v,seed)){
                if(measured)trial=View{};
                rc=Bank::constrain(job,v,trial,levels,run,edges);
            }
            if(!rc && trial.valid && trial.ratio<v.ratio*.90f && trial.relative<v.relative*.99f &&
               (!Project{v}.strong() || Project{trial}.strong())){
                bool take=true;
                if(job.mode>=67 && !Project{v}.strong() && !Project{v}.consistent() &&
                   Project{trial}.strong()){
                    Bank::Overlap check{job,v.model,trial.model,edges && edges->ready?edges->dst:nullptr};
                    rc=run(Bank::Overlap::compare,&check,Bank::jobs);
                    take=!rc && check.better();
                }
                if(take)v=trial;
            }
        }else if(!rc && !direct && job.mode>=64)rc=Project::relax(job,v,run);
        if(!rc && job.mode>=67)rc=Bank::pivot(job,v,levels,run,edges);
        return rc;
    }
    // A large horizontal turn can put the center outside the local field.
    // Measure it directly before using image-wide polynomial proposals.
    static bool broad_motion(const Job& j,bool* direct=nullptr){
        int total=0,poor=0,horizontal=0;
        for(auto& row:j.s->coarse)for(auto v:row){
            total+=v.cost;
            poor+=v.cost>8*64;
            horizontal+=diff(v.x,0)>=96;
        }
        constexpr int n=nx*ny;
        // Require widespread disagreement and an ambiguous span.
        // A field dominated by large horizontal vectors often already
        // yields a strong model in the ordinary search.
        // A direct fixed-axis result does not get an independent
        // free-axis comparison. Require at least a third of the field
        // to agree on the broad span before omitting that check.
        if(direct)*direct=3*horizontal>=n;
        return 8*poor>=7*n && 4*horizontal>=n && 2*horizontal<n && total>12*64*n;
    }
    static bool level_roll(const View& v){
        const auto& m=v.model;
        if(!v.valid || !v.continuity || v.translation || v.partial || v.paired || m.rim ||
           m.shape!=View::Model::General || v.ratio>=.36f || v.relative>=.45f || Project{v}.strong())return false;
        const auto p=m.p;
        return View::absf(p[0])>=W/16 && View::absf(p[1])<W/128 &&
               View::absf(p[3])>=W/96 && p[0]*p[4]>0 &&
               View::absf(p[4])>=W/32 && View::absf(p[5])<W/64;
    }
    struct BroadTurn {
        View raw;
        bool complete=false,accepted=false,suppressed=false;
    };
    struct Strip {
        Turn& t;
        static constexpr int radius=1;
        static void probe(void* ptr,int slot,int){
            auto& t=static_cast<Strip*>(ptr)->t;
            Move a{0,0,1<<28},b=a;
            for(int v=slot-radius;v<=radius;v+=Turn::jobs)t.center(v,a,b);
        }
        bool credible(int reach)const{
            for(int y=-reach;y<=reach;y++){
                const auto& m=t.row[Turn::extra+y];
                if(8*diff(m.x,0)>=W/24 && 2*m.cost<t.still)return true;
            }
            return false;
        }
    };
    template<class Run>
    __attribute__((noinline)) int preview(BroadTurn& turn,Run run,Bank::Stencil* edges){
        // A speculative solve can cost more than it saves on longer
        // intervals. Leave those and split submissions on the regular path.
        bool direct=false;
        if(job.mode<70 || count>2 || job.schedule.partial ||
           !broad_motion(job,&direct) || !Turn::needed(job,turn.raw))return 0;
        Turn t(levels,job.src&1);
        if(!Bank::comparable(t.a,t.b) || (Bank::repeated(*job.s) && Bank::local(job,t.a,t.b)))return 0;
        // On a very curved turn, match the center and fit the motion
        // directly. The fallback uses the same wide center search.
        t.beyond=t.wide_turn=true;
        // A credible fixed-axis guide moves the horizon horizontally
        // without much vertical translation. Check that corridor before
        // scoring the outer rows. A negative result only defers work
        // to the ordinary fit. Do not narrow the regular turn search.

        Strip strip{t};
        int initial=run(Strip::probe,&strip,Turn::jobs);
        if(initial)return initial;
        if(!strip.credible(1)){

            turn.suppressed=true;
            return 0;
        }
        int rc=run(Turn::match,&t,Turn::jobs);
        if(rc)return rc;
        View fast;
        if((rc=Bank::find(t,job,fast,run,edges)))return rc;
        if(direct && level_roll(fast) && fast.model.twist &&
           View::absf(fast.model.p[4])>2*View::absf(fast.model.p[0])){
            turn.raw=fast;
        }else{
            t.model=View::Model{};
            if((rc=t.find(job,turn.raw,run)))return rc;
            if(!turn.raw.valid || !Project{turn.raw}.strong()){
                // The initial fit used the loosest bound. A failure
                // cannot improve with the same samples and a tighter
                // cutoff on the same residual check.
                if(fast.valid){
                    if(Bank::goal(turn.raw)==Bank::narrow)Bank::consider(turn.raw,fast);
                    else if((rc=Bank::find(t,job,turn.raw,run,edges)))return rc;
                }
            }
            turn.complete=true;
        }
        if(!level_roll(turn.raw))return 0;
        View refined=turn.raw,trial;
        if((rc=Bank::polish(job,refined,levels,run,edges)))return rc;
        if((rc=finish_turn(refined,trial,run,edges)))return rc;
        // A stronger final fit would project the entire image. Keep
        // the original search order and comparison for such a change.
        if(level_roll(refined)){
            camera=refined;
            turn.accepted=true;
        }
        return 0;
    }
    // A camera near the whole-frame support threshold can already
    // describe a coupled yaw and roll. Refit that pose on the fixed
    // axis before accepting a second, independent center proposal.
    static bool free_sweep(const View& v){
        const auto& m=v.model;
        return v.valid && v.continuity && !v.partial && !v.translation &&
               !v.paired && !m.twist && !m.rim && m.shape==View::Model::General &&
               v.ratio<.32f && v.relative<.45f && !Project{v}.strong();
    }
    static bool coupled_sweep(const View& v){
        const auto& m=v.model;
        if(!v.valid || !v.continuity || v.partial || v.translation ||
           v.paired || !m.twist || m.rim || m.shape!=View::Model::General ||
           v.ratio>=.30f || v.relative>=.40f)return false;
        const auto p=m.p;
        return View::absf(p[0])>=W/32 && View::absf(p[1])<W/64 &&
               View::absf(p[3])>=W/80 && p[0]*p[4]>0 &&
               View::absf(p[4])>=W/64 && View::absf(p[4])<View::absf(p[0]);
    }
    static bool steady_guide(const View& raw,const View& settled){
        auto weak=[](const View& v){
            const auto& m=v.model;
            if(!v.valid || !v.continuity || v.translation || v.partial || v.paired ||
               m.rim || !m.twist || m.shape!=View::Model::General || Project{v}.strong() ||
               v.ratio>=.30f || v.relative>=.40f)return false;
            const auto p=m.p;
            return View::absf(p[0])>=W/16 && View::absf(p[1])<W/32 &&
                   View::absf(p[3])>=W/96 && p[0]*p[4]>0 && View::absf(p[4])>=W/32;
        };
        if(!weak(raw) || !weak(settled))return false;
        View::Rays first(raw.model),second(settled.model);
        for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++){
            float x=View::coord(i*(W/2)),y=View::coord(j*(H/2));
            float a,b,c,d;
            first.at(x,y,a,b);
            second.at(x,y,c,d);
            if(!(View::absf(a-c)<2 && View::absf(b-d)<2))return false;
        }
        return true;
    }
    // Keep every HVX operation on a worker holding a vector context.
    template<class Run>
    int separate(Run run){
        if(job.mode<43 || !moving())return 0;
        if(job.mode>=53){
            int rc=scroll.find(job,count,run);
            if(rc)return rc;
            if(scroll.active){
                for(auto& row:job.s->fine)for(auto& v:row)v={scroll.dx,scroll.dy,0};
                if(plans && job.mode>=70){
                    if((rc=HudMemory::update(job,camera,scroll,hud_mem,run)))return rc;
                }
                return 0;
            }
        }
        int rc=sheets.find(job,count,run);
        if(!rc && job.mode>=48 && !sheets.active && sheets.palette)
            rc=line.find(job,sheets.detail,run);
        // This vote field is scratch until local refinement starts.
        // All reads finish at the separation barrier.
        Bank::Stencil stencil{*job.s,plans?reinterpret_cast<uint8_t*>(&plans->middle.adjusted):nullptr};
        auto edges=job.mode>=64 && plans?&stencil:nullptr;
        BroadTurn broad;
        if(!rc && !sheets.active && !line.valid)rc=preview(broad,run,edges);
        if(!rc && !broad.accepted && job.mode>=50 && !sheets.active && !line.valid)
            rc=camera.find(job,run,W>=1920 && count==1 && job.mode>=70 &&
                                     !job.schedule.partial && !job.schedule.d);
        bool attempted=false,early=false,tried=false,resolved=false;
        View alternative;
        Compass::Reserve spare;
        bool retry_camera=!rc && !broad.accepted && job.mode>=54 && !sheets.active && !line.valid &&
                          Turn::needed(job,camera);
        bool direct=false,polished=false;
        const bool test_sweep=count==1 && job.mode>=70 && !job.schedule.partial &&
                              !broad.complete && !broad.accepted;
        bool trusted=retry_camera && test_sweep && free_sweep(camera);
        bool measured=retry_camera && job.mode>=70 && centered(camera);
        View trial;
        float seed[8]{};
        if(measured){
            memcpy(seed,camera.model.p,sizeof(seed));
            rc=Bank::constrain(job,camera,trial,levels,run,edges);
            if(!rc && resolved_turn(camera,trial)){
                camera=trial;
                direct=true;
            }else if(!rc && matching_turn(camera,trial)){
                direct=true;
            }
        }
        // A second center measurement can resolve a weak coupled fit.
        if(!rc && retry_camera && !direct){
            attempted=true;
            bool bank=job.mode>=62 && !camera.valid;
            bool retain=false;
            Turn turn(levels,job.src&1);
            early=job.mode>=63 && bank && Bank::comparable(turn.a,turn.b) &&
                  !(Bank::repeated(*job.s) && Bank::local(job,turn.a,turn.b));
            if(bank && !early)tried=true;
            // Try the two direct rotation proposals first on a failed
            // camera fit. A weak result must not narrow the older search.
            if(early){
                rc=Meridian::recover(turn,job,camera,run,edges);
                if(!rc && !camera.valid){
                    tried=true;
                    rc=Compass::attempt(turn,job,camera,run,edges,&spare);
                }
                if(!rc && camera.valid){
                    View original=camera;
                    rc=Bank::settle(job,camera,levels,run,edges);
                    retain=!rc && job.mode>=70 && count==1 && !job.schedule.partial &&
                           !broad.complete && !broad.suppressed && tried && steady_guide(original,camera);
                    resolved=camera.valid && Project{camera}.strong();
                    if(!resolved){alternative=camera;camera=View{};}
                }
            }
            // The regular wide search from an invalid camera has no
            // dependency on the earlier rotation proposals. Reuse a
            // completed pilot only with that same initial condition.
            if(!rc && !resolved && bank && broad.complete){
                if(broad.raw.valid)camera=broad.raw;
            }else{
                if(!rc && !retain && !resolved)rc=turn.find(job,camera,run);
                if(!rc && !retain && bank && (!camera.valid || !Project{camera}.strong())){
                    if(test_sweep && free_sweep(camera)){

                        View refined=camera;
                        rc=Bank::polish(job,refined,levels,run,edges);
                        if(!rc && coupled_sweep(refined) && Project{refined}.strong() &&
                           refined.ratio<=camera.ratio && refined.relative<=camera.relative){
                            camera=refined;
                            polished=true;
                        }else if(!rc){
                            float initial=camera.ratio;
                            rc=Bank::find(turn,job,camera,run,edges);
                            // Bank only replaces a valid pose on strictly
                            // lower loss. Restore the original proposal's
                            // completed fit when the center did not change.
                            if(!rc && camera.ratio==initial){
                                camera=refined;
                                polished=true;
                            }
                        }
                    }else rc=Bank::find(turn,job,camera,run,edges);
                }
            }
        }
        if(!rc && !polished && !broad.accepted && !direct && job.mode>=62 && camera.valid)
            rc=Bank::polish(job,camera,levels,run,edges);
        if(!rc && !camera.valid && alternative.valid)camera=alternative;
        if(!rc && job.mode>=55 && !sheets.active && !line.valid && !camera.valid)
            rc=Translation::find(job,camera,run);
        if(!rc && trusted && attempted && !tried && !Project{camera}.strong() &&
           coupled_sweep(camera))tried=true;
        if(!rc && job.mode>=63 && attempted && !tried && !camera.translation &&
           (!camera.valid || !Project{camera}.strong())){
            Turn retry(levels,job.src&1);
            if(early || Bank::comparable(retry.a,retry.b)){
                if(!early)rc=Meridian::recover(retry,job,camera,run,edges);
                if(!rc && (!camera.valid || !Project{camera}.strong()))
                    rc=Compass::attempt(retry,job,camera,run,edges,&spare);
            }
        }
        if(!rc && job.mode>=65 && attempted && !camera.valid && !Bank::repeated(*job.s)){
            Turn extra(levels,job.src&1);
            if(!Bank::local(job,extra.a,extra.b)){
                rc=Compass::attempt<true>(extra,job,camera,run,edges);
                if(!rc && !camera.valid && job.mode>=67)rc=spare.recover(extra,job,camera,run,edges);
                if(!rc && !camera.valid && job.mode>=67 && (early || Bank::comparable(extra.a,extra.b)))
                    rc=Compass::Horizon{extra}.recover(job,camera,run,edges);
            }
        }
        if(!rc && !broad.accepted)
            rc=finish_turn(camera,trial,run,edges,direct,resolved,measured?seed:nullptr);
        if(!rc && camera.valid){
            // If the original cut check may need the unmodified fine
            // field, defer camera suggestions to the later voting pass.
            int total=0;
            for(auto& row:job.s->coarse)for(auto& m:row)total+=m.cost;
            camera.guide=total<8*64*nx*ny || camera.continuity ||
                         camera_move(levels[job.src&1],levels[(job.src+1)&1]);
            projected=!camera.translation && camera.guide && job.mode>=51 && Project{camera}.strong();
            if(projected)memset(job.s->fine,0,sizeof(job.s->fine));
        }
        // Even if no global model survives a fast turn, a fixed
        // display may be visible through the moving background.
        // Cover the local path before any band starts drawing.
        if(!rc && plans && job.mode>=60 && !sheets.active && !line.valid){
            bool protect=camera.valid && camera.guide && !camera.translation;
            if(job.mode>=62 && !camera.valid && attempted){
                int cost=0;
                for(auto& row:job.s->coarse)for(auto& m:row)cost+=m.cost;
                protect=cost>=6*64*nx*ny;
            }
            if(protect){
                // Six cells in a word before it can claim a patch.
                // Require four words with at least half their cells set
                // before projecting around a translucent graphic.
                fixed::Overlay::Build build{plans->overlay,*job.s,6,job.mode>=63,projected && job.mode>=64};
                bool visible;
                if((rc=build.prepare(run,visible)))return rc;
                if(visible){
                    if(job.mode>=65 && Project::widen(camera))plans->overlay.spread();
                    overlay=&plans->overlay;
                }
            }
        }
        if(!rc && plans && job.mode>=70 && !sheets.active && !line.valid){
            if((rc=HudMemory::update(job,camera,scroll,hud_mem,run)))return rc;
        }
        if(!rc && plans && job.mode>=70 && !sheets.active && !line.valid &&
           camera.valid && camera.guide && !camera.translation){
            rc=Foreground::prepare<Project>(plans->foreground,job,levels,camera,run,overlay,projected);
            if(!rc && plans->foreground.active)fg=&plans->foreground;
            if(!rc && !projected && plans->foreground.rejected)rejected=&plans->foreground;
            if(!rc && projected && overlay && !projection_mask()){
                plans->foreground.spread_tiles(overlay,true);
                panel_bounds=true;
            }
        }
        if(!rc && sheets.active){
            for(auto& row:job.s->fine)for(auto& v:row)v=sheets.front;
        }
        return rc;
    }
    void separate_serial(){
        separate([](auto fn,void* ctx,int n){
            for(int i=n;i-->0;)fn(ctx,i,0);
            return 0;
        });
    }
    template<class Run>
    int refined(Run run){
        if(job.mode<23 || !moving() || (camera.valid && camera.continuity))return 0;
        const auto& a=levels[job.src&1];
        const auto& b=levels[(job.src+1)&1];
        if(job.mode>=62)return Scene{*job.s,a,b}.evaluate(job.cut,run);
        job.cut=changed_scene(*job.s,a,b,job.mode>=42);
        return 0;
    }
    void refined(){
        refined([](auto fn,void* ctx,int n){
            for(int i=n;i-->0;)fn(ctx,i,0);
            return 0;
        });
    }
    void strokes(Job& input,int row,int x0,int x1){
        if(input.mode<40)return;
        int y0=row*32-input.first_row;
        int y1=low(y0+32,H-input.first_row);
        for(int x=x0;x<x1;x++)
            input.s->stroke[row][x]=stationary_cross(input,x*32,y0,y1);
    }
    // The separation barrier released this field. Each refinement
    // owns its slice until the next barrier. The midpoint pass reads
    // that same slice once and replaces it with the corrected field.
    Move* centers(int row)const{
        return plans && job.mode>=70 && camera.valid && camera.guide && !camera.translation?
               plans->middle.adjusted[row]:nullptr;
    }
    void guided(Job& input,int row,int x0,int x1){
        if(input.mode>=55 && camera.translation && camera.guide)
            refine_row<4,true,0,true,true>(input,row,x0,x1,[&](int x,int y){return camera.motion(x,y);});
        else if(camera.valid && camera.guide){
            auto* raw=centers(row);
            if(raw){
                const View::Rays rays(camera.model);
                // Even a stationary seed that skips its hint still takes part in proposal.
                for(int i=x0;i<x1;i++)raw[i]=camera.rounded(rays,i*32+16,row*32+16);
            }
            refine_row<4,true,0,true>(input,row,x0,x1,[&](int x,int y){
                return raw?View::bounded(raw[x/32]):camera.motion(x,y);
            });
        }else refine_row<4,true>(input,row,x0,x1);
    }
    void refine(int j){
        switch(job.mode){
            case 10: refine_row<2>(job,j);break;
            case 11: case 13: refine_row<4>(job,j);break;
            case 20: refine_row<4,true,1>(job,j);break;
            case 21: case 22: refine_row<4,true,2>(job,j);break;
            default: guided(job,j,0,nx);break;
        }
        camera.propose(job,j,0,nx,centers(j));
        strokes(job,j,0,nx);
    }
    bool needs_plans() const {return job.mode>=24 && !job.cut && moving();}
    void polish(int k){plans->middle.polish(job,k,camera,centers(k/split));}
    void connect(int k){plans->middle.connect(job,k,camera);}
    void plan(int j){
        if(retained_mode(job.mode)){
            plans->collect(job.s->fine,j,job.mode);
            plans->finalize(job,j,camera);
        }else plans->collect(plans->middle.motion(job),j,job.mode);
    }
    void plan_all(){
        if(recenter(job.mode))for(int k=0;k<ny*split;k++)polish(k);
        for(int j=0;j<ny;j++)plan(j);
        if(staggered(job.mode))for(int k=0;k<(ny+1)*split;k++)connect(k);
    }
    const Foreground* projection_mask() const{return fg && fg->paint_only?nullptr:fg;}
    void render(int k){render_at(k,nullptr);}
    void render_at(int k,const Job* source){
        if(scroll.active){
            scroll.draw(job,source,count,k,hud_mem?job.s:nullptr);
            if(hud_mem)HudMemory::paint(job,count,k);
            return;
        }
        if(projected){
            Project p{camera,overlay,acceleration.active?&acceleration:nullptr,projection_mask()};
            if(panel_bounds)p.panel=plans->foreground.tile_near;
            if(hud_mem)p.hud_state=job.s;
            p.render(job,source,count,k);
            if(fg){
                fg->paint<Project::Offset>(job,source,count,k);
                if(fg->reveals())p.expose(source?*source:job,count,k,*fg);
            }
            if(sheets.stencil.active && !job.cut && !line.valid)sheets.stencil.paint(job,count,k);
            if(overlay)overlay->paint(job,count,k,job.mode>=63);
            if(hud_mem)HudMemory::paint(job,count,k);
            return;
        }
        if(sheets.active){sheets.draw_rows(job,count,k);return;}
        if(!moving()){
            int row=k/(nx/group),x=32*group*(k%(nx/group));
            int y0=row*32,y1=low(H,y0+32);
            if(kind==Pair::Same){
                for(int y=y0;y<y1;y++)for(int q=0;q<count;q++){
                    int at=y*pitch+4*x;
#ifdef __hexagon__
                    for(int l=0;l<group*128;l+=128)
                        *reinterpret_cast<V*>(job.output(q)+at+l)=*reinterpret_cast<const V*>(job.a+at+l);
#else
                    memcpy(job.output(q)+at,job.a+at,128*group);
#endif
                }
            }else for(int i=x;i<x+32*group;i+=32){
                if(count==1)stationary<1>(job,i,y0,y1);
                else if(count==2)stationary<2>(job,i,y0,y1);
                else stationary<3>(job,i,y0,y1);
            }
            return;
        }
        if(needs_plans()){
            unsigned complete=0;
            if(line.valid){
                complete=line.paint<true>(job,count,k);
                if(complete==(1u<<group)-1)return;
            }
            if(staggered(job.mode)){
                unsigned changed=0;
                if(job.mode>=52 && camera.valid && camera.guide)
                    changed=Project{camera,overlay,nullptr,projection_mask()}.draw(job,source,plans,count,k,rejected,fg!=nullptr);
                int pan=job.mode>=59 && camera.guide && camera.translation && !camera.model.p[1]?
                    int(camera.model.p[0]):0;
                bool local=job.mode>=66 && !camera.valid && !line.valid;
                bool anchors=local && passage && !overlay;
                if(count==1){
                    // Refine the single half-step only. Keep all multiframe and
                    // other inline phases on the established reconstruction.
                    bool refine=job.mode>=70 && !job.schedule.partial &&
                                !line.valid && !camera.translation && phase(job,1,0)==2;
                    stagger<1>(job,*plans,k,complete,changed,pan,local,refine,anchors);
                }else if(count==2)stagger<2>(job,*plans,k,complete,changed,pan,local,false,anchors);
                else stagger<3>(job,*plans,k,complete,changed,pan,local,false,anchors);
                if(fg)fg->paint<Project::Offset>(job,source,count,k);
                if(sheets.stencil.active && !job.cut && !line.valid)sheets.stencil.paint(job,count,k);
                if(overlay)overlay->paint(job,count,k);
                if(hud_mem)HudMemory::paint(job,count,k);
                if(passage && !line.valid)
                    Passage::apply(job,source,*plans,count,k,changed|complete,Project::window_rows);
            }else if(job.mode==27 || job.mode==29 || job.mode==31 || job.mode==36){
                const auto p=plans->p[k/(nx/group)];
                if(count==1)draw<1,true,true>(job,k,p);
                else if(count==2)draw<2,true,true>(job,k,p);
                else draw<3,true,true>(job,k,p);
            }else if(count==1)overlap<1>(job,*plans,k);
            else if(count==2)overlap<2>(job,*plans,k);
            else overlap<3>(job,*plans,k);
            if(line.valid)line.paint<false>(job,count,k,complete);
            return;
        }
        if(count==2){
            if(job.mode==22 || job.mode<13)draw<2,false>(job,k);
            else if(job.mode>=15 && job.mode!=17) draw<2,true,true>(job,k);
            else draw<2,true>(job,k);
        }else if(job.mode==22){
            if(count==1)draw<1,false>(job,k);
            else draw<3,false>(job,k);
        }else if(job.mode>=15 && job.mode!=17){
            if(count==1)draw<1,true,true>(job,k);
            else draw<3,true,true>(job,k);
        }else if(job.mode>=13){
            if(count==1)draw<1,true>(job,k);
            else draw<3,true>(job,k);
        }else{
            if(count==1)draw<1,false>(job,k);
            else draw<3,false>(job,k);
        }
    }
    // Also used as the independent host reference.
    __attribute__((noinline)) void run_planned(CameraSequence* seq,unsigned elapsed) {
        for(int j=0;j<eh;j++)prepare_row(j);
        prepared();
        if(kind==Pair::Maybe)for(int j=0;j<eh;j++)compare(j);
        checked();
        if(moving())for(int j=0;j<ny;j++)search_row(j);
        searched();
        separate_serial();
        if(seq)follow(*seq,elapsed);
        if(moving() && !job.cut)for(int j=0;j<ny;j++)refine(j);
        refined();
        if(needs_plans())plan_all();
        for(int j=0;j<draw_tasks;j++)render(j);
    }
    __attribute__((noinline)) void run_local(CameraSequence* seq,unsigned elapsed) {
        Plans local;
        plans=&local;
        run_planned(seq,elapsed);
        overlay=nullptr;fg=nullptr;rejected=nullptr;
        plans=nullptr;
    }
    void run(CameraSequence* seq=nullptr,unsigned elapsed=0) {
        if(plans)run_planned(seq,elapsed);
        else run_local(seq,elapsed);
    }
};

// Put the longest jobs first. The raw vote reads only the refined
// field so it can run alongside midpoint correction. The second vote
// and the shifted grid both read the adjusted field. No task in either
// stage reads another task's results before its barrier.
struct VoteBatch {
    Work& w;
    int first,count,offset;
    template<bool Raw>
    static void task(void* opaque,int i,int){
        auto& b=*static_cast<VoteBatch*>(opaque);
        if(i<b.count){
            int row=b.first+i;
            if constexpr(Raw)b.w.plans->collect(b.w.job.s->fine,row,b.w.job.mode);
            else b.w.plans->finalize(b.w.job,row,b.w.camera);
        }else{
            int k=b.offset+i-b.count;
            if constexpr(Raw)b.w.polish(k);
            else b.w.connect(k);
        }
    }
};
} // namespace zr::adaptive
