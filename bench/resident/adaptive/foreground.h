// Detect near-stationary 3D foreground objects (e.g. first-person viewmodels,
// held weapons, hands) over a moving camera background, and render them with
// pixel-exact silhouettes and disocclusion instead of 32x32 tile seams.
#pragma once
#include "fixed.h"
namespace zr::adaptive {

struct Foreground {
    static constexpr int jobs = 4;
    static constexpr int max_labels = 1024;
    static constexpr int max_comps = 8;
    static constexpr int min_cells = 6;
    static constexpr int min_seeds = 3;

    bool active;
    // A corrected fit beyond the original range can repaint a supported
    // silhouette. It cannot preempt a camera vote or exclude donors.
    bool paint_only, rejected;
    // A separate test for an exact integer displacement can prove a
    // background donor hidden. It still cannot mask a camera vote.
    int8_t reveal_x, reveal_y;
    bool reveals() const { return reveal_x || reveal_y; }
    // Eighth-res (8x8 px) mask:
    //   0 = background
    //   1 = 8px border band outside silhouette (pixel-exact check / disocclusion border)
    //   2 = 8px core rim along silhouette (pixel and coverage checks)
    //   3 = eroded core interior (stronger evidence of coverage)
    alignas(8) uint8_t mask[eh][ew];
    // Both nonzero values mark exactly the same geometric coverage.
    // Screened tiles use a narrower map for painting alone.
    static constexpr uint8_t screened = 2;
    // Only on the paint map. A newly supported cell is never camera
    // coverage and cannot authorize writing a stationary target.
    static constexpr uint8_t recovered = 4;
    // These flags are confined to the paint map. Neither can enable
    // an unpainted cell or turn a disagreement into camera evidence.
    static constexpr uint8_t stroke = 8, strong = 16, guard = 32;
    uint8_t tile_fg[ny][nx];
    uint8_t tile_halo[ny][nx];
    // A silhouette in this tile or one of its eight neighbors.
    // The high bits certify absence for the joint overlay lookup.
    // They never grant foreground ownership or affect its motion fit.
    static constexpr uint8_t joined = 64, nearby_graphic = 128;
    uint8_t tile_near[ny][nx];
    int16_t vx16[ny][nx];
    int16_t vy16[ny][nx];

    // Compact scratch buffers live inside Plans (never on the DSP worker stack).
    static_assert(ew%8==0);
    union alignas(8) {
        struct {
            uint8_t a[eh][ew];
            uint8_t b[eh][ew];
        } s;
        uint16_t labels[eh][ew];
    } u;
    alignas(8) uint8_t comp[eh][ew];
    int fwd_x[ny + 1][nx + 1], fwd_y[ny + 1][nx + 1];
    int bwd_x[ny + 1][nx + 1], bwd_y[ny + 1][nx + 1];
    uint16_t uf_parent[max_labels];
    uint32_t uf_size[max_labels];
    uint32_t uf_seeds[max_labels];
    uint8_t uf_keep[max_labels];

    static int samp_e(const Eighth& e, int x16, int y16) {
        int x = x16 >> 4, y = y16 >> 4;
        int fx = x16 & 15, fy = y16 & 15;
        if (x < 0) { x = 0; fx = 0; }
        else if (x >= ew - 1) { x = ew - 2; fx = 15; }
        if (y < 0) { y = 0; fy = 0; }
        else if (y >= eh - 1) { y = eh - 2; fy = 15; }
        const uint8_t* r0 = e.row(y);
        const uint8_t* r1 = e.row(y + 1);
        int top = r0[x] * (16 - fx) + r0[x + 1] * fx;
        int bot = r1[x] * (16 - fx) + r1[x + 1] * fx;
        return (top * (16 - fy) + bot * fy + 128) >> 8;
    }

    static int samp_q(const Grid& g, int x16, int y16) {
        int x = x16 >> 4, y = y16 >> 4;
        int fx = x16 & 15, fy = y16 & 15;
        if (x < 0) { x = 0; fx = 0; }
        else if (x >= qw - 1) { x = qw - 2; fx = 15; }
        if (y < 0) { y = 0; fy = 0; }
        else if (y >= qh - 1) { y = qh - 2; fy = 15; }
        const uint8_t* r0 = g.row(y);
        const uint8_t* r1 = g.row(y + 1);
        int top = r0[x] * (16 - fx) + r0[x + 1] * fx;
        int bot = r1[x] * (16 - fx) + r1[x + 1] * fx;
        return (top * (16 - fy) + bot * fy + 128) >> 8;
    }

    uint8_t at_quarter(int uq, int vq) const {
        if (!active || paint_only || unsigned(uq) >= qw || unsigned(vq) >= qh) return 0;
        return mask[vq >> 1][uq >> 1];
    }

    fixed::Overlay::Coverage region(int x, int y, bool later) const {
        if (!active || paint_only || unsigned(x) >= W || unsigned(y) >= H) return fixed::Overlay::Empty;
        uint8_t m = mask[y >> 3][x >> 3];
        if (m >= 2) {
            int bit = ((x >> 2) & 1) + 2 * ((y >> 2) & 1) + 4 * later;
            if ((u.s.a[y >> 3][x >> 3] >> bit) & 1) return fixed::Overlay::Held;
        }
        return m ? fixed::Overlay::Nearby : fixed::Overlay::Empty;
    }

    // The projected strip probes the two corners of each end row.
    // Once all four positions fit, a single occupancy test can rule
    // out a hidden donor. The quarter-cell bits keep their direction.
    fixed::Overlay::Coverage corners(int x,int first,int last,bool later) const {
        using O=fixed::Overlay;
        if(!active || paint_only)return O::Empty;
        int a=x-3,b=x+3;
        if(unsigned(a)>=W-6 || unsigned(first)>=H || unsigned(last)>=H){
            auto top=region(a,first,later),right=region(b,first,later);
            if(top<right)top=right;
            if(first==last || top==O::Held)return top;
            auto left=region(a,last,later),end=region(b,last,later);
            if(top<left)top=left;
            return top<end?end:top;
        }
        int u0=a>>3,u1=b>>3,r=first>>3,s=last>>3;
        unsigned m=mask[r][u0],n=mask[r][u1],p=mask[s][u0],q=mask[s][u1];
        unsigned any=m|n|p|q;
        if(any<2)return any?O::Nearby:O::Empty;
        int l=((a>>2)&1)+4*later,h=((b>>2)&1)+4*later;
        int t=(first>>1)&2,d=(last>>1)&2;
        if((m>=2 && (u.s.a[r][u0]>>(l+t)&1)) ||
           (n>=2 && (u.s.a[r][u1]>>(h+t)&1)) ||
           (p>=2 && (u.s.a[s][u0]>>(l+d)&1)) ||
           (q>=2 && (u.s.a[s][u1]>>(h+d)&1)))return O::Held;
        return O::Nearby;
    }

    bool near_tile(int tx, int ty) const {
        return active && !paint_only && (tile_near[ty][tx] & (joined-1));
    }
    // False if no cell within 32 pixels of this place is set.
    bool near_pixel(int x, int y) const {
        return near_tile(bound(x, W - 1) >> 5, bound(y, H - 1) >> 5);
    }
    void spread_tiles(const fixed::Overlay* graphic = nullptr, bool panel_only = false) {
        // With no projected object, the empty or paint-only foreground
        // has no visibility information. The display can still use the
        // same conservative neighborhood. Do not read stale tile flags.
        if (panel_only) memset(tile_near, joined, sizeof(tile_near));
        else for (int ty = 0; ty < ny; ty++) {
            const uint8_t* up = tile_fg[ty ? ty - 1 : 0];
            const uint8_t* at = tile_fg[ty];
            const uint8_t* down = tile_fg[ty + 1 < ny ? ty + 1 : ty];
            int before = 0, here = up[0] | at[0] | down[0];
            for (int tx = 0; tx < nx; tx++) {
                const int next = tx + 1 < nx ? up[tx + 1] | at[tx + 1] | down[tx + 1] : 0;
                tile_near[ty][tx] = uint8_t(before | here | next | (graphic ? joined : 0));
                before = here; here = next;
            }
        }
        if (!graphic) return;
        using O = fixed::Overlay;
        for (int r = 0; r < ny; r++) for (int c = 0; c < O::groups; c++) {
            if (!graphic->used[r][c]) continue;
            const auto& words = graphic->part[r][c].value;
            for (int i = 0; i < O::width; i++) {
                if (!(words[2*i] | words[2*i+1])) continue;
                const int x = c*O::width+i;
                for (int y = high(0,r-1); y <= low(ny-1,r+1); y++)
                    for (int k = high(0,x-1); k <= low(nx-1,x+1); k++)
                        tile_near[y][k] |= nearby_graphic;
            }
        }
    }

    uint16_t uf_find(uint16_t x) {
        while (uf_parent[x] != x) {
            uf_parent[x] = uf_parent[uf_parent[x]];
            x = uf_parent[x];
        }
        return x;
    }

    void uf_union(uint16_t a, uint16_t b) {
        a = uf_find(a);
        b = uf_find(b);
        if (a == b) return;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        uf_parent[b] = a;
        uf_size[a] += uf_size[b];
        uf_seeds[a] += uf_seeds[b];
    }

    // Most cells are empty. Visit the set ones of a row in order, a
    // word of eight at a time.
    typedef uint64_t __attribute__((may_alias)) Word;
    static const Word* words(const uint8_t* row){return reinterpret_cast<const Word*>(row);}
    static Word* words(uint8_t* row){return reinterpret_cast<Word*>(row);}
    template<class Fn>
    static void each(const uint8_t* row,Fn fn){
        for(int i=0;i<ew/8;i++)for(uint64_t w=words(row)[i];w;){
            int k=__builtin_ctzll(w)>>3;
            fn(8*i+k);
            w&=~(uint64_t(255)<<(8*k));
        }
    }
    // Store a run as a packed [first,end) in one word and a temporary
    // component label in the next. An alternating row is the densest
    // possible list and still fits the original 16-bit label row.
    static_assert(ew<=255 && ew%8==0);
    uint16_t label_runs(){
        uint16_t next=1;
        uf_parent[0]=0;uf_size[0]=0;uf_seeds[0]=0;
        constexpr Word low_bits=0x0101010101010101ull;
        int limit=0;
        for(int v=0;v<eh;v++){
            auto row=u.labels[v];
            auto up=v?u.labels[v-1]:nullptr;
            int pos=0,out=0;
            auto emit=[&](int x,int end,int seeds){
                // An upper run touches this cell when it ends at or
                // beyond x and starts at or before x+1. Keep the cursor
                // at its first overlap for the next run on this row.
                while(pos<limit && (up[pos]>>8)<x)pos+=2;
                int prev=pos;
                int count=end-x;
                uint16_t best;
                if(prev<limit && (up[prev]&255)<=x+1){
                    best=uf_find(up[prev+1]);
                    prev+=2;
                }else if(next<max_labels){
                    best=next++;
                    uf_parent[best]=best;
                    uf_size[best]=uf_seeds[best]=0;
                }else{
                    // At saturation the first new cell increments the
                    // last label itself even if already linked. Later
                    // cells resolve that label as usual.
                    best=max_labels-1;
                    int top=(mask[v][x]>>1)&1;
                    ++uf_size[best];uf_seeds[best]+=top;
                    --count;seeds-=top;best=uf_find(best);
                }
                // Include a diagonal at the last cell of this run.
                // Roots always merge into the smallest label. Only
                // totals at roots are used by the component filter.
                while(prev<limit && (up[prev]&255)<=end){
                    uf_union(best,up[prev+1]);
                    best=uf_find(best);prev+=2;
                }
                row[out++]=x|(end<<8);row[out++]=best;
                uf_size[best]+=count;uf_seeds[best]+=seeds;
            };
            int start=0,end=0,seeds=0;
            for(int i=0;i<ew/8;i++){
                Word values=words(mask[v])[i];
                for(Word w=values&low_bits;w;){
                    int k=__builtin_ctzll(w)>>3;
                    int x=8*i+k;
                    // Leading and trailing fragments of a word can
                    // be continuations of the same run. Count only
                    // the seed flags in the occupied fragment.
                    Word missing=(w>>(8*k))^low_bits;
                    int n=missing?__builtin_ctzll(missing)>>3:8;
                    if(x!=end){
                        if(start!=end)emit(start,end,seeds);
                        start=x;seeds=0;
                    }
                    end=x+n;
                    Word selected=(low_bits>>(8*(8-n)))<<(8*k);
                    seeds+=__builtin_popcountll((values>>1)&selected);
                    w^=selected;
                }
            }
            if(start!=end)emit(start,end,seeds);
            if(out<ew)row[out]=0;
            limit=out;
        }
        return next;
    }
    template<class Fn>
    void each_run(int v,Fn fn)const{
        const auto row=u.labels[v];
        for(int k=0;k<ew && row[k];k+=2)fn(row[k]&255,row[k]>>8,row[k+1]);
    }

    // Keep every vector load in its row. Only lanes corresponding to
    // valid input coordinates are consumed. A clipped end can therefore
    // wrap the unused lanes and rotate the valid bytes into position.
    struct Span {
        int start, rotate;
        constexpr Span(int length, int at)
            : start(at < 0 ? 0 : at + 128 > length ? length - 128 : at),
              rotate((at - start) & 127) {}
    };
#ifdef __hexagon__
    template<int Bytes>
    static V slice(const uint8_t* row, int at) {
        static_assert(Bytes >= 128);
        Span span{Bytes, at};
        V value = load(row + span.start);
        return span.rotate ? Q6_V_vror_VR(value, span.rotate) : value;
    }
    static constexpr int wide=(ew+127)/128*128;
    static void put(uint8_t* dst,const V* src){
        for(int x=0;x<ew;x+=128){
            if(x+128<=ew)*reinterpret_cast<HVX_UVector*>(dst+x)=src[x/128];
            else memcpy(dst+x,src+x/128,ew%128);
        }
    }
#endif

