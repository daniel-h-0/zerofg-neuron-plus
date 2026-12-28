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

template<int Count,int Width,bool Translucent=false,bool Fringe=false>
#ifdef __hexagon__
__attribute__((noinline))
#endif
inline void restore(const Job& j,const Map<Width>& map,int i0,int y0,unsigned skip=0){
    static_assert(Width%group==0);
    static_assert(!Translucent || !Fringe);
    constexpr int ceiling=Translucent?150:Fringe?180:close_rgb;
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
                    Fringe?add(gap,Q6_V_vsplat_R(margin-1)):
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
                        if(distance>=(Translucent?gap/2+24:Fringe?gap+margin:3*gap+margin))memcpy(out,still,4);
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
    // Zero means empty. Otherwise store one plus the number of
    // well-supported words, and flag recurring edges in the high bit.
    // A provisional group may use the extra evidence only after
    // other regions independently confirm the presence of a HUD.
    static constexpr int anchored=128,provisional=64;
    static_assert(2*width+1<provisional);
    uint8_t used[ny][groups];

#ifdef __hexagon__
    static V plus(V a,V b){return Q6_Vub_vadd_VubVub_sat(a,b);}
    template<bool Marked>
    static V strong(V a,V b,V p,V q){
        V left=delta(a,p),right=delta(b,q);
        V small=Q6_Vub_vmin_VubVub(left,right);
        V change=Q6_Vub_vmax_VubVub(delta(a,b),delta(p,q));
        auto steep=Q6_Q_vcmp_gt_VubVub(small,Q6_V_vsplat_R((contrast-1)*0x01010101));
        auto stable=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R(contrast*0x01010101),change);
        auto similar=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R((slack+1)*0x01010101),delta(left,right));
        V value=Q6_V_vmux_QVV(Q6_Q_and_QQ(Q6_Q_and_QQ(steep,stable),similar),
                              Q6_V_vsplat_R(0x01010101),Q6_V_vzero());
        if constexpr(Marked){
            auto edge=Q6_Q_vcmp_gt_VubVub(small,Q6_V_vsplat_R(0x0b0b0b0b));
            auto fixed=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R(0x05050505),change);
            auto extra=Q6_V_vmux_QVV(Q6_Q_and_QQ(edge,fixed),Q6_V_vsplat_R(0x04040404),Q6_V_vzero());
            value=plus(value,extra);
        }
        return value;
    }
    template<bool Marked>
    static V evidence(const State& s,int x,int y){
        if(y<0 || y>=qh-1)return Q6_V_vzero();
        V a=load(s.g[0].row(y)+x),b=load(s.g[1].row(y)+x);
        V down=strong<Marked>(a,b,load(s.g[0].row(y+1)+x),load(s.g[1].row(y+1)+x));
        V scores=plus(strong<Marked>(a,b,shift(a),shift(b)),down);
        if(x<0)scores=Q6_V_vmux_QVV(Q6_Q_vsetq_R(-x),Q6_V_vzero(),scores);
        if(qw-1-x<128)scores=Q6_V_vmux_QVV(Q6_Q_vsetq_R(qw-1-x),scores,Q6_V_vzero());
        return scores;
    }
#else
    template<bool Marked>
    static int evidence(const State& s,int x,int y){
        if(x<0 || x>=qw-1 || y<0 || y>=qh-1)return 0;
        auto& a=s.g[0];auto& b=s.g[1];
        int f=a.row(y)[x],g=b.row(y)[x];
        if(diff(f,g)>=contrast)return 0;
        auto strong=[&](int p,int q){
            int l=diff(f,p),r=diff(g,q);
            // Similar gradients cannot have opposite signs when both
            // endpoints change by less than the minimum contrast.
            int value=low(l,r)>=contrast && diff(p,q)<contrast && diff(l,r)<=slack;
            if constexpr(Marked){
                if(low(l,r)>=12 && diff(f,g)<5 && diff(p,q)<5)value+=4;
            }
            return value;
        };
        return strong(a.row(y)[x+1],b.row(y)[x+1])+strong(a.row(y+1)[x],b.row(y+1)[x]);
    }