    struct BandCtx {
        Foreground* self;
        const Job* job;
        const Eighth* levels;
        int counts[jobs];
    };

#ifdef __hexagon__
    static V bytes4(const V* w){
        return Q6_Vb_vpacke_VhVh(Q6_Vh_vpacke_VwVw(w[3],w[2]),Q6_Vh_vpacke_VwVw(w[1],w[0]));
    }
    static constexpr int lanes32=wide/32;
    // Displacements at the corners of a tile row, interpolated to the
    // cells of row v. A vector of corners makes four vectors of cells.
    static void across(const int (*corner)[nx+1],int v,V* out){
        const int ty=v>>2,fy=v&3;
        auto blend=[&](int i){
            V a=slice<sizeof(*corner)>(reinterpret_cast<const uint8_t*>(corner[ty]),4*i);
            V b=slice<sizeof(*corner)>(reinterpret_cast<const uint8_t*>(corner[ty+1]),4*i);
            V z=add(Q6_Vw_vmpyi_VwRb(a,(4-fy)*0x01010101),Q6_Vw_vmpyi_VwRb(b,fy*0x01010101));
            return Q6_Vw_vasr_VwR(add(z,Q6_V_vsplat_R(2)),2);
        };
        for(int i=0;i<wide/4;i+=32,out+=4){
            V l=blend(i),d=Q6_Vw_vsub_VwVw(blend(i+1),l);
            l=add(Q6_Vw_vasl_VwR(l,2),Q6_V_vsplat_R(2));
            HVX_VectorPair p=Q6_W_vshuff_VVR(l,l,-4),q=Q6_W_vshuff_VVR(d,d,-4);
            HVX_VectorPair p0=Q6_W_vshuff_VVR(Q6_V_lo_W(p),Q6_V_lo_W(p),-4),p1=Q6_W_vshuff_VVR(Q6_V_hi_W(p),Q6_V_hi_W(p),-4);
            HVX_VectorPair q0=Q6_W_vshuff_VVR(Q6_V_lo_W(q),Q6_V_lo_W(q),-4),q1=Q6_W_vshuff_VVR(Q6_V_hi_W(q),Q6_V_hi_W(q),-4);
            // The bytes of the multiplier serve successive lanes: the
            // position 0..3 of a cell inside its tile.
            auto cell=[](V a,V b){return Q6_Vw_vasr_VwR(add(a,Q6_Vw_vmpyi_VwRb(b,0x03020100)),2);};
            out[0]=cell(Q6_V_lo_W(p0),Q6_V_lo_W(q0));out[1]=cell(Q6_V_hi_W(p0),Q6_V_hi_W(q0));
            out[2]=cell(Q6_V_lo_W(p1),Q6_V_lo_W(q1));out[3]=cell(Q6_V_hi_W(p1),Q6_V_hi_W(q1));
        }
    }
    // One displaced bilinear sample for every cell of a row. Vectors
    // compute the addresses and the filter. The four bytes come through
    // the scalar cache: the displacements vary from cell to cell.
    struct Taps {
        V at[lanes32],texel[lanes32],wx[lanes32],wy[lanes32],ok[lanes32];
        void place(const V* dx,const V* dy,int v,V index){
            constexpr int right=(ew-2)*16,bottom=(eh-2)*16;
            V fifteen=Q6_V_vsplat_R(15);
            for(int i=0;i<lanes32;i++){
                V x=add(Q6_Vw_vasl_VwR(add(index,Q6_V_vsplat_R(32*i)),4),dx[i]);
                V y=add(Q6_V_vsplat_R(16*v),dy[i]);
                auto in=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(x,fifteen),Q6_Q_vcmp_gt_VwVw(y,fifteen));
                in=Q6_Q_and_QQ(in,Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(right+1),x),
                                                Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(bottom+1),y)));
                V pos=add(Q6_Vw_vasl_VwR(Q6_Vw_vasr_VwR(y,4),9),Q6_Vw_vasr_VwR(x,4));
                at[i]=Q6_V_vmux_QVV(in,pos,Q6_V_vzero());
                ok[i]=Q6_V_vmux_QVV(in,Q6_V_vsplat_R(-1),Q6_V_vzero());
                V fx=Q6_V_vand_VV(x,fifteen),fy=Q6_V_vand_VV(y,fifteen);
                V h=Q6_V_vor_VV(fx,Q6_Vw_vasl_VwR(fx,16));
                wx[i]=Q6_V_vor_VV(Q6_Vw_vsub_VwVw(Q6_V_vsplat_R(0x00100010),h),Q6_Vw_vasl_VwR(h,8));
                wy[i]=Q6_V_vor_VV(Q6_Vw_vsub_VwVw(Q6_V_vsplat_R(16),fy),Q6_Vw_vasl_VwR(fy,16));
            }
        }
        void fetch(const Eighth& e){
            static_assert(sizeof(e.y[0])==512);
            const uint8_t* base=e.y[0]+128;
            auto from=reinterpret_cast<const int*>(at);
            auto to=reinterpret_cast<uint32_t*>(texel);
            for(int i=0;i<ew;i++){
                const uint8_t* p=base+from[i];
                to[i]=p[0]|unsigned(p[1])<<8|unsigned(p[512])<<16|unsigned(p[513])<<24;
            }
        }
        // The difference from the still row, or 255 outside.
        V error(int block,V still)const{
            V value[4];
            for(int k=0;k<4;k++){
                int i=4*block+k;
                HVX_VectorPair p=Q6_Wuh_vmpy_VubVub(texel[i],wx[i]);
                V sum=Q6_Vh_vadd_VhVh(Q6_V_lo_W(p),Q6_V_hi_W(p));
                V z=Q6_Vw_vdmpy_VhVh_sat(sum,wy[i]);
                value[k]=Q6_Vuw_vlsr_VuwR(add(z,Q6_V_vsplat_R(128)),8);
            }
            V outside=Q6_V_vnot_V(bytes4(ok+4*block));
            return Q6_V_vor_VV(Q6_Vub_vabsdiff_VubVub(still,bytes4(value)),outside);
        }
        V inside(int block)const{return bytes4(ok+4*block);}
    };
    __attribute__((noinline)) static void scan_row(Foreground& f,const Eighth& ea,const Eighth& eb,int v){
        alignas(128) static constexpr int first[32]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
                                                      16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
        const V index=*reinterpret_cast<const V*>(first);
        V dx[lanes32],dy[lanes32],travel[lanes32],match[wide/128],still[wide/128];
        Taps ahead,back;
        across(f.fwd_x,v,dx);across(f.fwd_y,v,dy);
        for(int i=0;i<lanes32;i++)
            travel[i]=Q6_Vw_vmin_VwVw(add(Q6_Vw_vabs_Vw(dx[i]),Q6_Vw_vabs_Vw(dy[i])),Q6_V_vsplat_R(255));
        ahead.place(dx,dy,v,index);
        across(f.bwd_x,v,dx);across(f.bwd_y,v,dy);
        back.place(dx,dy,v,index);
        ahead.fetch(eb);back.fetch(ea);
        const uint8_t *a=ea.row(v),*au=ea.row(v>0?v-1:0),*ad=ea.row(v+1<eh?v+1:eh-1);
        const uint8_t *b=eb.row(v),*bu=eb.row(v>0?v-1:0),*bd=eb.row(v+1<eh?v+1:eh-1);
        for(int i=0;i<wide/128;i++){
            const int x=128*i;
            V a0=load(a+x),b0=load(b+x);
            V in=Q6_V_vor_VV(ahead.inside(i),back.inside(i));
            match[i]=Q6_V_vand_VV(in,Q6_Vub_vmin_VubVub(ahead.error(i,a0),back.error(i,b0)));
            V speed=bytes4(travel+4*i);
            V best=Q6_Vub_vabsdiff_VubVub(a0,b0),near=best,half=best;
            // (3p+n+2)/4 and (p+n+1)/2, the two subpixel positions.
            auto quarter=[&](V value,V p,V n){
                near=Q6_Vub_vmin_VubVub(near,Q6_Vub_vabsdiff_VubVub(value,mean(p,Q6_Vub_vavg_VubVub(p,n))));};
            V n0=load(b+x-1),n1=load(b+x+1),n2=load(bu+x),n3=load(bd+x);
            quarter(a0,b0,n0);quarter(a0,b0,n1);quarter(a0,b0,n2);quarter(a0,b0,n3);
            const V sides[]={n0,n1,n2,n3};
            for(V n:sides)half=Q6_Vub_vmin_VubVub(half,Q6_Vub_vabsdiff_VubVub(a0,mean(b0,n)));
            quarter(b0,a0,load(a+x-1));quarter(b0,a0,load(a+x+1));quarter(b0,a0,load(au+x));quarter(b0,a0,load(ad+x));
            auto above=[&](int n){return Q6_Q_vcmp_gt_VubVub(speed,Q6_V_vsplat_R((n-1)*0x01010101));};
            // The speed is half of this sum. Compare twice the limits.
            best=Q6_V_vmux_QVV(above(12),near,best);
            best=Q6_V_vmux_QVV(above(20),Q6_Vub_vmin_VubVub(best,half),best);
            best=Q6_Vub_vmin_VubVub(best,Q6_V_vsplat_R(0x7f7f7f7f));
            still[i]=Q6_V_vor_VV(best,Q6_V_vmux_QVV(above(14),Q6_V_vsplat_R(0x80808080),Q6_V_vzero()));
        }
        put(f.u.s.a[v],match);
        put(f.u.s.b[v],still);
    }
    static V twice(V n,int extra){
        return Q6_Vub_vadd_VubVub_sat(Q6_Vub_vadd_VubVub_sat(n,n),Q6_V_vsplat_R(extra*0x01010101));
    }
    static V ones(HVX_VectorPred q){return Q6_V_vmux_QVV(q,Q6_V_vsplat_R(0x01010101),Q6_V_vzero());}
    static HVX_VectorPred over(V v,int n){return Q6_Q_vcmp_gt_VubVub(v,Q6_V_vsplat_R(n*0x01010101));}
#endif
    static void scan_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        const auto& j = *ctx.job;
        const auto& ea = ctx.levels[j.src & 1];
        const auto& eb = ctx.levels[(j.src + 1) & 1];
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
#ifdef __hexagon__
        for (int v = v0; v < v1; v++) scan_row(f, ea, eb, v);
#else
        for (int v = v0; v < v1; v++) {
            int ty = v >> 2, fy = v & 3;
            const uint8_t* ra = ea.row(v);
            const uint8_t* ra_up = ea.row(v > 0 ? v - 1 : 0);
            const uint8_t* ra_dn = ea.row(v + 1 < eh ? v + 1 : eh - 1);
            const uint8_t* rb = eb.row(v);
            const uint8_t* rb_up = eb.row(v > 0 ? v - 1 : 0);
            const uint8_t* rb_dn = eb.row(v + 1 < eh ? v + 1 : eh - 1);
            for (int tx = 0; tx < nx; tx++) {
                // Tile-corner vertical interpolation once per tile column
                int fxl = (f.fwd_x[ty][tx] * (4 - fy) + f.fwd_x[ty + 1][tx] * fy + 2) >> 2;
                int fxr = (f.fwd_x[ty][tx + 1] * (4 - fy) + f.fwd_x[ty + 1][tx + 1] * fy + 2) >> 2;
                int fyl = (f.fwd_y[ty][tx] * (4 - fy) + f.fwd_y[ty + 1][tx] * fy + 2) >> 2;
                int fyr = (f.fwd_y[ty][tx + 1] * (4 - fy) + f.fwd_y[ty + 1][tx + 1] * fy + 2) >> 2;
                int bxl = (f.bwd_x[ty][tx] * (4 - fy) + f.bwd_x[ty + 1][tx] * fy + 2) >> 2;
                int bxr = (f.bwd_x[ty][tx + 1] * (4 - fy) + f.bwd_x[ty + 1][tx + 1] * fy + 2) >> 2;
                int byl = (f.bwd_y[ty][tx] * (4 - fy) + f.bwd_y[ty + 1][tx] * fy + 2) >> 2;
                int byr = (f.bwd_y[ty][tx + 1] * (4 - fy) + f.bwd_y[ty + 1][tx + 1] * fy + 2) >> 2;
                int u0 = tx * 4, u1 = low(ew, u0 + 4);
                for (int u = u0; u < u1; u++) {
                    int fx = u - u0;
                    int dfx = (fxl * (4 - fx) + fxr * fx + 2) >> 2;
                    int dfy = (fyl * (4 - fx) + fyr * fx + 2) >> 2;
                    int dbx = (bxl * (4 - fx) + bxr * fx + 2) >> 2;
                    int dby = (byl * (4 - fx) + byr * fx + 2) >> 2;
                    int s = (diff(dfx, 0) + diff(dfy, 0)) >> 1; // approx full-res |dx|+|dy|

                    int fu = u * 16 + dfx, fv = v * 16 + dfy;
                    int bu = u * 16 + dbx, bv = v * 16 + dby;
                    bool ok_f = fu >= 16 && fu <= (ew - 2) * 16 && fv >= 16 && fv <= (eh - 2) * 16;
                    bool ok_b = bu >= 16 && bu <= (ew - 2) * 16 && bv >= 16 && bv <= (eh - 2) * 16;
                    int a0 = ra[u], b0 = rb[u];
                    int ef = ok_f ? diff(a0, samp_e(eb, fu, fv)) : 255;
                    int eb_err = ok_b ? diff(b0, samp_e(ea, bu, bv)) : 255;
                    int ec = (ok_f && ok_b) ? low(ef, eb_err) : ok_f ? ef : ok_b ? eb_err : 0;
                    f.u.s.a[v][u] = uint8_t(ec);

                    int en = diff(a0, b0);
                    if (s >= 6) {
                        int ul = u > 0 ? u - 1 : 0;
                        int ur = u + 1 < ew ? u + 1 : ew - 1;
                        int bl = rb[ul], br = rb[ur], bu0 = rb_up[u], bd0 = rb_dn[u];
                        int al = ra[ul], ar = ra[ur], au0 = ra_up[u], ad0 = ra_dn[u];
                        en = low(en, diff(a0, (3 * b0 + bl + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + br + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + bu0 + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + bd0 + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + al + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + ar + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + au0 + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + ad0 + 2) >> 2));
                        if (s >= 10) {
                            en = low(en, diff(a0, (b0 + bl + 1) >> 1));
                            en = low(en, diff(a0, (b0 + br + 1) >> 1));
                            en = low(en, diff(a0, (b0 + bu0 + 1) >> 1));
                            en = low(en, diff(a0, (b0 + bd0 + 1) >> 1));
                        }
                    }
                    f.u.s.b[v][u] = uint8_t(low(127, en) | (s >= 7 ? 128 : 0));
                }
            }
        }
#endif
    }

#ifdef __hexagon__
    // Each eighth-resolution row fits two overlapping vectors. Load
    // both wholly inside the row. A shift needs one byte from the
    // other vector at the seam. Repeat the true outer edges.
    struct Strip {
        V l,r;
        static constexpr int offset=ew-128;
        static_assert(offset>=2 && offset<128);
        static Strip read(const uint8_t* src){return {load(src),load(src+offset)};}
        void write(uint8_t* dst)const{
            *reinterpret_cast<HVX_UVector*>(dst)=l;
            *reinterpret_cast<HVX_UVector*>(dst+offset)=r;
        }
        Strip operator|(const Strip& b)const{return {Q6_V_vor_VV(l,b.l),Q6_V_vor_VV(r,b.r)};}
        Strip operator&(const Strip& b)const{return {Q6_V_vand_VV(l,b.l),Q6_V_vand_VV(r,b.r)};}
        Strip before()const{
            auto first=Q6_Q_vsetq_R(1);
            return {Q6_V_vmux_QVV(first,l,Q6_V_vror_VR(l,127)),
                    Q6_V_vmux_QVV(first,Q6_V_vror_VR(l,offset-1),Q6_V_vror_VR(r,127))};
        }
        Strip after()const{
            auto rest=Q6_Q_vsetq_R(127);
            return {Q6_V_vmux_QVV(rest,Q6_V_vror_VR(l,1),Q6_V_vror_VR(r,129-offset)),
                    Q6_V_vmux_QVV(rest,Q6_V_vror_VR(r,1),r)};
        }
        Strip operator+(const Strip& b)const{
            return {Q6_Vb_vadd_VbVb(l,b.l),Q6_Vb_vadd_VbVb(r,b.r)};
        }
        Strip grow()const{return before()|*this|after();}
        Strip shrink()const{return before()&*this&after();}
        Strip sum()const{return before()+*this+after();}
        Strip middle()const{
            V z=Q6_V_vzero();
            return {Q6_V_vmux_QVV(Q6_Q_vsetq_R(1),z,l),
                    Q6_V_vmux_QVV(Q6_Q_vsetq_R(127),r,z)};
        }
        // Count the overlap only in the right-hand vector.
        V accumulate(V total)const{
            V head=Q6_V_vmux_QVV(Q6_Q_vsetq_R(offset),l,Q6_V_vzero());
            V sum=Q6_Vuw_vrmpyacc_VuwVubRub(total,head,0x01010101);
            return Q6_Vuw_vrmpyacc_VuwVubRub(sum,r,0x01010101);
        }
    };
    template<bool Grow>
    static Strip eligible(const Foreground& f,int v){
        auto accept=[](V b,V match){
            V still=Q6_V_vand_VV(b,Q6_V_vsplat_R(0x7f7f7f7f));
            auto q=Q6_Q_and_QQ(over(b,127),over(match,Grow?5:8));
            q=Q6_Q_and_QQn(q,over(still,Grow?6:10));
            return ones(Q6_Q_and_QQ(q,Q6_Q_vcmp_gt_VubVub(match,twice(still,Grow?3:5))));
        };
        Strip a=Strip::read(f.u.s.a[v]),b=Strip::read(f.u.s.b[v]);
        return {accept(b.l,a.l),accept(b.r,a.r)};
    }
#endif
    static void seed_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        int cnt = 0;
#ifdef __hexagon__
        // A seeded center counts once in its own 3x3 neighborhood.
        // Three hits including the center mean two or more neighbors.
        int start=high(1,v0),end=low(eh-1,v1);
        if(!v0)memset(f.comp[0],0,ew);
        if(v1==eh)memset(f.comp[eh-1],0,ew);
        Strip top=eligible<false>(f,start-1).sum();
        Strip here=eligible<false>(f,start),mid=here.sum();
        V total=Q6_V_vzero();
        for(int v=start;v<end;v++){
            Strip next=eligible<false>(f,v+1),bottom=next.sum();
            Strip sum=top+mid+bottom;
            Strip enough{ones(over(sum.l,2)),ones(over(sum.r,2))};
            Strip seed=(here&enough).middle();
            seed.write(f.comp[v]);
            total=seed.accumulate(total);
            here=next;top=mid;mid=bottom;
        }
        alignas(128) int sums[32];
        *reinterpret_cast<V*>(sums)=total;
        for(int n:sums)cnt+=n;
#else
        auto good_cell = [&](int vy, int vx) {
            uint8_t b = f.u.s.b[vy][vx];
            if (!(b & 128)) return false;
            int en = b & 127;
            int ec = f.u.s.a[vy][vx];
            return ec >= 9 && en <= 10 && en * 2 + 5 < ec;
        };
        for (int v = v0; v < v1; v++) {
            memset(f.mask[v], 0, ew);
            if (v == 0 || v == eh - 1) continue;
            for (int u = 1; u < ew - 1; u++) {
                if (!good_cell(v, u)) continue;
                int n = int(good_cell(v, u - 1)) + int(good_cell(v, u + 1))
                      + int(good_cell(v - 1, u)) + int(good_cell(v + 1, u))
                      + int(good_cell(v - 1, u - 1)) + int(good_cell(v - 1, u + 1))
                      + int(good_cell(v + 1, u - 1)) + int(good_cell(v + 1, u + 1));
                if (n >= 2) {
                    f.mask[v][u] = 1;
                    cnt++;
                }
            }
        }
#endif
        ctx.counts[index] = cnt;
    }

    static void grow_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
#ifdef __hexagon__
        // Every old seed survives growth. Keep it in comp until
        // the bridge pass. The other bridge destination gets all
        // grown cells, so the OR of both copies starts complete.
        auto row=[&](int y){return Strip::read(f.comp[bound(y,eh-1)]);};
        Strip top=row(v0-1),here=row(v0);
        for(int v=v0;v<v1;v++){
            Strip bottom=row(v+1);
            Strip grown=here;
            if(v && v+1<eh){
                Strip neighbor=(top|here|bottom).grow();
                grown=here|(neighbor&eligible<true>(f,v)).middle();
            }
            grown.write(f.mask[v]);
            grown.write(f.u.s.a[v]);
            top=here;here=bottom;
        }
#else
        for (int v = v0; v < v1; v++) {
            if (v == 0 || v == eh - 1) {
                memcpy(f.comp[v], f.mask[v], ew);
                continue;
            }
            const uint8_t* m0 = f.mask[v - 1];
            const uint8_t* m1 = f.mask[v];
            const uint8_t* m2 = f.mask[v + 1];
            memcpy(f.comp[v], f.mask[v], ew);
            for (int u = 1; u < ew - 1; u++) {
                if (m1[u]) continue;
                uint8_t b = f.u.s.b[v][u];
                if (!(b & 128)) continue;
                int en = b & 127;
                int ec = f.u.s.a[v][u];
                if (ec < 6 || en > 6 || en * 2 + 3 >= ec) continue;
                if (m0[u - 1] | m0[u] | m0[u + 1] | m1[u - 1] | m1[u + 1] | m2[u - 1] | m2[u] | m2[u + 1]) {
                    f.comp[v][u] = 1;
                }
            }
        }
#endif
    }

    // Join two parts of a silhouette across a short gap that is still
    // and of an even brightness, along seven slopes with a run of up to
    // 8 cells or a rise of up to 16. A starting row can set cells from
    // 3 rows above to 15 below. Adjacent jobs write to separate maps.
    // Jobs using one map are at least 18 rows apart, including the
    // shorter end bands. Merge the maps after the barrier.
    // Keep as many independent bands as the write radius permits.
    static constexpr int bridge_tasks=eh/18;
    static_assert(bridge_tasks>=jobs && eh/bridge_tasks>=18);
    static int drift(int slope,int d){
        return slope>=0?(slope*d+4)>>3:-((4-slope*d)>>3);
    }
    template<bool Down>
    static void bridge(const Foreground& f,uint8_t (*dst)[ew],const Eighth& ea,int v,int u){
        constexpr int reach=Down?16:8;
        auto x_at=[&](int sl,int k){return Down?u+drift(sl,k):u+k;};
        auto y_at=[&](int sl,int k){return Down?v+k:v+drift(sl,k);};
        // All seven slopes share the first step. A noisy sample
        // between the seed and any later endpoint invalidates that
        // entire ray, including when the endpoint is still unseen.
        if((f.u.s.b[y_at(0,1)][x_at(0,1)]&127)>6)return;
        const int a0=ea.row(v)[u];
        for(int sl=-3;sl<=3;sl++)for(int d=2;d<=reach;d++){
            const int x1=x_at(sl,d),y1=y_at(sl,d);
            if(x1<=0 || x1>=ew-1 || y1<=0 || y1>=eh-1)break;
            if(!f.mask[y1][x1]){
                if((f.u.s.b[y1][x1]&127)>6)break;
                continue;
            }
            const int ref=(a0+ea.row(y1)[x1]+1)>>1;
            bool ok=true;
            for(int k=1;k<d && ok;k++){
                const int x=x_at(sl,k),y=y_at(sl,k);
                ok=diff(ea.row(y)[x],ref)<=26;
            }
            if(ok)for(int k=1;k<d;k++)dst[y_at(sl,k)][x_at(sl,k)]=1;
            break;
        }
    }
    static void bridge_band(void* opaque,int index,int){
        auto& ctx=*static_cast<BandCtx*>(opaque);
        auto& f=*ctx.self;
        auto dst=(index&1)?f.comp:f.u.s.a;
        const Eighth& ea=ctx.levels[ctx.job->src&1];
        const int v0=high(1,index*eh/bridge_tasks),v1=low(eh-1,(index+1)*eh/bridge_tasks);
        for(int v=v0;v<v1;v++){
            auto here=words(f.mask[v]),below=words(f.mask[v+1]);
            for(int i=0;i<ew/8;i++){
                const uint64_t w=here[i];
                if(!w)continue;
                const uint64_t next=w>>8|(i+1<ew/8?here[i+1]<<56:0);
                for(uint64_t end=w&~next;end;end&=end-1){
                    int u=8*i+(__builtin_ctzll(end)>>3);
                    if(u>=1 && u<ew-2)bridge<false>(f,dst,ea,v,u);
                }
                if(v<eh-2)for(uint64_t end=w&~below[i];end;end&=end-1){
                    int u=8*i+(__builtin_ctzll(end)>>3);
                    if(u>=1 && u<ew-1)bridge<true>(f,dst,ea,v,u);
                }
            }
        }
    }

    static void join_bridges(Foreground& f){
        for(int y=0;y<eh;y++)
            for(int i=0;i<ew/8;i++)words(f.u.s.a[y])[i]|=words(f.comp[y])[i];
    }

#ifdef __hexagon__
    // Read the completed bridge copies, never another job's output.
    // Dilation followed by erosion combines a 3x3 OR and a 3x3 AND.
    // Keep the horizontal reduction of each intermediate row until
    // both neighbors have used it, including at job boundaries.
    static void close_band(void* opaque,int index,int){
        auto& f=*static_cast<BandCtx*>(opaque)->self;
        int start=index*eh/jobs,end=(index+1)*eh/jobs;
        auto row=[&](int y){
            y=bound(y,eh-1);
            return Strip::read(f.u.s.a[y])|Strip::read(f.comp[y]);
        };
        Strip a=row(start-2),b=row(start-1);
        auto filtered=[&](int y){
            Strip c=row(y+1);
            Strip out=(a|b|c).grow().shrink();
            a=b;b=c;
            return out;
        };
        Strip top=filtered(start-1),middle=filtered(start);
        if(!start)top=middle;
        for(int y=start;y<end;y++){
            Strip bottom=y+1<eh?filtered(y+1):middle;
            Strip bit=Strip::read(f.mask[y]);
            Strip seeds=bit+bit;
            ((top&middle&bottom)|seeds).write(f.mask[y]);
            top=middle;middle=bottom;
        }
    }