#endif
    // A recurring bright or dark edge is a better cue for opaque
    // lettering than contrast alone. Count unchanged horizontal edges
    // on alternate grid rows, including two cells of overlap. Ignore
    // padding even when the image ends in the middle of a group.
    static int edge_count(const State& s,int x,int y){
        constexpr int amount=width*8+4;
        static_assert(amount<128);
        x-=2;
        int limit=low(amount,qw-1-x);
#ifdef __hexagon__
        V sum=Q6_V_vzero();
        for(int k=y-2;k<y+10;k+=2){
            if(unsigned(k)>=qh)continue;
            V a=load(s.g[0].row(k)+x),b=load(s.g[1].row(k)+x);
            V d=delta(a,b);
            auto same=Q6_Q_vcmp_eq_VbVb(Q6_V_vor_VV(d,shift(d)),Q6_V_vzero());
            auto steep=Q6_Q_vcmp_gt_VubVub(delta(a,shift(a)),Q6_V_vsplat_R(0x09090909));
            sum=plus(sum,Q6_V_vmux_QVV(Q6_Q_and_QQ(same,steep),Q6_V_vsplat_R(0x01010101),Q6_V_vzero()));
        }
        if(x<0)sum=Q6_V_vmux_QVV(Q6_Q_vsetq_R(-x),Q6_V_vzero(),sum);
        sum=Q6_V_vmux_QVV(Q6_Q_vsetq_R(limit),sum,Q6_V_vzero());
        V v=Q6_Vuw_vrmpy_VubRub(sum,0x01010101);
        for(int d=64;d>=4;d/=2)v=add(v,Q6_V_vror_VR(v,d));
        return low(Q6_R_vextract_VR(v,0),7);
#else
        int n=0;
        for(int k=y-2;k<y+10;k+=2){
            if(unsigned(k)>=qh)continue;
            auto a=s.g[0].row(k),b=s.g[1].row(k);
            for(int i=high(0,x);i<x+limit;i++)
                if(a[i]==b[i] && a[i+1]==b[i+1] && diff(a[i],a[i+1])>=10 && ++n>=7)return 7;
        }
        return n;
#endif
    }
    static bool anchored_edges(const State& s,int x,int y){return edge_count(s,x,y)>=7;}
    template<bool Marked>
    void build(const State& s,int index,int threshold_cells){
        int r=index/groups,col=index%groups;
        int rows=low(8,qh-r*8),x=col*width*8-3,y=r*8-3;
        auto& dst=part[r][col];
#ifdef __hexagon__
        V ring[7],sum=Q6_V_vzero(),packed=sum;
        for(int k=0;k<rows+6;k++){
            // Subtract only a line still present in this column sum.
            // Each column is at most 70 so no byte can borrow. The
            // saturated horizontal sums are compared only against 19.
            if(k>=7)sum=Q6_Vw_vsub_VwVw(sum,ring[k%7]);
            ring[k%7]=evidence<Marked>(s,x,y+k);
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
        // Evidence in the unused high words belongs to the next
        // group or wraps around the vector. The final two words are
        // reserved for spread() and must stay clear if it is skipped.
        static_assert(2 * width <= 30);
        packed=Q6_V_vmux_QVV(Q6_Q_vsetq_R(8*width),packed,Q6_V_vzero());
        memcpy(dst.value,&packed,sizeof(packed));
#else
        constexpr int span=width*8;
        int columns[span+6]{};
        memset(dst.value,0,sizeof(dst.value));
        for(int k=0;k<rows+6;k++){
            int energy=0;
            for(int u=0;u<span+6;u++){
                if(k>=7)columns[u]-=evidence<Marked>(s,x+u,y+k-7);
                columns[u]+=evidence<Marked>(s,x+u,y+k);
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
        used[r][col]=uint8_t((any+supported)|(Marked && any?anchored:0));
    }
    void fill(const State& s,int index,int threshold_cells,bool extra=false,bool offer=false){
        int r=index/groups,c=index%groups;
        int n=extra?edge_count(s,c*width*8,r*8):0;
        if(n>=7 || (offer && n)){
            build<true>(s,index,threshold_cells);
            if(n<7 && used[r][c])used[r][c]|=provisional;
        }else build<false>(s,index,threshold_cells);
    }
    struct Build {
        Overlay& mask;
        const State& state;
        int threshold_cells;
        bool extra=false,offer=false;
        static void task(void* ctx,int k,int){
            auto& w=*static_cast<Build*>(ctx);
            w.mask.fill(w.state,k,w.threshold_cells,w.extra,w.offer);
        }
        static void revoke(void* ctx,int k,int){
            auto& w=*static_cast<Build*>(ctx);
            if(w.mask.used[k/groups][k%groups]&provisional)
                w.mask.build<false>(w.state,k,w.threshold_cells);
        }
        // The provisional evidence can only add cells. If the mask
        // still falls short there's no overlay to draw. Otherwise
        // require four supported words in confirmed groups alone.
        // Rebuild just the doubtful groups on a failed check.
        template<class Run>
        int prepare(Run run,bool& active){
            active=false;
            int rc=run(task,this,ny*groups);
            if(rc || mask.empty(4))return rc;
            if(offer && mask.recheck()){
                if((rc=run(revoke,this,ny*groups)))return rc;
                if(mask.empty(4))return 0;
            }
            active=true;
            return 0;
        }
    };
    bool recheck()const{
        bool offered=false;
        int count=0;
        for(auto& row:used)for(int value:row){
            if(value&provisional)offered=true;
            else if(value&anchored){
                count+=(value&(provisional-1))-1;
                if(count>=4)return false;
            }
        }
        return offered;
    }
    bool empty(int minimum)const{
        int total=0;
        for(auto& row:used)for(int value:row){
            if(!value)continue;
            total+=(value&(provisional-1))-1;
            if(total>=minimum)return false;
        }
        return true;
    }
    // A 16x32 word with any activity is a cheap reason to check
    // the individual pixels. Only the exact bit can hide a whole tap.
    enum Coverage { Empty, Nearby, Held };
    // The last two lanes of a group hold one bit per word for its
    // top and bottom halves. They never participate in restoration.
    // Build the cross of +/-16 pixel neighbors once per pair, after
    // revoking any unsupported edges and before the draw workers run.
    void spread(){
        constexpr int words=2*width;
        static_assert(words<=30);
        uint32_t occupied[ny][groups]{};
        for(int r=0;r<ny;r++)for(int c=0;c<groups;c++){
            uint32_t bits=0;
            if(used[r][c])for(int i=0;i<words;i++)
                bits|=uint32_t(part[r][c].value[i]!=0)<<i;
            occupied[r][c]=bits;
        }
        for(int r=0;r<ny;r++)for(int c=0;c<groups;c++){
            auto bits=occupied[r][c],both=(bits<<1)|(bits>>1);
            if(c)both|=occupied[r][c-1]>>(words-1);
            if(c+1<groups)both|=occupied[r][c+1]<<(words-1);
            auto& dst=part[r][c].value;
            dst[30]=both|(r?occupied[r-1][c]:0);
            dst[31]=both|(r+1<ny?occupied[r+1][c]:0);
        }
    }
    Coverage region(int x,int y,bool extended=false)const{
        bool outside=unsigned(x)>=W || unsigned(y)>=H;
        if(outside){
            if(!extended)return Empty;
            // Only one neighbor can reach the picture from outside.
            if(x<0)x+=16;else if(x>=W)x-=16;
            else if(y<0)y+=16;else y-=16;
            if(unsigned(x)>=W || unsigned(y)>=H)return Empty;
        }
        int i=x/(32*width),word=(x/16)%(2*width);
        const auto& block=part[y/32][i].value;
        uint32_t q=block[word];
        if(outside)return q?Nearby:Empty;
        if(!q)return extended && ((block[30+((y>>4)&1)]>>word)&1)?Nearby:Empty;
        return (q>>((y&28)+((x>>2)&3)))&1?Held:Nearby;
    }
    bool includes(int x,int y)const{return region(x,y)==Held;}
    // Allow up to four more cells around recurring screen edges for
    // the stricter opaque-pixel test only. The original mask still
    // owns the translucent test and the visibility of warped sources.
    // Each word contains eight rows of four flags, low row first.
    uint32_t vertical(int row,int word)const{
        if(unsigned(word)>=2*nx)return 0;
        int c=word/(2*width),i=word%(2*width);
        auto read=[&](int r){return (used[r][c]&anchored)?part[r][c].value[i]:0u;};
        uint64_t v=uint64_t(read(row))<<16;
        if(row)v|=read(row-1)>>16;
        if(row+1<ny)v|=uint64_t(read(row+1))<<48;
        v|=v>>4;v|=v>>8;v|=v>>16;v|=v>>4;
        return uint32_t(v);
    }
    bool expand(Map<group>& dst,int i0,int row)const{
        int slot=2*(i0%width),col=i0/width;
        unsigned near=0;
        for(int r=high(0,row-1);r<=low(ny-1,row+1);r++){
            near|=used[r][col];
            if(!slot && col)near|=used[r][col-1];
            if(slot==2*(width-group) && col+1<groups)near|=used[r][col+1];
        }
        if(!(near&anchored))return false;
        uint32_t a=vertical(row,2*i0-1),b=vertical(row,2*i0),any=0;
        // Clear the nonexistent scanlines of the partial last row.
        uint32_t valid=~uint32_t(0)>>(4*high(0,8*(row+1)-qh));
        for(int k=0;k<2*group;k++){
            uint32_t c=vertical(row,2*i0+k+1);
            uint32_t left=a|((a>>1)&0x77777777u);
            left|=(left>>2)&0x33333333u;
            uint32_t right=c|((c<<1)&0xeeeeeeeeu);
            right|=(right<<2)&0xccccccccu;
            uint32_t middle=((b|(b>>1)|(b>>2)|(b>>3))&0x11111111u)*15u;
            dst.value[k]=(left|middle|right)&valid&~part[row][col].value[slot+k];
            any|=dst.value[k];
            a=b;b=c;
        }
        return any!=0;
    }
    template<int Count>
    void paint(const Job& j,int i0,int row,bool extend)const{
        int c=i0/width;
        if(used[row][c])restore<Count,width,true>(j,part[row][c],i0,row*32-j.first_row);
        if(extend){
            Map<group> halo;
            if(expand(halo,i0,row)){
                if(j.mode>=64)restore<Count,group,false,true>(j,halo,i0,row*32-j.first_row);
                else restore<Count>(j,halo,i0,row*32-j.first_row);
            }
        }
    }
    void paint(const Job& j,int count,int k,bool extend=false)const{
        int i0=k%(nx/group)*group,row=k/(nx/group);
        if(count==1)paint<1>(j,i0,row,extend);
        else if(count==2)paint<2>(j,i0,row,extend);
        else paint<3>(j,i0,row,extend);
    }
};
} // namespace fixed
} // namespace zr::adaptive