#endif
    // Read the component image without overwriting the ordered runs.
    // A cell belongs to all three masks in the core, two at the rim,
    // one on the outer border and none in the background.
    static void classify_band(void* opaque,int index,int){
        auto& f=*static_cast<BandCtx*>(opaque)->self;
        int start=index*eh/jobs,end=(index+1)*eh/jobs;
#ifdef __hexagon__
        auto row=[&](int y){
            Strip ids=Strip::read(f.comp[bound(y,eh-1)]);
            V one=Q6_V_vsplat_R(0x01010101);
            return Strip{Q6_Vub_vmin_VubVub(ids.l,one),Q6_Vub_vmin_VubVub(ids.r,one)};
        };
        Strip top=row(start-1),middle=row(start);
        for(int y=start;y<end;y++){
            Strip bottom=row(y+1);
            Strip core=(top&middle&bottom).shrink(),border=(top|middle|bottom).grow();
            (core+middle+border).write(f.mask[y]);
            top=middle;middle=bottom;
        }
#else
        for(int y=start;y<end;y++)for(int x=0;x<ew;x++){
            int count=0;
            for(int v=y-1;v<=y+1;v++)for(int u=x-1;u<=x+1;u++)
                count+=f.comp[bound(v,eh-1)][bound(u,ew-1)]!=0;
            f.mask[y][x]=uint8_t((count==9)+(f.comp[y][x]!=0)+(count!=0));
        }
#endif
    }
    template<bool Dilate, bool SrcIsMask>
    static void morph_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        const uint8_t (*src)[ew] = SrcIsMask ? f.mask : (Dilate ? f.u.s.a : f.u.s.b);
        uint8_t (*dst)[ew] = Dilate ? f.u.s.b : f.u.s.a;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        for (int v = v0; v < v1; v++) {
            const uint8_t* r0 = src[v > 0 ? v - 1 : 0];
            const uint8_t* r1 = src[v];
            const uint8_t* r2 = src[v + 1 < eh ? v + 1 : eh - 1];
            uint8_t* out = dst[v];
            for (int u = 0; u < ew; u++) {
                int um = u > 0 ? u - 1 : 0;
                int up = u + 1 < ew ? u + 1 : ew - 1;
                if constexpr (Dilate) {
                    out[u] = (r0[um] | r0[u] | r0[up] | r1[um] | r1[u] | r1[up] | r2[um] | r2[u] | r2[up]) ? 1 : 0;
                } else {
                    out[u] = (r0[um] & r0[u] & r0[up] & r1[um] & r1[u] & r1[up] & r2[um] & r2[u] & r2[up]) ? 1 : 0;
                }
            }
        }
    }

    static constexpr int nearest(float u) { return int(u + (u >= 0 ? .5f : -.5f)); }

    struct Sway {
        Foreground* self;
        const Grid* a;
        const Grid* b;
        const Job& source;
        bool projected = false;
        // High-gradient quarter-res sample coordinates per component (up to 64 pts each)
        static constexpr int max_pts = 64;
        uint16_t pt_u[max_comps + 1][max_pts];
        uint16_t pt_v[max_comps + 1][max_pts];
        int pt_n[max_comps + 1]{};
        int speed[max_comps + 1]{};
        int area[max_comps + 1]{}, core[max_comps + 1]{};
        bool confirmed[max_comps + 1]{};
        bool precise[max_comps + 1]{};
        int8_t brightness[max_comps + 1]{};
        int precise_id = 0, retry_id = 0;
        bool dominant = false;
        int8_t retry_x = 0, retry_y = 0;
        const fixed::Overlay* overlay = nullptr;
        int16_t vx[max_comps + 1]{};
        int16_t vy[max_comps + 1]{};
        int left = ew, right = -1, top = eh, bottom = -1;
        Sway(Foreground* f, const Job& j) : self(f), a(&j.s->g[j.src & 1]),
            b(&j.s->g[(j.src + 1) & 1]), source(j) {}

        // The kept count includes the border. The vote has always
        // excluded the outer ring, even for runs touching both sides.
        int assign() {
            auto& f=*self;
            int kept=0;
            memset(f.comp,0,sizeof(f.comp));
            for(int v=0;v<eh;v++)f.each_run(v,[&](int x,int end,uint16_t label){
                uint8_t cid=f.uf_keep[label];
                if(!cid)return;
                for(int u=x;u<end;u++)f.comp[v][u]=cid;
                kept+=end-x;
                if(v>0 && v<eh-1)area[cid]+=low(end,ew-1)-high(x,1);
            });
            return kept;
        }
        // Sample the same ordinal cells across all runs of each kept
        // component. The residual distance to the next sample carries
        // across holes, row boundaries and other component IDs.
        void collect(int n_comps) {
            const auto& f=*self;
            int step[max_comps+1]{},wait[max_comps+1]{};
            for(int c=1;c<=n_comps;c++)step[c]=high(1,area[c]/max_pts);
            for(int v=1;v<eh-1;v++)f.each_run(v,[&](int x,int end,uint16_t label){
                int cid=f.uf_keep[label];
                if(!cid)return;
                x=high(1,x);end=low(ew-1,end);
                int solid=0;
                for(int u=x;u<end;u++)solid+=f.mask[v][u]==3;
                core[cid]+=solid;
                if(pt_n[cid]>=max_pts)return;
                int u=x+wait[cid];
                for(;u<end && pt_n[cid]<max_pts;u+=step[cid]){
                    int best_qu=u*2,best_qv=v*2,best_g=-1;
                    for(int dq=0;dq<4;dq++){
                        int qu=u*2+(dq&1),qv=v*2+(dq>>1);
                        int g=diff(a->row(qv)[qu+1],a->row(qv)[qu-1])
                             +diff(a->row(qv+1)[qu],a->row(qv-1)[qu]);
                        if(g>best_g){best_g=g;best_qu=qu;best_qv=qv;}
                    }
                    int k=pt_n[cid]++;
                    pt_u[cid][k]=uint16_t(best_qu);
                    pt_v[cid][k]=uint16_t(best_qv);
                    speed[cid]+=(diff(f.fwd_x[v>>2][u>>2],0)+diff(f.fwd_y[v>>2][u>>2],0))>>1;
                }
                if(pt_n[cid]<max_pts)wait[cid]=u-end;
            });
        }
        // A quiet strip can remain fixed in screen coordinates even
        // while most of the scene moves. Sample the strongest gradient
        // of each chosen cell. Require repeated edges at separate cells,
        // with both luma and full-resolution RGB support.
        int still_strip(int n_comps) const {
            int selected = 0, best = 0;
            for (int c = 1; c <= n_comps; c++) {
                int n = pt_n[c];
                if (n < 8 || vx[c] || vy[c]) continue;
                int x0 = qw, x1 = 0, y0 = qh, y1 = 0;
                for (int k = 0; k < n; k++) {
                    int x = pt_u[c][k], y = pt_v[c][k];
                    x0 = low(x0, x); x1 = high(x1, x);
                    y0 = low(y0, y); y1 = high(y1, y);
                }
                int w = x1-x0+1, h = y1-y0+1;
                if (high(w,h) < 8 || low(w,h) > 16 || high(w,h) < 2 * low(w,h)) continue;
                int stable = 0, edge = 0;
                for (int k = 0; k < n; k++) {
                    int x = pt_u[c][k], y = pt_v[c][k];
                    if (diff(a->row(y)[x], b->row(y)[x]) > 12) continue;
                    int quiet = 0;
                    for (int i = 0; i < 4; i++) {
                        int at = (4*y+2*(i>>1))*pitch + 4*(4*x+2*(i&1));
                        int cost = diff(source.a[at], source.b[at]) +
                                   diff(source.a[at+1], source.b[at+1]) +
                                   diff(source.a[at+2], source.b[at+2]);
                        quiet += cost <= 12;
                    }
                    if (quiet < 2) continue;
                    stable++;
                    edge += ink(x >> 1, y >> 1) != 0;
                }
                if (edge >= 2 && 4 * stable >= n && edge > best) {
                    selected = c;
                    best = edge;
                }
            }
            return selected;
        }
        // collect() excludes the outer ring of eighth-size cells.
        // Its samples lie at least two quarter-grid pixels from each
        // edge. A half-pixel search step is one eighth on this grid
        // and the maximum displacement is one full grid pixel.
        struct Shift {
            int dx, dy, a, b, c, d;
            Shift(int x, int y) : dx(x >> 3), dy(y >> 3) {
                int u = x & 7, v = y & 7;
                a = (8-u)*(8-v); b = u*(8-v);
                c = (8-u)*v;     d = u*v;
            }
            int read(const Grid& g, int x, int y) const {
                auto p = g.y[y+dy] + edge + x + dx;
                auto q = g.y[y+dy+1] + edge + x + dx;
                return (a*p[0] + b*p[1] + c*q[0] + d*q[1] + 32) >> 6;
            }
        };

#ifdef __hexagon__
        // At half-pixel precision the search reaches at most one
        // quarter-grid neighbor. Pack three rows per point once so
        // every shift can reuse them. The fourth byte has zero weight.
        struct alignas(128) Neighborhood {
            static_assert(max_pts == 64);
            uint32_t rows[4][max_pts];
            void prepare(const Sway& s, int c, const uint8_t* from, int n) {
                const int limit = n <= 32 ? 32 : 64;
                for (int i = 0; i < 4; i++)
                    memset(rows[i]+n, 0, sizeof(uint32_t)*(limit-n));
                for (int i = 0; i < n; i++) {
                    int x = s.pt_u[c][i], y = s.pt_v[c][i];
                    for (int j = 0; j < 3; j++)
                        memcpy(&rows[j][i], s.b->y[y+j-1]+edge+x-1, 4);
                    rows[3][i] = from[i];
                }
            }
            V block(int base, int row, int a, int b) const {
                auto read = [&](int r) { return *reinterpret_cast<const V*>(rows[r]+base); };
                V sum = Q6_Vuw_vrmpy_VubRub(read(row), a);
                sum = Q6_Vuw_vrmpyacc_VuwVubRub(sum, read(row+1), b);
                V rounded = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(sum, Q6_V_vsplat_R(32)), 6);
                return Q6_Vub_vabsdiff_VubVub(rounded, read(3));
            }
            int cost(int dx, int dy, int n) const {
                const int u = diff(dx, 0);
                int horizontal = ((8-u)<<8) | (dx < 0 ? u : u<<16);
                int j = dy < 0 ? 0 : 1, v = dy < 0 ? dy+8 : dy;
                int a = horizontal*(8-v), b = horizontal*v;
                V sum = block(0, j, a, b);
                if (n > 32) sum = Q6_Vw_vadd_VwVw(sum, block(32, j, a, b));
                for (int k = 64; k >= 4; k /= 2)
                    sum = Q6_Vw_vadd_VwVw(sum, Q6_V_vror_VR(sum, k));
                return Q6_R_vextract_VR(sum, 0);
            }
        };
#endif
        static void fit(void* opaque, int index, int) {
            auto& s = *static_cast<Sway*>(opaque);
            const int c = index + 1, npts = s.pt_n[c];
            const auto &ga = *s.a, &gb = *s.b;
            if (npts < 4) return;
            uint8_t from[max_pts];
            int err0 = 0;
            for (int k = 0; k < npts; k++) {
                from[k] = ga.row(s.pt_v[c][k])[s.pt_u[c][k]];
                err0 += diff(from[k], gb.row(s.pt_v[c][k])[s.pt_u[c][k]]);
            }
            int cspd = s.speed[c] / npts; // approx full-res camera speed
            int best_err = err0, best_dx2 = 0, best_dy2 = 0; // half-pixel full-res units
            const int lim2 = low(8, high(4, (cspd >> 1) - 2)); // max +/- 4px (+/- 8 half-px)
#ifdef __hexagon__
            Neighborhood patch;
            // With a nearly exact starting score, most alternatives
            // fail on the first few samples or the displacement cost.
            const bool packed = cspd >= 10 && err0 > npts/2;
            if (packed) patch.prepare(s, c, from, npts);
#endif
            auto eval = [&](int dx2, int dy2) {
                if ((!dx2 && !dy2) || (dx2 == best_dx2 && dy2 == best_dy2)) return;
                int err = (diff(dx2, 0) + diff(dy2, 0)) * (npts >> 3);
#ifdef __hexagon__
                if (packed) {
                    if (err >= best_err) return;
                    err += patch.cost(dx2, dy2, npts);
                } else
#endif
                {
                    Shift shift(dx2, dy2);
                    for (int k = 0; k < npts && err < best_err; k++)
                        err += diff(from[k], shift.read(gb, s.pt_u[c][k], s.pt_v[c][k]));
                }
                if (err < best_err) { best_err = err; best_dx2 = dx2; best_dy2 = dy2; }
            };
            if (cspd >= 10) {
                for (int dy = -lim2; dy <= lim2; dy += 4)
                    for (int dx = -lim2; dx <= lim2; dx += 4)
                        if (dx || dy) eval(dx, dy);
                for (int step = 2; step; step--) {
                    const int bx = best_dx2, by = best_dy2;
                    for (int dy = by - step; dy <= by + step; dy += step)
                        for (int dx = bx - step; dx <= bx + step; dx += step)
                            if (diff(dx, 0) <= lim2 && diff(dy, 0) <= lim2) eval(dx, dy);
                }
            }
            if (err0 * 10 <= best_err * 11 + npts * 6) {
                best_dx2 = 0; best_dy2 = 0;
            }
            s.vx[c] = int16_t(best_dx2 * 8);
            s.vy[c] = int16_t(best_dy2 * 8);
            s.verify(c, lim2);
            // The pool owns the HVX contexts. Only this job writes
            // the retry vector. The coordinator consumes it after all
            // components have finished their ordinary votes.
            // With a confirmed, non-dominant choice, a weak mask
            // declines and a strong one keeps its original motion.
            // Neither path can consume a translation retry.
            if (c == s.retry_id && (s.dominant || !s.confirmed[c])) s.search_rigid(c);
        }
        // A fixed overlay can skew the orthogonal coordinate or pull
        // the quarter-grid proposal to zero. Retry a single-axis shift
        // on a dense, dominant component. Every trial fits a common
        // brightness shift. Verification uses raw RGB on the full set.
        void follow_edge(int c) {
            constexpr int edge2 = 8, reach = 8;
            const int n = pt_n[c];
            if (n < 48 || area[c] < 128 || 3 * core[c] < area[c]) return;
            bool side = diff(vx[c], 0) >= 8 * (edge2 - 1);
            bool up = diff(vy[c], 0) >= 8 * (edge2 - 1);
            if (!side && !up && (vx[c] || vy[c])) return;
            const int old_x = rnd(vx[c], 16), old_y = rnd(vy[c], 16);
            auto error = [&](int dx, int dy) {
                int16_t deltas[2 * ((max_pts + 3) / 4)][3];
                int offsets[17]{}, count = 0;
                auto residual = [&](const uint8_t* p, const uint8_t* q) {
                    auto& d = deltas[count++];
                    for (int i = 0; i < 3; i++) d[i] = int16_t(q[i] - p[i]);
                    offsets[bound(8 + (d[0] + d[1] + d[2]) / 3, 16)]++;
                };
                for (int k = 0; k < n; k += 4) {
                    int x = 4 * pt_u[c][k] + 2, y = 4 * pt_v[c][k] + 2;
                    if (x < reach || x >= W - reach || y < reach || y >= H - reach) continue;
                    int at = x * 4 + y * pitch, move = dx * 4 + dy * pitch;
                    residual(source.a + at, source.b + at + move);
                    residual(source.a + at - move, source.b + at);
                }
                if (count < 24) return 0;
                int median = -8, mid = count / 2;
                while (mid >= offsets[median + 8]) mid -= offsets[median++ + 8];
                int cost = 0;
                for (int k = 0; k < count; k++) {
                    auto& d = deltas[k];
                    cost += low(96, diff(d[0], median) + diff(d[1], median) + diff(d[2], median));
                }
                return cost;
            };
            int start = error(old_x, old_y);
            if (!start) return;
            int best = start, next = start, horizontal = old_x, vertical = old_y;
            auto trial = [&](int x, int y) {
                if (x == old_x && y == old_y) return;
                int cost = error(x, y);
                if (cost < best) {
                    next = best; best = cost; horizontal = x; vertical = y;
                } else next = low(next, cost);
            };
            if (side || up) {
                for (int d = 3; d <= reach; d++) {
                    if (side) trial(old_x < 0 ? -d : d, 0);
                    if (up) trial(0, old_y < 0 ? -d : d);
                }
            } else {
                for (int d = -4; d <= 4; d++) if (d) {
                    trial(d, 0); trial(0, d);
                }
            }
            if (4 * best >= 3 * start || 10 * best >= 9 * next) return;
            // Recover a secondary shift when the first axis is resolved.
            // A uniform/non-textured axis should remain at zero.
            if (best && high(diff(horizontal, 0), diff(vertical, 0)) > 4) {
                const int x = horizontal, y = vertical;
                int second = best;
                for (int d = -4; d <= 4; d++) if (d) {
                    int ox = x ? x : d, oy = y ? y : d;
                    int cost = error(ox, oy);
                    if (cost < best) {
                        second = best; best = cost; horizontal = ox; vertical = oy;
                    } else second = low(second, cost);
                }
                if (4 * best >= 3 * second) { horizontal = x; vertical = y; }
            }
            auto a = vx[c], b = vy[c];
            vx[c] = int16_t(horizontal * 16); vy[c] = int16_t(vertical * 16);
            verify(c, edge2);
            if (!confirmed[c]) { vx[c] = a; vy[c] = b; }
        }
        // The final bucket may contain many unrelated components.
        // Neither the regular retry nor the sparse one may select it.
        int largest(int count) const {
            int selected = 0;
            for (int c = 1; c <= count && c < max_comps; c++)
                if (area[c] > area[selected]) selected = c;
            return selected;
        }
        // A large pan can leave just a narrow strip of a moving object
        // in the proposal. Test a separate integer translation by exact
        // RGB differences. Shared lighting changes are allowed. A high
        // score on a competing shift, including zero, vetoes this retry.
        void search_rigid(int c) {
            constexpr int extent = 16;
            const int n = pt_n[c];
            if (n < 48 || area[c] < 96 || speed[c] < 12 * n) return;
            int locations[(max_pts + 7) / 8], seen = 0;
            for (int block = 0; block < n; block += 8) {
                int k = block;
                if (overlay) {
                    int end = low(n, block + 8);
                    while (k < end && overlay->region(pt_u[c][k]*4 + 2, pt_v[c][k]*4 + 2)) k++;
                    if (k == end) k = block;
                }
                int x = pt_u[c][k] * 4 + 2, y = pt_v[c][k] * 4 + 2;
                if (x < extent || y < extent || x >= W - extent || y >= H - extent) continue;
                locations[seen++] = x * 4 + y * pitch;
            }
            if (seen < 6) return;
            int best = 0, second = 0, dx = 0, dy = 0;
            int common = 0, runner = 0;
            auto trial = [&](int x, int y) {
                int delta = x * 4 + y * pitch;
                int same = 0, both = 0;
                uint8_t votes[17]{}, pairs[17]{};
                auto add = [&](int at) {
                    auto a = source.a + at, b = source.b + at + delta;
                    int d = b[0] - a[0];
                    if (diff(d, 0) > 8 || d != b[1] - a[1] || d != b[2] - a[2]) return -1;
                    same = high(same, ++votes[d + 8]);
                    return d + 8;
                };
                for (int k = 0; k < seen; k++) {
                    int a = add(locations[k]);
                    int b = add(locations[k] - delta);
                    if (a >= 0 && a == b) both = high(both, ++pairs[a]);
                    int remaining = seen - k - 1;
                    if (same + 2 * remaining < seen && 4 * (both + remaining) < seen) return;
                }
                if (same > best) {
                    second = best;
                    runner = high(runner, common);
                    best = same; common = both;
                    dx = x; dy = y;
                } else {
                    second = high(second, same);
                    runner = high(runner, both);
                }
            };
            // Even a perfect moving match cannot beat this runner
            // by the required half of the probe count.
            trial(0, 0);
            if (2 * best > 3 * seen) return;
            best = second = common = runner = 0;
#ifdef __hexagon__
            // An accepted pair has at least six probes. Before entering
            // the scalar histogram, bound both scores for 32 adjacent
            // translations. The reverse vectors run in the other direction.
            // The final column still uses the ordinary score directly.
            static_assert(extent == 16);
            V bits = *reinterpret_cast<const V*>(lanes().bit);
            V zero = Q6_V_vzero(), one = Q6_V_vsplat_R(1);
            V reverse = Q6_V_vsplat_R(0x7c7c7c7c);
            for (int y = -extent; y <= extent; y++) {
                V forward = zero, back = zero, paired = zero;
                for (int i = 0; i < seen; i++) {
                    int base = locations[i];
                    auto center = [&](const uint8_t* src) {
                        uint32_t word;
                        memcpy(&word, src + base, sizeof(word));
                        return Q6_V_vsplat_R(int(word));
                    };
                    V left = center(source.a), right = center(source.b);
                    V plus = load(source.b + base + y*pitch - extent*4);
                    V minus = load(source.a + base - y*pitch - (extent-1)*4);
                    minus = Q6_V_vdelta_VV(minus, reverse);
                    auto valid = [&](V a, V b, V d) {
                        V color = Q6_V_vxor_VV(d, Q6_V_vror_VR(d, 1));
                        V far = Q6_Vub_vsub_VubVub_sat(Q6_Vub_vabsdiff_VubVub(a,b),
                                                      Q6_V_vsplat_R(int(0xff080808u)));
                        V bad = Q6_V_vor_VV(far, Q6_V_vand_VV(color, Q6_V_vsplat_R(0xffff)));
                        return Q6_Q_vcmp_eq_VwVw(bad, zero);
                    };
                    V a = Q6_Vb_vsub_VbVb(plus, left), b = Q6_Vb_vsub_VbVb(right, minus);
                    auto fwd = valid(left, plus, a), rev = valid(minus, right, b);
                    V red = Q6_V_vand_VV(Q6_V_vxor_VV(a,b), Q6_V_vsplat_R(255));
                    auto both = Q6_Q_and_QQ(Q6_Q_and_QQ(fwd,rev), Q6_Q_vcmp_eq_VwVw(red,zero));
                    forward = Q6_Vw_vadd_VwVw(forward, Q6_V_vmux_QVV(fwd,one,zero));
                    back = Q6_Vw_vadd_VwVw(back, Q6_V_vmux_QVV(rev,one,zero));
                    paired = Q6_Vw_vadd_VwVw(paired, Q6_V_vmux_QVV(both,one,zero));
                }
                // No brightness bin can exceed the total number of hits.
                // Keep the prior nonzero forward test, then apply trial's
                // final cutoff to the upper bounds, including the runner.
                V total = Q6_Vw_vadd_VwVw(forward,back);
                auto full = Q6_Q_vcmp_gt_VwVw(total, Q6_V_vsplat_R(seen-1));
                auto common_hit = Q6_Q_vcmp_gt_VwVw(paired, Q6_V_vsplat_R((seen-1)/4));
                auto keep = Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(forward,zero),Q6_Q_or_QQ(full,common_hit));
                V possible = Q6_V_vmux_QVV(keep,bits,zero);
                for (int k = 64; k >= 4; k /= 2)
                    possible = Q6_V_vor_VV(possible, Q6_V_vror_VR(possible,k));
                for (uint32_t m = uint32_t(Q6_R_vextract_VR(possible,0)); m; m &= m-1)
                    trial(__builtin_ctz(m)-extent,y);
                trial(extent,y);
            }
#else
            for (int y = -extent; y <= extent; y++)
                for (int x = -extent; x <= extent; x++) trial(x, y);
#endif
            const int distance = high(diff(dx, 0), diff(dy, 0));
            if (distance == 0 || 4 * distance * n > 3 * speed[c]) return;
            // A strip crossing a real overlay can lose some anchors.
            // At least five of eight votes must then agree twice at
            // the same locations and beat every competing pair.
            bool directional = 2 * best >= 3 * seen && 2 * (best - second) >= seen;
            bool paired = distance > 1 && 8 * common >= 5 * seen && 4 * (common - runner) >= seen;
            if (!directional && !paired) return;
            retry_x = int8_t(dx);
            retry_y = int8_t(dy);
        }
        void follow_rigid(int c) {
            if (!retry_x && !retry_y) return;
            const auto x = vx[c], y = vy[c];
            const bool previous = confirmed[c];
            vx[c] = int16_t(retry_x * 16);
            vy[c] = int16_t(retry_y * 16);
            confirmed[c] = false;
            verify(c, 8, true);
            if (!precise[c] && overlay) verify(c, 8, true, true);
            if (!precise[c]) {
                vx[c] = x; vy[c] = y;
                confirmed[c] = previous;
            }
        }
        // A still match on the low-resolution grid is only a proposal.
        // At the sampled high-gradient points, test both directions at
        // full resolution. Compare with the camera where it can see the
        // other frame. At a wide turn often only one camera ray lands.
        void verify(int c, int limit, bool strict = false, bool screened = false) {
            const int n = pt_n[c];
            if (n < 12 || (!strict && 4 * core[c] < area[c])) return;
            const int dx = rnd(vx[c], 16), dy = rnd(vy[c], 16);
            int matched = 0, better = 0, seen = 0, object = 0, camera = 0;
            const bool large = diff(dx, 0) > 4 || diff(dy, 0) > 4;
            int brightness[17]{};
            int testing = n;
            for (int k = 0; k < n; k++) {
                const int x = pt_u[c][k] * 4 + 2, y = pt_v[c][k] * 4 + 2;
                // A small stationary graphic may cover an anchor or
                // one of its two donors. A retry can set these aside,
                // but must still explain half of all original points.
                if (screened && (overlay->includes(x, y) || overlay->includes(x + dx, y + dy) ||
                                 overlay->includes(x - dx, y - dy))) {
                    testing--;
                    continue;
                }
                const int tx = x / 32, ty = y / 32;
                auto error = [&](bool reverse, int u, int v) {
                    if (unsigned(x + u) >= W || unsigned(y + v) >= H) return -1;
                    auto p = (reverse ? source.b : source.a) + y * pitch + 4 * x;
                    auto q = (reverse ? source.a : source.b) + (y + v) * pitch + 4 * (x + u);
                    return low(128, diff(p[0], q[0]) + diff(p[1], q[1]) + diff(p[2], q[2]));
                };
                int a = error(false, dx, dy), b = error(true, -dx, -dy);
                if (a < 0 || b < 0) continue;
                matched += a <= 24 && b <= 24;
                if ((large || strict) && a <= 24 && b <= 24) {
                    // Demand a common RGB shift, including zero, before
                    // using this motion to resolve a camera disocclusion.
                    auto p = source.a + y * pitch + 4 * x;
                    auto q = source.b + (y + dy) * pitch + 4 * (x + dx);
                    int d = q[0] - p[0];
                    if (diff(d, 0) <= 8 && d == q[1] - p[1] && d == q[2] - p[2]) {
                        auto r = source.a + (y - dy) * pitch + 4 * (x - dx);
                        auto t = source.b + y * pitch + 4 * x;
                        if (!strict || (d == t[0] - r[0] && d == t[1] - r[1] && d == t[2] - r[2]))
                            brightness[d + 8]++;
                    }
                }
                int early = error(false, (self->fwd_x[ty][tx] + 1) >> 1, (self->fwd_y[ty][tx] + 1) >> 1);
                int late = error(true, (self->bwd_x[ty][tx] + 1) >> 1, (self->bwd_y[ty][tx] + 1) >> 1);
                if (early < 0 && late < 0) continue;
                if (early >= 0) { object += a; camera += early; }
                if (late >= 0) { object += b; camera += late; }
                better += (early < 0 || a + 4 < early) && (late < 0 || b + 4 < late);
                seen++;
            }
            // A clipped fit needs direct agreement at three quarters of
            // the probes. Away from the limit, allow lower support only
            // for a filled shape that wins by a wide margin.
            const bool clipped = high(diff(vx[c], 0), diff(vy[c], 0)) >= 8 * (limit - 1);
            if (2 * seen < n || 5 * better < 3 * seen || 2 * object >= camera) return;
            if (clipped && 4 * matched < 3 * testing) return;
            confirmed[c] = 3 * matched >= 2 * testing ||
                           (2 * matched >= n && 2 * core[c] >= area[c] && 3 * object < camera);
            if ((large || strict) && confirmed[c]) for (int i = 0; i < 17; i++)
                if (3 * brightness[i] >= 2 * testing && 2 * brightness[i] >= n) {
                    precise[c] = true;
                    this->brightness[c] = int8_t(i - 8);
                }
        }
        void bound_mask() {
            for (int v = 0; v < eh; v++) {
                auto w = words(self->mask[v]);
                int i = 0, k = ew / 8;
                while (i < k && !w[i]) i++;
                if (i == k) continue;
                while (!w[k - 1]) k--;
                left = low(left, 8 * i); right = high(right, 8 * k - 1);
                top = low(top, v); bottom = v;
            }
        }
        // The camera vote can ignore an ambiguous patch without hiding
        // a donor. For an unconfirmed fragment, check each quarter-grid
        // landing separately. The low nibble covers A and the high one B.
        // The closed-mask scratch is free after classification.
        int visibility(int u, int v, int c) const {
            uint8_t& bits = self->u.s.a[v][u];
            if (confirmed[c]) { bits = 255; return 0; }
            const int dx = vx[c] / 4, dy = vy[c] / 4;
#ifdef __hexagon__
            auto inside = [&](int x, int y) {
                return unsigned(32*u + x) < (qw - 2)*16 && unsigned(32*v + y) < (qh - 2)*16;
            };
            if (!(dx | dy) || (inside(dx, dy) && inside(-dx, -dy)))
                return paired_cost(32*u, 32*v, dx, dy, -dx, -dy, &bits);
#endif
            int cost = 0;
            bits = 0;
            for (int i = 0; i < 4; i++) {
                int x = 2 * u + (i & 1), y = 2 * v + (i >> 1);
                int l = a->row(y)[x], r = b->row(y)[x];
                if (!dx && !dy) {
                    int d = diff(l, r);
                    cost += 2 * d;
                    if (d <= 12) bits |= 17 << i;
                } else {
                    int early = diff(l, samp_q(*b, 16*x + dx, 16*y + dy));
                    int late = diff(r, samp_q(*a, 16*x - dx, 16*y - dy));
                    cost += early + late;
                    if (early <= 12) bits |= 1 << i;
                    if (late <= 12) bits |= 16 << i;
                }
            }
            return cost;
        }
        // Each call below has checked room for a complete 2×2
        // cell and its right and lower interpolation neighbors.
        static int interior(const Grid& g, int x, int y) {
            int u = x & 15, v = y & 15;
            auto p = g.y[y>>4] + edge + (x>>4);
            auto q = g.y[(y>>4)+1] + edge + (x>>4);
            int l = p[0]*(16-u) + p[1]*u;
            int r = q[0]*(16-u) + q[1]*u;
            return (l*(16-v) + r*v + 128) >> 8;
        }

#ifdef __hexagon__
        // Pack the four quarter-grid probes in raster order. The two
        // bytes in each row are always real pixels of the same cell.
        static unsigned quad(const Grid& g, int x, int y) {
            uint16_t top, bottom;
            memcpy(&top, g.y[y] + edge + x, 2);
            memcpy(&bottom, g.y[y + 1] + edge + x, 2);
            return top | (unsigned(bottom) << 16);
        }
        // A complete 2x2 footprint needs three source pixels per row.
        // Every weight fits in a byte except the identity case. The four
        // independent lanes each fit 255*256 + 128 in 16 unsigned bits.
        static unsigned shifted_quad(const Grid& g, int x16, int y16) {
            int x = x16 >> 4, y = y16 >> 4, u = x16 & 15, v = y16 & 15;
            if (!(u | v)) return quad(g, x, y);
            auto row = [&](int r) {
                auto p = g.y[y + r] + edge + x;
                uint16_t left;
                memcpy(&left, p, 2);
                return left | (unsigned(p[2]) << 16);
            };
            unsigned p = row(0), q = row(1), r = row(2);
            auto join = [](unsigned a, unsigned b) { return (a & 65535) | (b << 16); };
            auto add = [](int64_t sum, unsigned patch, int weight) {
                return Q6_P_vmpybuacc_RR(sum, patch, Q6_R_vsplatb_R(weight));
            };
            int64_t sum = add(0x0080008000800080LL, join(p, q), (16-u)*(16-v));
            sum = add(sum, join(p>>8, q>>8), u*(16-v));
            sum = add(sum, join(q, r), (16-u)*v);
            sum = add(sum, join(q>>8, r>>8), u*v);
            return unsigned(Q6_R_vtrunohb_P(sum));
        }
        int paired_cost(int x, int y, int ax, int ay, int bx, int by, uint8_t* bits) const {
            unsigned left = quad(*a, x>>4, y>>4), right = quad(*b, x>>4, y>>4);
            int64_t before = Q6_P_combine_RR(right, left);
            int64_t after;
            if (ax | ay | bx | by) {
                unsigned early = shifted_quad(*b, x+ax, y+ay);
                unsigned late = shifted_quad(*a, x+bx, y+by);
                after = Q6_P_combine_RR(late, early);
            } else {
                after = Q6_P_combine_RR(left, right);
            }
            if (bits) *bits = uint8_t(Q6_p_vcmpb_gtu_PP(Q6_P_vsplatb_R(13),
                                             Q6_P_vabsdiffub_PP(before, after)));
            int64_t pair = Q6_P_vrsadub_PP(before, after);
            return int(pair) + int(pair >> 32);
        }
#endif
        // A weak fragment may include a real moving edge of the scene.
        // Veto its paint only when both camera footprints are in bounds
        // and explain the cell more than twice as well as the object.
        bool camera_wins(int u, int v, int object) const {
            if (object < 8 * 8) return false;
            int tx = u / 4, ty = v / 4;
            int ax = 2 * self->fwd_x[ty][tx], ay = 2 * self->fwd_y[ty][tx];
            int bx = 2 * self->bwd_x[ty][tx], by = 2 * self->bwd_y[ty][tx];
            auto inside = [&](int x, int y) {
                return unsigned(32*u + x) < (qw - 2)*16 && unsigned(32*v + y) < (qh - 2)*16;
            };
            if (!inside(ax, ay) || !inside(bx, by)) return false;
#ifdef __hexagon__
            return 2 * paired_cost(32*u, 32*v, ax, ay, bx, by, nullptr) < object;
#else
            int camera = 0;
            for (int i = 0; i < 4; i++) {
                int x = 2 * u + (i & 1), y = 2 * v + (i >> 1);
                camera += diff(a->row(y)[x], interior(*b, 16*x + ax, 16*y + ay));
                camera += diff(b->row(y)[x], interior(*a, 16*x + bx, 16*y + by));
                if (2 * camera >= object) return false;
            }
            return true;
#endif
        }
        // A perspective turn changes displacement within a 32px tile.
        // For a moving but unverified fragment, compare against the
        // camera at this cell instead of relying on the far corner.
        // Keep the visibility bits. This veto only withdraws repaint.
        bool local_camera_wins(int u, int v, int object, int c) const {
            // Do not generalize from a sparsely sampled large component.
            // A pixel of drift can still be a stationary graphic.
            if (!projected || area[c] > max_pts || object < 8 * 8 ||
                high(diff(vx[c], 0), diff(vy[c], 0)) <= 16) return false;
            if (overlay && overlay->region(u * 8, v * 8, true)) return false;
            const int tx = u / 4, ty = v / 4, fx = u & 3, fy = v & 3;
            auto at = [&](const int m[ny + 1][nx + 1]) {
                int top = (4 - fx) * m[ty][tx] + fx * m[ty][tx + 1];
                int bottom = (4 - fx) * m[ty + 1][tx] + fx * m[ty + 1][tx + 1];
                // Corners in half pixels to sixteenths of a quarter cell.
                return ((4 - fy) * top + fy * bottom + 4) >> 3;
            };
            int ax = at(self->fwd_x), ay = at(self->fwd_y);
            int bx = at(self->bwd_x), by = at(self->bwd_y);
            const int dx = vx[c] / 4, dy = vy[c] / 4;
            auto inside = [&](int x, int y) {
                return unsigned(32*u + x) < (qw - 2)*16 && unsigned(32*v + y) < (qh - 2)*16;
            };
            if (!inside(ax, ay) || !inside(bx, by) || !inside(dx, dy) || !inside(-dx, -dy))
                return false;
            int camera = 0, wins = 0;
            for (int i = 0; i < 4; i++) {
                int x = 2 * u + (i & 1), y = 2 * v + (i >> 1);
                int l = a->row(y)[x], r = b->row(y)[x];
                int early = diff(l, interior(*b, 16*x + ax, 16*y + ay));
                int late = diff(r, interior(*a, 16*x + bx, 16*y + by));
                camera += early + late;
                if (3 * camera >= 2 * object) return false;
                wins += early + 1 < diff(l, interior(*b, 16*x + dx, 16*y + dy));
                wins += late + 1 < diff(r, interior(*a, 16*x - dx, 16*y - dy));
            }
            if (wins < 4) return false;
            // Endpoint matches can straddle a reveal. Keep the normal
            // pixel test when a quiet sample supports the object in
            // both directions but the projected midpoint donors lie
            // well on opposite sides of the observed colors.
            int bits = self->u.s.a[v][u];
            int both = bits & (bits >> 4);
            for (int i = 0; i < 4; i++) if (both & (1 << i)) {
                int x = 2 * u + (i & 1), y = 2 * v + (i >> 1);
                int l = a->row(y)[x], r = b->row(y)[x];
                if (diff(l, r) > 12) continue;
                int early = samp_q(*a, 16*x + ((bx+1)>>1), 16*y + ((by+1)>>1));
                int late = samp_q(*b, 16*x + ((ax+1)>>1), 16*y + ((ay+1)>>1));
                if (low(early, late) + 32 <= low(l, r) &&
                    high(early, late) >= high(l, r) + 32) return false;
            }
            return true;
        }
        // Test the sign of a repeated edge even when the 16x32 word
        // detector misses a small glyph. Require one stable endpoint
        // of the edge and enough contrast on both frames.
        uint8_t ink(int u, int v) const {
            int peak = 0;
            for (int i = 0; i < 4; i++) {
                int x = 2*u + (i & 1), y = 2*v + (i >> 1);
                int l = a->row(y)[x], r = b->row(y)[x];
                if (diff(l, r) > 12) continue;
                auto test = [&](int x, int y) {
                    int p = l - a->row(y)[x], q = r - b->row(y)[x];
                    peak = high(peak, high(low(p, q), low(-p, -q)));
                };
                test(x - 1, y); test(x + 1, y);
                test(x, y - 1); test(x, y + 1);
                if (peak >= 56) return stroke | strong;
            }
            return peak >= 32 ? stroke : 0;
        }
        // A thin rail can move a whole period between pictures and
        // appear stationary. Look for two parallel ridges on both
        // quarter grids. At least one point of the first must stay
        // stable, while both points of the second change brightness.
        // Require the same pair to continue through a neighboring
        // cell. Never extrapolate a clipped edge or override ink.
        bool repeated_ridge(int u, int v) const {
            for (int axis = 0; axis < 2; axis++) {
                auto ridge = [&](int pos, bool anchor, int along = 0) {
                    int x = u * 2 + (axis ? along : pos);
                    int y = v * 2 + (axis ? pos : along);
                    if (axis ? (x < 0 || x >= qw - 1) : (y < 0 || y >= qh - 1)) return 0;
                    if (axis ? (y < 1 || y >= qh - 1) : (x < 1 || x >= qw - 1)) return 0;
                    int sign = 0;
                    bool stable = false;
                    for (int line = 0; line < 2; line++) {
                        int i = x + axis * line, j = y + (1 - axis) * line;
                        int l = a->row(j)[i], r = b->row(j)[i];
                        stable |= diff(l, r) <= 12;
                        auto side = [&](const Grid& g, int dir) {
                            return g.row(j + axis * dir)[i + (1 - axis) * dir];
                        };
                        int d = l - side(*a, -1);
                        if (!line) sign = d < 0 ? -1 : 1;
                        if (sign * d < 24 || sign * (l - side(*a, 1)) < 24 ||
                            sign * (r - side(*b, -1)) < 24 || sign * (r - side(*b, 1)) < 24)
                            return 0;
                    }
                    return stable == anchor ? sign : 0;
                };
                for (int i = 0; i < 2; i++) {
                    int sign = ridge(i, true);
                    if (!sign) continue;
                    auto paired = [&](int k) {
                        if (ridge(k, false) != sign) return false;
                        auto extends = [&](int d) {
                            return ridge(i, true, d) == sign && ridge(k, false, d) == sign;
                        };
                        return extends(-2) || extends(2);
                    };
                    for (int d = 2; d <= 4; d++)
                        if (paired(i - d) || paired(i + d)) return true;
                }
            }
            return false;
        }
        // An apparently stationary rim or border can also be the last line of
        // a moving grating. Require two more ridges on the same side
        // in one view, both completely absent in the other, and camera
        // motion across at least two periods in both directions.
        // Keep the stroke when the central line itself stays fixed.
        bool grating(int u, int v) const {
            int tx = u / 4, ty = v / 4;
            for (int axis = 0; axis < 2; axis++) {
                int f = axis ? self->fwd_y[ty][tx] : self->fwd_x[ty][tx];
                int r = axis ? self->bwd_y[ty][tx] : self->bwd_x[ty][tx];
                if (!((f >= 32 && r <= -32) || (f <= -32 && r >= 32))) continue;
                const int width = axis ? qh : qw, height = axis ? qw : qh;
                auto at = [&](const Grid& g, int x, int y) {
                    return axis ? g.row(x)[y] : g.row(y)[x];
                };
                for (int i = 0; i < 2; i++) {
                    int x = 2 * (axis ? v : u) + i, y = 2 * (axis ? u : v);
                    if (x < 1 || x >= width - 1) continue;
                    int sign = at(*a, x, y) < at(*a, x-1, y) ? -1 : 1;
                    auto ridge = [&](const Grid& g, int p, int q) {
                        int mid = at(g, p, q);
                        return sign * (mid - at(g, p-1, q)) >= 24 &&
                               sign * (mid - at(g, p+1, q)) >= 24;
                    };
                    if (!ridge(*a, x, y) || !ridge(*b, x, y)) continue;
                    for (int first = y-2; first <= y; first += 2) {
                        if (first < 0 || first+4 > height) continue;
                        auto both = [&](int q) {
                            return diff(at(*a, x, q), at(*b, x, q)) >= 8 &&
                                   ridge(*a, x, q) && ridge(*b, x, q);
                        };
                        if (!both(first) || !both(first+1) || !both(first+2) || !both(first+3)) continue;
                        for (int d = -2; d <= 2; d += 4) {
                            if (x+2*d < 1 || x+2*d >= width-1) continue;
                            auto side = [&](const Grid& g) {
                                int n = 0;
                                for (int k = first; k < first+4; k++)
                                    n += ridge(g, x+d, k) + ridge(g, x+2*d, k);
                                return n;
                            };
                            int p = side(*a);
                            if ((p == 0 || p == 8) && side(*b) == 8-p) return true;
                        }
                    }
                }
            }
            return false;
        }
        // The repeated edge can still belong to a changing screen
        // graphic. Demand a lower camera error at full resolution in
        // both directions on a majority of independent RGB samples.
        bool moving_grating(int u, int v) const {
            if (source.first_row || !source.a || !source.b) return false;
            int tx = u / 4, ty = v / 4, x = 2 * (u & 3) + 1, y = 2 * (v & 3) + 1;
            auto shift = [&](const int m[ny+1][nx+1]) {
                int top = (8-x) * m[ty][tx] + x * m[ty][tx+1];
                int bottom = (8-x) * m[ty+1][tx] + x * m[ty+1][tx+1];
                // Half pixels at corners to sixteenths at this cell.
                return ((8-y) * top + y * bottom + 4) >> 3;
            };
            auto fits = [&](int dx, int dy) {
                return unsigned(8*u + (dx >> 4)) < W-8 && unsigned(8*v + (dy >> 4)) < H-8;
            };
            int ax = shift(self->fwd_x), ay = shift(self->fwd_y);
            int bx = shift(self->bwd_x), by = shift(self->bwd_y);
            if (!fits(ax, ay) || !fits(bx, by)) return false;
            int object = 0, camera = 0, wins = 0;
            for (int i = 0; i < 16; i++) {
                int at = 4 * (8*u + 2*(i&3) + 1) + pitch * (8*v + 2*(i>>2) + 1);
                auto cost = [&](const uint8_t* ref, const uint8_t* src, int dx, int dy) {
                    const auto* p = src + (at + 4 * (dx >> 4) + pitch * (dy >> 4));
                    auto mix = [](int a, int b, int w) { return (a*(16-w) + b*w + 8) >> 4; };
                    int loss = 0;
                    for (int k = 0; k < 3; k++) {
                        int l = mix(p[k], p[k+4], dx&15);
                        int r = mix(p[k+pitch], p[k+pitch+4], dx&15);
                        loss += diff(ref[at+k], mix(l, r, dy&15));
                    }
                    return low(loss, 128);
                };
                // The unshifted tap can be on the last scanline.
                // It does not have a bilinear neighborhood there.
                int still = 0;
                for (int k = 0; k < 3; k++) still += diff(source.a[at+k], source.b[at+k]);
                still = low(still, 128);
                int early = cost(source.a, source.b, ax, ay);
                int late = cost(source.b, source.a, bx, by);
                object += 2 * still;
                camera += early + late;
                wins += high(early, late) + 4 < still;
            }
            return wins > 8 && 4 * camera < 3 * object;
        }
        // An uneven silhouette can have holes. Inside the bounds of a
        // verified integer fit only, independently test any missing cell.
        // Stationary colors and detected overlays cannot count as support.
        bool recover(int u, int v) const {
            int left = u * 8, top = v * 8;
            if (left < 16 || top < 16 || left + 24 > W || top + 24 > H) return false;
            if (overlay && overlay->region(left, top, true)) return false;
            int motion = 4 * self->reveal_x + pitch * self->reveal_y;
            int shift = brightness[precise_id];
            auto matches = [&](const uint8_t* a, const uint8_t* b) {
                return b[0] - a[0] == shift && b[1] - a[1] == shift && b[2] - a[2] == shift;
            };
            int valid = 0;
            for (int k = 0; k < 4; k++) {
                int at = 4 * (left + 2 + 4 * (k & 1)) + pitch * (top + 2 + 4 * (k >> 1));
                auto a = source.a + at, b = source.b + at;
                if (diff(a[0], b[0]) + diff(a[1], b[1]) + diff(a[2], b[2]) >= 12 &&
                    (matches(a, b + motion) || matches(a - motion, b))) valid++;
                if (valid + 3 - k < 3) return false;
            }
            return valid >= 3;
        }
        static void tiles(void* opaque, int ty, int) {
            typedef uint32_t __attribute__((may_alias)) Four;
            auto& s = *static_cast<Sway*>(opaque);
            auto& f = *s.self;
            memset(f.tile_fg[ty], 0, sizeof(f.tile_fg[ty]));
            memset(f.tile_halo[ty], 0, sizeof(f.tile_halo[ty]));
            memset(f.vx16[ty], 0, sizeof(f.vx16[ty]));
            memset(f.vy16[ty], 0, sizeof(f.vy16[ty]));
            const int v0 = ty * 4, v1 = low(eh, v0 + 4);
            for (int tx = 0; tx < nx; tx++) {
                const int u0 = tx * 4, u1 = low(ew, u0 + 4);
                static_assert(nx * 4 == ew);
                uint32_t any = 0;
                uint8_t dom = 0;
                for (int v = v0; v < v1; v++) {
                    any |= *reinterpret_cast<const Four*>(f.mask[v] + u0);
                    const uint32_t ids = *reinterpret_cast<const Four*>(f.comp[v] + u0);
                    if (!dom && ids) dom = f.comp[v][u0 + (__builtin_ctz(ids) >> 3)];
                }
                bool filled = false;
                if (s.precise_id && u0 <= s.right + 4 && u1 > s.left - 4 &&
                    v0 <= s.bottom + 4 && v1 > s.top - 4) {
                    for (int v = v0; v < v1; v++) for (int u = u0; u < u1; u++) {
                        auto& dst = f.u.s.b[v][u];
                        dst = f.mask[v][u];
                        if (!dst && s.recover(u, v)) { dst = recovered; filled = true; }
                    }
                    if (filled) dom = uint8_t(s.precise_id);
                }
                if (any || filled) {
                    f.tile_fg[ty][tx] = filled ? screened : 1;
                    // For border-only tiles (mask==1, comp==0), look at 1-cell dilated neighbor for component sway
                    if (!dom) {
                        for (int v = high(0, v0 - 1); v < low(eh, v1 + 1) && !dom; v++)
                            for (int u = high(0, u0 - 1); u < low(ew, u1 + 1); u++)
                                if (f.comp[v][u]) { dom = f.comp[v][u]; break; }
                    }
                    f.vx16[ty][tx] = s.vx[dom];
                    f.vy16[ty][tx] = s.vy[dom];
                    if (s.overlay && (f.paint_only || (dom && s.precise[dom]))) {
                        // The moving fit is new evidence. Withhold paint
                        // on quiet screen detail, including faint rims.
                        f.tile_fg[ty][tx] = screened;
                        for (int v = v0; v < v1; v++) {
                            if (!filled) memcpy(f.u.s.b[v] + u0, f.mask[v] + u0, 4);
                            for (int u = u0; u < u1; u++)
                                if (f.mask[v][u] && s.overlay->region(u*8, v*8, true))
                                    f.u.s.b[v][u] |= guard | (s.ink(u, v) & strong);
                        }
                    }
                    if (!f.paint_only) {
                        const bool screen = dom && !s.confirmed[dom];
                        bool stationary = s.overlay && !s.vx[dom] && !s.vy[dom];
                        if (screen || stationary) f.tile_fg[ty][tx] = screened;
                        for (int v = v0; v < v1; v++) {
                            if (screen || stationary) memcpy(f.u.s.b[v] + u0, f.mask[v] + u0, 4);
                            for (int u = u0; u < u1; u++) {
                                if (!f.mask[v][u]) continue;
                                int c = f.comp[v][u];
                                if (!c && !screen && !stationary) continue;
                                int cost = c || screen ? s.visibility(u, v, c ? c : dom) : 0;
                                const bool veto = screen && (!c || c == dom) &&
                                    (s.camera_wins(u, v, cost) || s.local_camera_wins(u, v, cost, dom));
                                if (veto) f.u.s.b[v][u] = 0;
                                else if (stationary) {
                                    uint8_t cue = s.ink(u, v);
                                    if (((cue == stroke && f.mask[v][u] == 1 && s.repeated_ridge(u, v)) ||
                                         (cue == (stroke | strong) && f.mask[v][u] <= 2 &&
                                          s.grating(u, v) && s.moving_grating(u, v))) &&
                                        !s.overlay->region(u * 8, v * 8, true))
                                        cue = 0;
                                    f.u.s.b[v][u] |= cue;
                                }
                            }
                        }
                    }
                }

                if (f.paint_only && !f.reveals()) continue;
                // Check if midpoint camera taps from this tile hit the foreground mask
                int mx = (f.fwd_x[ty][tx] + f.fwd_x[ty][tx + 1] + f.fwd_x[ty + 1][tx] + f.fwd_x[ty + 1][tx + 1]) >> 3;
                int my = (f.fwd_y[ty][tx] + f.fwd_y[ty][tx + 1] + f.fwd_y[ty + 1][tx] + f.fwd_y[ty + 1][tx + 1]) >> 3;
                int du = (mx + 8) >> 4, dv = (my + 8) >> 4;
                // Most tiles look at places far from any silhouette.
                auto near = [&](int x, int y) {
                    return x + 3 >= s.left && x <= s.right && y + 3 >= s.top && y <= s.bottom;
                };
                const bool before = near(u0 - du, v0 - dv), after = near(u0 + du, v0 + dv);
                if (!before && !after) continue;
                for (int v = v0; v < v1 && !f.tile_halo[ty][tx]; v += 2) {
                    for (int u = u0; u < u1; u += 2) {
                        int au = u - du, av = v - dv, bu = u + du, bv = v + dv;
                        if ((before && unsigned(au) < ew && unsigned(av) < eh && f.mask[av][au]) ||
                            (after && unsigned(bu) < ew && unsigned(bv) < eh && f.mask[bv][bu])) {
                            f.tile_halo[ty][tx] = 1;
                            break;
                        }
                    }
                }
            }
        }
    };

    template<class ProjectType, class ViewModel>
    struct CornerCtx {
        Foreground* self;
        const ViewModel* model;
        bool shared_angles=false;
        static void work(void* opaque, int index, int) {
            auto& ctx = *static_cast<CornerCtx*>(opaque);
            auto& f = *ctx.self;
            const auto& model = *ctx.model;
            // All grid corners use the same endpoint times. Compute
            // both angles once and keep the backward ray clamp used
            // by Step::tap for a very wide view.
            const bool rotate = ctx.shared_angles && model.rotation.bend &&
                model.shape != ViewModel::Panini && model.shape != ViewModel::Equidistant;
            typename ViewModel::Interval forward{}, reverse{};
            if (rotate) {
                forward = model.rotation.at(1.f);
                reverse = model.rotation.at(-1.f);
            }
            int ty0 = (index * (ny + 1)) / jobs;
            int ty1 = ((index + 1) * (ny + 1)) / jobs;
            for (int ty = ty0; ty < ty1; ty++) {
                int py = low(H, ty * 32);
                float cy = ProjectType::coord(py - H / 2);
                for (int tx = 0; tx <= nx; tx++) {
                    int px = low(W, tx * 32);
                    float cx = ProjectType::coord(px - W / 2);
                    typename ProjectType::Step st{cx, cy, model};
                    auto tf = rotate ? st.travel(0, forward) : st.tap(0, 1.f);
                    auto tb = rotate ? st.travel(0, reverse) : st.tap(0, -1.f);
                    if (rotate && model.twist) {
                        auto clip=[](int n){return low(32767,high(-32768,n));};
                        tb = {0, clip(16 * tb.x + tb.fx), clip(16 * tb.y + tb.fy)};
                    }
                    f.fwd_x[ty][tx] = (16 * tf.x + tf.fx) >> 3;
                    f.fwd_y[ty][tx] = (16 * tf.y + tf.fy) >> 3;
                    f.bwd_x[ty][tx] = (16 * tb.x + tb.fx) >> 3;
                    f.bwd_y[ty][tx] = (16 * tb.y + tb.fy) >> 3;
                }
            }
        }
    };

    template<class ProjectType, class ViewType, class Run>
    static int prepare(Foreground& f, const Job& j, const Eighth* levels, const ViewType& view,
                       Run run, const fixed::Overlay* graphic = nullptr, bool projected = false) {
        f.active = f.paint_only = f.rejected = false;
        f.reveal_x = f.reveal_y = 0;
        if (!levels || !view.valid || !view.guide) return 0;

        using ModelT = decltype(view.model);
        CornerCtx<ProjectType, ModelT> cctx{&f, &view.model, j.mode==70 && !j.schedule.partial};
        int rc = run(CornerCtx<ProjectType, ModelT>::work, &cctx, jobs);
        if (rc) return rc;

        BandCtx ctx{&f, &j, levels, {0, 0, 0, 0}};
        rc = run(scan_band, &ctx, jobs);
        if (rc) return rc;
        rc = run(seed_band, &ctx, jobs);
        if (rc) return rc;

        int seed_cnt = ctx.counts[0] + ctx.counts[1] + ctx.counts[2] + ctx.counts[3];
        if (seed_cnt < min_seeds) return 0;

        rc = run(grow_band, &ctx, jobs);
        if (rc) return rc;
#ifndef __hexagon__
        memcpy(f.mask, f.comp, sizeof(f.mask));
        memcpy(f.u.s.a, f.mask, sizeof(f.mask));
#endif
        rc = run(bridge_band, &ctx, bridge_tasks);
        if (rc) return rc;
#ifdef __hexagon__
        rc = run(close_band, &ctx, jobs);
        if (rc) return rc;
#else
        join_bridges(f);
        rc = run(morph_band<true, false>, &ctx, jobs);
        if (rc) return rc;
        rc = run(morph_band<false, false>, &ctx, jobs);
        if (rc) return rc;

        // Pack bit0=closed, bit1=seed into f.mask so u.labels can reuse u.s.{a,b}
        // Every cell of both is 0 or 1.
        for (int v = 0; v < eh; v++)
            for (int i = 0; i < ew / 8; i++)
                words(f.mask[v])[i] = words(f.u.s.a[v])[i] | words(f.mask[v])[i] << 1;
#endif
        // A horizontal run is a single connected component before
        // it joins any touching runs in the previous row.
        uint16_t next_lbl = f.label_runs();

        // Assign compact component IDs (1..max_comps) to kept components
        int n_comps = 0;
        uint16_t comp_root[max_comps + 1]{};
        f.uf_keep[0] = 0;
        for (uint16_t i = 1; i < next_lbl; i++) {
            uint16_t r = f.uf_find(i);
            if (f.uf_size[r] >= min_cells && f.uf_seeds[r] >= min_seeds) {
                uint8_t cid = 0;
                for (int c = 1; c <= n_comps; c++) {
                    if (comp_root[c] == r) { cid = uint8_t(c); break; }
                }
                if (!cid) {
                    if (n_comps < max_comps) {
                        cid = uint8_t(++n_comps);
                        comp_root[cid] = r;
                    } else {
                        cid = uint8_t(max_comps);
                    }
                }
                f.uf_keep[i] = cid;
            } else {
                f.uf_keep[i] = 0;
            }
        }
        Sway sway{&f, j};
        int kept = sway.assign();
        if (kept < min_cells || kept > (ew * eh) / 3) return 0;

        rc = run(classify_band, &ctx, jobs);
        if (rc) return rc;

        // The classification barrier leaves the runs in row order
        // until this single gather is complete. Visibility can then
        // reclaim the same storage.
        sway.overlay = graphic;
        sway.projected = projected;
        sway.collect(n_comps);
        int selected = sway.largest(n_comps);
        if (selected && 3 * sway.area[selected] >= kept) sway.retry_id = selected;
        const bool dominant = selected && 3 * sway.area[selected] >= 2 * kept;
        sway.dominant = dominant;
        rc = run(Sway::fit, &sway, n_comps);
        if (rc) return rc;
        // A small HUD component cannot vouch for unrelated fragments.
        // Keep the ordinary camera vote unless verified objects cover
        // half the proposed mask, or a third even after erosion.
        int anchored = 0, solid = 0;
        for (int c = 1; c <= n_comps; c++) if (sway.confirmed[c]) {
            anchored += sway.area[c];
            solid += sway.core[c];
        }
        const bool weak = 2 * anchored < kept && 3 * solid < kept;
        const bool decline = weak && (!selected || 3 * sway.area[selected] < kept || sway.confirmed[selected]);
        if (!decline && weak && dominant) sway.follow_edge(selected);
        if (!decline && (weak || dominant) && !sway.precise[selected]) sway.follow_rigid(selected);
        if (weak || (sway.precise[selected] &&
            high(diff(sway.vx[selected], 0), diff(sway.vy[selected], 0)) > 4 * 16)) {
            const bool stationary = decline || !sway.confirmed[selected];
            if (stationary) {
                // A screen strip may recover endpoint colors inside its
                // own silhouette. Never use it to suppress a donor, change
                // a projection vote or extend an existing overlay.
                selected = projected && weak && !graphic ? sway.still_strip(n_comps) : 0;
                if (!selected) { f.rejected = true; return 0; }
                f.paint_only = true;
            } else {
                f.paint_only = high(diff(sway.vx[selected], 0), diff(sway.vy[selected], 0)) > 4 * 16;
                if (f.paint_only && sway.precise[selected]) {
                    f.reveal_x = int8_t(sway.vx[selected] / 16);
                    f.reveal_y = int8_t(sway.vy[selected] / 16);
                    sway.precise_id = selected;
                }
            }
            // Do not use the new evidence for neighboring components.
            // Their parts of the outer band must also disappear.
            if (n_comps > 1 || stationary) for (int v = 0; v < eh; v++) each(f.mask[v], [&](int u) {
                if (f.comp[v][u] == selected) return;
                f.comp[v][u] = 0;
                if (!stationary && f.mask[v][u] == 1) {
                    for (int y = high(0, v - 1); y <= low(eh - 1, v + 1); y++)
                        for (int x = high(0, u - 1); x <= low(ew - 1, u + 1); x++)
                            if (f.comp[y][x] == selected) return;
                }
                f.mask[v][u] = 0;
            });
        }
        // Populate tile_fg, tile_halo, vx16, vy16 from eighth-res mask and per-component sway
        if (!f.paint_only || f.reveals()) sway.bound_mask();
        rc = run(Sway::tiles, &sway, ny);
        if (rc) return rc;
        if (!f.paint_only) f.spread_tiles(graphic);
        f.active = true;
        return 0;
    }

#ifdef __hexagon__
    struct alignas(128) Lanes {
        uint32_t bit[32]{};
        constexpr Lanes() { for (int i = 0; i < 32; i++) bit[i] = 1u << i; }
    };
    static const Lanes& lanes() {
        static constexpr Lanes table{};
        return table;
    }
    static HVX_VectorPred mask_pred(uint32_t m) {
        V b = *reinterpret_cast<const V*>(lanes().bit);
        return Q6_Q_vcmp_eq_VwVw(Q6_V_vand_VV(Q6_V_vsplat_R(int(m)), b), b);
    }
    // At full resolution a repeated RGB edge must use the same
    // neighbor in both frames. The alpha byte is not edge evidence.
    // Use the original pictures, since a cached window can end here.
    static __attribute__((noinline)) V edge_strength(const Job& j, int x, int y, V a, V b) {
        const uint8_t* l = j.a + (y - j.first_row) * pitch;
        const uint8_t* r = j.b + (y - j.first_row) * pitch;
        auto test = [&](V p, V q) {
            V pos = Q6_Vub_vmin_VubVub(Q6_Vub_vsub_VubVub_sat(a,p), Q6_Vub_vsub_VubVub_sat(b,q));
            V neg = Q6_Vub_vmin_VubVub(Q6_Vub_vsub_VubVub_sat(p,a), Q6_Vub_vsub_VubVub_sat(q,b));
            V v = Q6_Vub_vmax_VubVub(pos, neg);
            V rg = Q6_Vub_vmin_VubVub(v, Q6_V_vror_VR(v, 1));
            return Q6_Vub_vmin_VubVub(rg, Q6_V_vror_VR(v, 2));
        };
        int at = 4*x;
        V left = test(slice<pitch>(l, at-4), slice<pitch>(r, at-4));
        V right = test(slice<pitch>(l, at+4), slice<pitch>(r, at+4));
        if (!x) left = Q6_V_vmux_QVV(Q6_Q_vsetq_R(4), Q6_V_vzero(), left);
        if (x+32 == W) right = Q6_V_vmux_QVV(Q6_Q_vsetq_R(124), right, Q6_V_vzero());
        V v = Q6_Vub_vmax_VubVub(left, right);
        if (y) v = Q6_Vub_vmax_VubVub(v, test(load(l+at-pitch), load(r+at-pitch)));
        if (y+1 < H) v = Q6_Vub_vmax_VubVub(v, test(load(l+at+pitch), load(r+at+pitch)));
        return Q6_V_vand_VV(v, Q6_V_vsplat_R(255));
    }
#else
    static int edge_strength(const Job& j, int x, int y) {
        int at = (y - j.first_row) * pitch + 4*x;
        auto l = j.a + at, r = j.b + at;
        int peak = 0;
        auto test = [&](int step) {
            int score = 255;
            for (int c = 0; c < 3; c++) {
                int p = l[c] - l[c+step], q = r[c] - r[c+step];
                score = low(score, high(low(p, q), low(-p, -q)));
            }
            peak = high(peak, score);
        };
        if (x) test(-4);
        if (x+1 < W) test(4);
        if (y) test(-pitch);
        if (y+1 < H) test(pitch);
        return peak;
    }
#endif

    // A stationary foreground can entirely replace an eight-line
    // strip. Only use the cheap background when every channel group
    // passes the unconditional core or rim test. A guard can still
    // veto the replacement and must disable this shortcut. The normal
    // paint pass follows the fixed-panel pass and remains authoritative.
    bool covered(const Job& j,int tx,int y)const{
        int row=y/32;
        if(!tile_fg[row][tx] || vx16[row][tx] || vy16[row][tx])return false;
        auto bits=(tile_fg[row][tx]==screened?u.s.b:mask)[y/8]+4*tx;
        int limit=36;
        for(int k=0;k<4;k++){
            if((bits[k]&(guard|6))!=2)return false;
            if(!(bits[k]&1))limit=18;
        }
        int start=(y-j.first_row)*pitch+tx*128;
#ifdef __hexagon__
        V peak=Q6_V_vzero();
        for(int i=0;i<8;i++){
            int at=start+i*pitch;
            peak=Q6_Vw_vmax_VwVw(peak,sad(load(j.a+at),load(j.b+at)));
        }
        for(int d=64;d>=4;d/=2)peak=Q6_Vw_vmax_VwVw(peak,Q6_V_vror_VR(peak,d));
        if(Q6_R_vextract_VR(peak,0)>limit)return false;
        for(int i=0;i<8;i++){
            int at=start+i*pitch;
            *reinterpret_cast<V*>(j.output(0)+at)=lerp(load(j.a+at),load(j.b+at),2);
        }
#else
        for(int i=0;i<8;i++)for(int x=0;x<128;x+=4){
            int at=start+i*pitch+x,cost=0;
            for(int c=0;c<4;c++)cost+=diff(j.a[at+c],j.b[at+c]);
            if(cost>limit)return false;
        }
        for(int i=0;i<8;i++)for(int x=0;x<128;x++){
            int at=start+i*pitch+x;
            j.output(0)[at]=lerp(j.a[at],j.b[at],2);
        }
#endif
        return true;
    }

#ifdef __hexagon__
    // An unguarded strip has the same cell class on all eight rows.
    // A signed limit of -1 excludes empty lanes even at zero cost.
    template<bool Fixed, class OffsetType>
    __attribute__((noinline)) static void paint_plain(const Job& j,int x,int row,int slot,int part,
            const OffsetType& oa,const OffsetType& ob,uint32_t core,uint32_t rim,uint32_t border){
        auto inner=mask_pred(core),middle=mask_pred(rim),outer=mask_pred(border);
        V no=Q6_V_vsplat_R(-1);
        V certain=Q6_V_vmux_QVV(inner,Q6_V_vsplat_R(36),Q6_V_vmux_QVV(middle,Q6_V_vsplat_R(18),no));
        V compare=Q6_V_vmux_QVV(inner,Q6_V_vsplat_R(64),Q6_V_vmux_QVV(middle,Q6_V_vsplat_R(36),
                                                    Q6_V_vmux_QVV(outer,Q6_V_vsplat_R(24),no)));
        V partial=Q6_V_vmux_QVV(inner,Q6_V_vsplat_R(72),Q6_V_vmux_QVV(middle,Q6_V_vsplat_R(52),no));
        auto near=[](V value,V threshold){return Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(value,threshold));};
        auto mix=[](V a,V b,int f){
            auto w=Q6_Wh_vmpa_WubRub(Q6_W_vcombine_VV(b,a),(16-f+256*f)*0x10001);
            return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(w),Q6_V_lo_W(w),4);
        };
        V top=Q6_V_vzero(),other=Q6_V_vzero();
        if constexpr(!Fixed){
            top=oa.horizontal(j.a,row);
            other=ob.horizontal(j.b,row);
        }
        for(int k=0;k<8;k++){
            int at=(row+k)*pitch+4*x;
            V a,b;
            if constexpr(Fixed){
                a=load(j.a+at);b=load(j.b+at);
            }else{
                V bottom=oa.horizontal(j.a,row+k+1);
                V next=ob.horizontal(j.b,row+k+1);
                a=mix(top,bottom,oa.fy);b=mix(other,next,ob.fy);
                top=bottom;other=next;
            }
            auto dst=reinterpret_cast<V*>(j.output(slot)+at);
            V bg=*dst,fg=lerp(a,b,part);
            V cost=sad(a,b),gap=sad(fg,bg);
            auto closer=near(add(cost,cost),add(gap,Q6_V_vsplat_R(12)));
            auto full=Q6_Q_or_QQ(near(cost,certain),Q6_Q_and_QQ(near(cost,compare),closer));
            auto soft=Q6_Q_and_QQ(near(cost,partial),near(cost,gap));
            *dst=Q6_V_vmux_QVV(full,fg,Q6_V_vmux_QVV(soft,mean(bg,fg),bg));
        }
    }
#endif

    template<int Count, class OffsetType>
    void paint_tiles(const Job& window, const Job* source, int i0, int row) const {
        if (!active) return;
        const int y0 = row * 32, y1 = low(H, y0 + 32);
        for (int tx = i0; tx < i0 + group; tx++) {
            if (!tile_fg[row][tx]) continue;
            const int x0 = tx * 32;
            const int fvx = vx16[row][tx], fvy = vy16[row][tx];
            const auto& paint_map = tile_fg[row][tx] == screened ? u.s.b : mask;
            // Each group of eight lines and every requested phase use
            // the same four cells. Decode their coverage once per tile.
            struct Cells {
                uint32_t core, rim, border, extra, strong, stroke, guard;
            } cells[4]{};
            for (int v = y0; v < y1; v += 8) {
                const uint8_t* mr = paint_map[v >> 3] + tx * 4;
                auto& b = cells[(v - y0) >> 3];
                for (int c = 0; c < 4; c++) {
                    uint32_t lanes = 0xffu << (8*c);
                    if (mr[c] & guard) b.guard |= lanes;
                    if (mr[c] & stroke) b.stroke |= lanes;
                    if (mr[c] & strong) b.strong |= lanes;
                    uint8_t mv = mr[c] & 7;
                    if (mv == 3) b.core |= lanes;
                    else if (mv == 2) b.rim |= lanes;
                    else if (mv == 1) b.border |= lanes;
                    else if (mv == recovered) b.extra |= lanes;
                }
            }
            for (int slot = 0; slot < Count; slot++) {
                const float t = window.schedule.time(Count, slot);
                const int part = phase(window, Count, slot);
                const OffsetType oa(x0, nearest(-t * fvx), nearest(-t * fvy));
                const OffsetType ob(x0, nearest((1.f - t) * fvx), nearest((1.f - t) * fvy));
                const bool here = oa.local(y0, y1, window.first_row) && ob.local(y0, y1, window.first_row);
                const Job& j = (source && !here) ? *source : window;
                const int last = H - 1 - j.first_row;
                for (int y = y0; y < y1; y++) {
                    const auto& bits = cells[(y - y0) >> 3];
                    const auto& [m_int, m_rim, m_bdr, m_extra, m_strong, m_stroke, m_guard] = bits;
#ifdef __hexagon__
                    if (!(m_int | m_rim | m_bdr | m_extra)) { y |= 7; continue; }
                    // Never split a group. Keep the existing guarded
                    // and clipped paths at the original lane precision.
                    if (!(y & 7) && !(m_extra | m_stroke | m_guard) && y+8<=y1) {
                        int r=y-j.first_row;
                        if (!fvx && !fvy) {
                            paint_plain<true>(j,x0,r,slot,part,oa,ob,m_int,m_rim,m_bdr);
                            y+=7;
                            continue;
                        }
                        if (oa.interior(r,r+8,last) && ob.interior(r,r+8,last)) {
                            paint_plain<false>(j,x0,r,slot,part,oa,ob,m_int,m_rim,m_bdr);
                            y+=7;
                            continue;
                        }
                    }
#else
                    if (!(m_int | m_rim | m_bdr | m_extra)) continue;
#endif
                    const int ry = y - j.first_row;
                    uint8_t* out = j.output(slot) + ry * pitch + x0 * 4;
#ifdef __hexagon__
                    const bool fixed = !fvx && !fvy;
                    V fa = fixed ? load(j.a + ry * pitch + x0 * 4) : oa.read(j.a, ry, last);
                    V fb = fixed ? load(j.b + ry * pitch + x0 * 4) : ob.read(j.b, ry, last);
                    V fg_col = lerp(fa, fb, part);
                    V bg = *reinterpret_cast<const V*>(out);
                    V fg_sad = sad(fa, fb);
                    V fg_vs_bg = sad(fg_col, bg);
                    V fg2 = add(fg_sad, fg_sad);
                    V lim_vs = add(fg_vs_bg, Q6_V_vsplat_R(12));
                    auto good_vs = Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg2, lim_vs));
                    auto rim_take = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(36))),
                        Q6_Q_or_QQ(Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(18))), good_vs));
                    auto rim_soft = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(52))),
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, fg_vs_bg)));
                    auto bdr_take = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(24))),
                        good_vs);
                    // An eroded core can still contain an independently
                    // moving detail. Let a strong disagreement veto paint.
                    auto core_take = Q6_Q_or_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(36))),
                        Q6_Q_and_QQ(Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(64))), good_vs));
                    auto core_soft = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(72))),
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, fg_vs_bg)));
                    auto p_int = mask_pred(m_int);
                    auto p_rim = mask_pred(m_rim);
                    auto p_bdr = mask_pred(m_bdr);
                    if (m_extra || m_guard) {
                        int base = ry * pitch + x0 * 4;
                        V raw = sad(load(j.a + base), load(j.b + base));
                        auto changed = Q6_Q_vcmp_gt_VwVw(raw, Q6_V_vsplat_R(24));
                        p_bdr = Q6_Q_or_QQ(p_bdr, Q6_Q_and_QQ(changed, mask_pred(m_extra)));
                        if (m_guard) {
                            auto quiet = Q6_Q_and_QQn(mask_pred(m_guard), changed);
                            quiet = Q6_Q_and_QQn(quiet, Q6_Q_vcmp_gt_VwVw(raw, fg_sad));
                            p_int = Q6_Q_and_QQn(p_int, quiet);
                            p_rim = Q6_Q_and_QQn(p_rim, quiet);
                            p_bdr = Q6_Q_and_QQn(p_bdr, quiet);
                        }
                    }
                    auto full = Q6_Q_or_QQ(Q6_Q_and_QQ(p_int, core_take),
                        Q6_Q_or_QQ(Q6_Q_and_QQ(p_rim, rim_take), Q6_Q_and_QQ(p_bdr, bdr_take)));
                    auto soft = Q6_Q_or_QQ(Q6_Q_and_QQ(p_int, core_soft),
                                            Q6_Q_and_QQ(p_rim, rim_soft));
                    V res = Q6_V_vmux_QVV(soft, mean(bg, fg_col), bg);
                    res = Q6_V_vmux_QVV(full, fg_col, res);
                    if (m_guard & m_strong) {
                        // A high-contrast screen edge can survive inside
                        // a moving region. Reject a replacement if it
                        // disagrees more with both observed endpoints.
                        int base = ry * pitch + x0 * 4;
                        auto worse = [&](V raw) {
                            return Q6_Q_vcmp_gt_VwVw(sad(res, raw), sad(bg, raw));
                        };
                        auto veto = Q6_Q_and_QQ(worse(load(j.a + base)), worse(load(j.b + base)));
                        auto keep = Q6_Q_and_QQ(veto, mask_pred(m_guard & m_strong));
                        res = Q6_V_vmux_QVV(keep, bg, res);
                    }
                    if (m_stroke) {
                        V detail = edge_strength(source ? *source : window, x0, y, fa, fb);
                        auto firm = mask_pred(m_strong);
                        auto strong_edge = Q6_Q_vcmp_gt_VwVw(detail, Q6_V_vsplat_R(15));
                        auto weak_edge = Q6_Q_vcmp_gt_VwVw(detail, Q6_V_vsplat_R(7));
                        auto valid = Q6_Q_or_QQ(strong_edge, Q6_Q_and_QQ(firm, weak_edge));
                        auto close = Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(96), fg_sad);
                        V required = add(fg_sad, Q6_V_vsplat_R(31));
                        V floor = Q6_Vw_vmin_VwVw(required, Q6_V_vsplat_R(95));
                        auto far = Q6_Q_vcmp_gt_VwVw(sad(res, fg_col), Q6_V_vmux_QVV(p_int, floor, required));
                        auto use = Q6_Q_and_QQ(mask_pred(m_stroke), Q6_Q_and_QQ(valid,
                            Q6_Q_and_QQ(far, Q6_Q_or_QQ(p_int, close))));
                        auto keep = Q6_Q_and_QQ(firm, strong_edge);
                        V value = Q6_V_vmux_QVV(keep, fg_col, mean(res, fg_col));
                        res = Q6_V_vmux_QVV(use, value, res);
                    }
                    *reinterpret_cast<V*>(out) = res;
#else
                    const uint8_t* mr = paint_map[y >> 3] + tx * 4;
                    for (int i = 0; i < 32; i++) {
                        if (!mr[i >> 3]) continue;
                        bool check = m_stroke & (1u << i);
                        uint8_t mv = mr[i >> 3] & 7;
                        int quiet = 4 * 255 + 1;
                        if (mv == recovered || (m_guard & (1u << i))) {
                            int base = ry * pitch + (x0 + i) * 4, raw = 0;
                            for (int c = 0; c < 4; c++) raw += diff(j.a[base + c], j.b[base + c]);
                            if (raw <= 24) {
                                if (mv == recovered) continue;
                                quiet = raw;
                            }
                            if (mv == recovered) mv = 1;
                        }
                        int fg_c[4], fg_sad = 0, fg_vs_bg = 0;
                        for (int c = 0; c < 4; c++) {
                            int a_c = oa.read(j.a, ry, last, i, c);
                            int b_c = ob.read(j.b, ry, last, i, c);
                            fg_c[c] = lerp(a_c, b_c, part);
                            fg_sad += diff(a_c, b_c);
                            fg_vs_bg += diff(fg_c[c], out[4 * i + c]);
                        }
                        if (quiet <= fg_sad) continue;
                        bool take = false, soft = false;
                        if (mv == 3) {
                            take = fg_sad <= 36 || (fg_sad <= 64 && 2 * fg_sad <= fg_vs_bg + 12);
                            soft = !take && fg_sad <= 72 && fg_sad <= fg_vs_bg;
                        } else if (mv == 2) {
                            take = fg_sad <= 36 && (fg_sad <= 18 || 2 * fg_sad <= fg_vs_bg + 12);
                            soft = !take && fg_sad <= 52 && fg_sad <= fg_vs_bg;
                        } else if (mv == 1) {
                            take = fg_sad <= 24 && 2 * fg_sad <= fg_vs_bg + 12;
                        }
                        if ((take || soft) && (m_guard & m_strong & (1u << i))) {
                            int base = ry * pitch + (x0 + i) * 4;
                            int da = 0, db = 0;
                            for (int c = 0; c < 4; c++) {
                                int old = out[4*i+c], val = take ? fg_c[c] : avg(old, fg_c[c]);
                                da += diff(val, j.a[base+c]) - diff(old, j.a[base+c]);
                                db += diff(val, j.b[base+c]) - diff(old, j.b[base+c]);
                            }
                            if (da > 0 && db > 0) continue;
                        }
                        if (take) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(fg_c[c]);
                        } else if (soft) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(avg(out[4 * i + c], fg_c[c]));
                        }
                        if (check && (mv == 3 || fg_sad < 96)) {
                            int contrast = 0;
                            for (int c = 0; c < 4; c++) contrast += diff(out[4*i+c], fg_c[c]);
                            int required = mv == 3 ? low(96, fg_sad + 32) : fg_sad + 32;
                            if (contrast < required) continue;
                            int detail = edge_strength(source ? *source : window, x0 + i, y);
                            bool firm = m_strong & (1u << i);
                            if (detail < (firm ? 8 : 16)) continue;
                            for (int c = 0; c < 4; c++) {
                                int v = firm && detail >= 16 ? fg_c[c] : avg(out[4*i+c], fg_c[c]);
                                out[4*i+c] = uint8_t(v);
                            }
                        }
                    }
#endif
                }
            }
        }
    }

    template<class OffsetType>
    void paint(const Job& window, const Job* source, int count, int k) const {
        if (!active) return;
        int row = k / (nx / group), i0 = (k % (nx / group)) * group;
        if (count == 1) paint_tiles<1, OffsetType>(window, source, i0, row);
        else if (count == 2) paint_tiles<2, OffsetType>(window, source, i0, row);
        else paint_tiles<3, OffsetType>(window, source, i0, row);
    }
};

} // namespace zr::adaptive
