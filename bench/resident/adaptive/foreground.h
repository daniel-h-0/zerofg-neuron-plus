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
    // Eighth-res (8x8 px) mask:
    //   0 = background
    //   1 = 8px border band outside silhouette (pixel-exact check / disocclusion border)
    //   2 = 8px core rim along silhouette (pixel-exact check / Held disocclusion)
    //   3 = eroded core interior (unconditional fg / Held disocclusion)
    alignas(8) uint8_t mask[eh][ew];
    uint8_t tile_fg[ny][nx];
    uint8_t tile_halo[ny][nx];
    // A silhouette in this tile or one of its eight neighbors.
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
        if (!active || unsigned(uq) >= qw || unsigned(vq) >= qh) return 0;
        return mask[vq >> 1][uq >> 1];
    }

    fixed::Overlay::Coverage region(int x, int y) const {
        if (!active || unsigned(x) >= W || unsigned(y) >= H) return fixed::Overlay::Empty;
        uint8_t m = mask[y >> 3][x >> 3];
        if (m >= 2) return fixed::Overlay::Held;
        return m ? fixed::Overlay::Nearby : fixed::Overlay::Empty;
    }

    bool near_tile(int tx, int ty) const {
        return active && tile_near[ty][tx];
    }
    // False if no cell within 32 pixels of this place is set.
    bool near_pixel(int x, int y) const {
        return near_tile(bound(x, W - 1) >> 5, bound(y, H - 1) >> 5);
    }
    void spread_tiles() {
        for (int ty = 0; ty < ny; ty++) {
            const uint8_t* up = tile_fg[ty ? ty - 1 : 0];
            const uint8_t* at = tile_fg[ty];
            const uint8_t* down = tile_fg[ty + 1 < ny ? ty + 1 : ty];
            int before = 0, here = up[0] | at[0] | down[0];
            for (int tx = 0; tx < nx; tx++) {
                const int next = tx + 1 < nx ? up[tx + 1] | at[tx + 1] | down[tx + 1] : 0;
                tile_near[ty][tx] = uint8_t(before | here | next);
                before = here; here = next;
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
#ifdef __hexagon__
    static constexpr int wide=(ew+127)/128*128;
    // A row with its end cells repeated outside, and room for a
    // whole vector behind it.
    struct alignas(128) Row {
        uint8_t cell[128+wide+128];
        uint8_t* at(){return cell+128;}
        void read(const uint8_t* src){
            // The next plane can be another job's output. On the last
            // row, a full-width load of the tail would read that plane.
            static_assert(ew>=128 && ew<=256);
            *reinterpret_cast<V*>(at())=load(src);
            *reinterpret_cast<HVX_UVector*>(at()+ew-128)=load(src+ew-128);
            at()[-1]=src[0];at()[ew]=src[ew-1];
        }
    };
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
            V a=load(reinterpret_cast<const uint8_t*>(corner[ty]+i));
            V b=load(reinterpret_cast<const uint8_t*>(corner[ty+1]+i));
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
    // All cells but the first and the last of a row.
    static HVX_VectorPred middle(int x){
        auto q=Q6_Q_vsetq2_R(low(128,ew-1-x));
        return x?q:Q6_Q_and_QQn(q,Q6_Q_vsetq_R(1));
    }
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

    static void seed_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        int cnt = 0;
#ifdef __hexagon__
        Row rows[3];
        auto good=[&](int v){
            if(v<0 || v>=eh)return;
            uint8_t* out=rows[v%3].at();
            for(int x=0;x<wide;x+=128){
                V b=load(f.u.s.b[v]+x),match=load(f.u.s.a[v]+x);
                V still=Q6_V_vand_VV(b,Q6_V_vsplat_R(0x7f7f7f7f));
                auto q=Q6_Q_and_QQ(over(b,127),over(match,8));
                q=Q6_Q_and_QQ(Q6_Q_and_QQn(q,over(still,10)),Q6_Q_vcmp_gt_VubVub(match,twice(still,5)));
                *reinterpret_cast<V*>(out+x)=ones(q);
            }
        };
        V total=Q6_V_vzero();
        good(v0-1);good(v0);
        for(int v=v0;v<v1;v++){
            good(v+1);
            if(v==0 || v==eh-1){memset(f.mask[v],0,ew);continue;}
            V line[wide/128];
            for(int x=0;x<wide;x+=128){
                V n=Q6_V_vzero();
                for(int d=-1;d<=1;d++){
                    auto r=rows[(v+d)%3].at()+x;
                    n=Q6_Vb_vadd_VbVb(n,Q6_Vb_vadd_VbVb(load(r-1),load(r+1)));
                    if(d)n=Q6_Vb_vadd_VbVb(n,*reinterpret_cast<const V*>(r));
                }
                V here=*reinterpret_cast<const V*>(rows[v%3].at()+x);
                V seed=ones(Q6_Q_and_QQ(middle(x),Q6_Q_and_QQ(over(here,0),over(n,1))));
                line[x/128]=seed;
                total=Q6_Vuw_vrmpyacc_VuwVubRub(total,seed,0x01010101);
            }
            put(f.mask[v],line);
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
        for (int v = v0; v < v1; v++) {
            memcpy(f.comp[v], f.mask[v], ew);
            if (v == 0 || v == eh - 1) continue;
            const uint8_t* m0 = f.mask[v - 1];
            const uint8_t* m1 = f.mask[v];
            const uint8_t* m2 = f.mask[v + 1];
#ifdef __hexagon__
            // The cells beyond the ends of the row do not count: the
            // first and the last cell never grow.
            V line[wide/128];
            for(int x=0;x<wide;x+=128){
                V b=load(f.u.s.b[v]+x),match=load(f.u.s.a[v]+x),here=load(m1+x);
                V still=Q6_V_vand_VV(b,Q6_V_vsplat_R(0x7f7f7f7f));
                V near=Q6_V_vor_VV(load(m1+x-1),load(m1+x+1));
                const uint8_t* beside[]={m0,m2};
                for(auto m:beside)
                    near=Q6_V_vor_VV(near,Q6_V_vor_VV(load(m+x),Q6_V_vor_VV(load(m+x-1),load(m+x+1))));
                auto q=Q6_Q_and_QQ(over(b,127),over(match,5));
                q=Q6_Q_and_QQ(Q6_Q_and_QQn(q,over(still,6)),Q6_Q_vcmp_gt_VubVub(match,twice(still,3)));
                q=Q6_Q_and_QQ(Q6_Q_and_QQ(q,over(near,0)),middle(x));
                line[x/128]=Q6_V_vor_VV(here,ones(q));
            }
            put(f.comp[v],line);
            continue;
#endif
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
    }

    // Join two parts of a silhouette across a short gap that is still
    // and of an even brightness, along seven slopes with a run of up to
    // 8 cells or a rise of up to 16. A starting row can set cells from
    // 3 rows above to 15 below. Adjacent jobs write to separate copies
    // of the grown mask. Jobs using the same copy are at least 18 rows
    // apart, including the shorter end bands. Merge after the barrier.
    static constexpr int bridge_tasks=jobs;
    static_assert(eh/bridge_tasks>=18);
    static int drift(int slope,int d){
        return slope>=0?(slope*d+4)>>3:-((4-slope*d)>>3);
    }
    template<bool Down>
    static void bridge(const Foreground& f,uint8_t (*dst)[ew],const Eighth& ea,int v,int u){
        constexpr int reach=Down?16:8;
        auto x_at=[&](int sl,int k){return Down?u+drift(sl,k):u+k;};
        auto y_at=[&](int sl,int k){return Down?v+k:v+drift(sl,k);};
        const int a0=ea.row(v)[u];
        for(int sl=-3;sl<=3;sl++)for(int d=2;d<=reach;d++){
            const int x1=x_at(sl,d),y1=y_at(sl,d);
            if(x1<=0 || x1>=ew-1 || y1<=0 || y1>=eh-1)break;
            if(!f.mask[y1][x1])continue;
            const int ref=(a0+ea.row(y1)[x1]+1)>>1;
            bool ok=true;
            for(int k=1;k<d && ok;k++){
                const int x=x_at(sl,k),y=y_at(sl,k);
                ok=(f.u.s.b[y][x]&127)<=6 && diff(ea.row(y)[x],ref)<=26;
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

    template<bool Dilate, bool SrcIsMask>
    static void morph_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        const uint8_t (*src)[ew] = SrcIsMask ? f.mask : (Dilate ? f.u.s.a : f.u.s.b);
        uint8_t (*dst)[ew] = SrcIsMask ? (Dilate ? f.u.s.b : f.u.s.a) : (Dilate ? f.u.s.b : f.u.s.a);
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
#ifdef __hexagon__
        Row rows[3];
        // Slot k holds row v-1+k. The end rows repeat as well.
        auto fill=[&](int slot,int v){rows[slot].read(src[bound(v,eh-1)]);};
        fill(0,v0-1);fill(1,v0);
        for(int v=v0,s=0;v<v1;v++,s=(s+1)%3){
            fill((s+2)%3,v+1);
            V line[wide/128];
            for(int x=0;x<wide;x+=128){
                V sum=Dilate?Q6_V_vzero():Q6_V_vsplat_R(-1);
                for(auto& r:rows)for(int d=-1;d<=1;d++){
                    V z=load(r.at()+x+d);
                    sum=Dilate?Q6_V_vor_VV(sum,z):Q6_V_vand_VV(sum,z);
                }
                line[x/128]=ones(over(sum,0));
            }
            put(dst[v],line);
        }
        return;
#endif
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
        // High-gradient quarter-res sample coordinates per component (up to 64 pts each)
        static constexpr int max_pts = 64;
        uint16_t pt_u[max_comps + 1][max_pts];
        uint16_t pt_v[max_comps + 1][max_pts];
        int pt_n[max_comps + 1]{};
        int speed[max_comps + 1]{};
        int16_t vx[max_comps + 1]{};
        int16_t vy[max_comps + 1]{};
        int left = ew, right = -1, top = eh, bottom = -1;
        Sway(Foreground* f, const Grid* x, const Grid* y) : self(f), a(x), b(y) {}

        // Kept cells are exactly those of class 2 and 3.
        void collect(int n_comps) {
            const auto& f = *self;
            int count[max_comps + 1]{}, step[max_comps + 1]{}, wait[max_comps + 1]{};
            auto inner = [&](auto fn) {
                for (int v = 1; v < eh - 1; v++)
                    each(f.comp[v], [&](int u) { if (u >= 1 && u < ew - 1) fn(v, u, f.comp[v][u]); });
            };
            inner([&](int, int, int cid) { count[cid]++; });
            for (int c = 1; c <= n_comps; c++) step[c] = high(1, count[c] / max_pts);
            inner([&](int v, int u, int cid) {
                if (wait[cid]) { wait[cid]--; return; }
                wait[cid] = step[cid] - 1;
                if (pt_n[cid] >= max_pts) return;
                // Pick the highest-gradient quarter-res subcell inside this 8x8 cell
                int best_qu = u * 2, best_qv = v * 2, best_g = -1;
                for (int dq = 0; dq < 4; dq++) {
                    int qu = u * 2 + (dq & 1), qv = v * 2 + (dq >> 1);
                    if (qu < 1 || qu >= qw - 1 || qv < 1 || qv >= qh - 1) continue;
                    int g = diff(a->row(qv)[qu + 1], a->row(qv)[qu - 1])
                          + diff(a->row(qv + 1)[qu], a->row(qv - 1)[qu]);
                    if (g > best_g) { best_g = g; best_qu = qu; best_qv = qv; }
                }
                int k = pt_n[cid]++;
                pt_u[cid][k] = uint16_t(best_qu);
                pt_v[cid][k] = uint16_t(best_qv);
                speed[cid] += (diff(f.fwd_x[v >> 2][u >> 2], 0) + diff(f.fwd_y[v >> 2][u >> 2], 0)) >> 1;
            });
        }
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
            auto eval = [&](int dx2, int dy2) {
                int qdx = dx2 * 2, qdy = dy2 * 2;
                int err = (diff(dx2, 0) + diff(dy2, 0)) * (npts >> 3);
                for (int k = 0; k < npts && err < best_err; k++)
                    err += diff(from[k], samp_q(gb, s.pt_u[c][k] * 16 + qdx, s.pt_v[c][k] * 16 + qdy));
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
                if (any) {
                    f.tile_fg[ty][tx] = 1;
                    // For border-only tiles (mask==1, comp==0), look at 1-cell dilated neighbor for component sway
                    if (!dom) {
                        for (int v = high(0, v0 - 1); v < low(eh, v1 + 1) && !dom; v++)
                            for (int u = high(0, u0 - 1); u < low(ew, u1 + 1); u++)
                                if (f.comp[v][u]) { dom = f.comp[v][u]; break; }
                    }
                    f.vx16[ty][tx] = s.vx[dom];
                    f.vy16[ty][tx] = s.vy[dom];
                }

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
        static void work(void* opaque, int index, int) {
            auto& ctx = *static_cast<CornerCtx*>(opaque);
            auto& f = *ctx.self;
            const auto& model = *ctx.model;
            int ty0 = (index * (ny + 1)) / jobs;
            int ty1 = ((index + 1) * (ny + 1)) / jobs;
            for (int ty = ty0; ty < ty1; ty++) {
                int py = low(H, ty * 32);
                float cy = ProjectType::coord(py - H / 2);
                for (int tx = 0; tx <= nx; tx++) {
                    int px = low(W, tx * 32);
                    float cx = ProjectType::coord(px - W / 2);
                    typename ProjectType::Step st{cx, cy, model};
                    auto tf = st.tap(0, 1.f);
                    auto tb = st.tap(0, -1.f);
                    f.fwd_x[ty][tx] = (16 * tf.x + tf.fx) >> 3;
                    f.fwd_y[ty][tx] = (16 * tf.y + tf.fy) >> 3;
                    f.bwd_x[ty][tx] = (16 * tb.x + tb.fx) >> 3;
                    f.bwd_y[ty][tx] = (16 * tb.y + tb.fy) >> 3;
                }
            }
        }
    };

    template<class ProjectType, class ViewType, class Run>
    static int prepare(Foreground& f, const Job& j, const Eighth* levels, const ViewType& view, Run run) {
        f.active = false;
        if (!levels || !view.valid || !view.guide) return 0;

        using ModelT = decltype(view.model);
        CornerCtx<ProjectType, ModelT> cctx{&f, &view.model};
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
        memcpy(f.mask, f.comp, sizeof(f.mask));
        memcpy(f.u.s.a, f.mask, sizeof(f.mask));
        rc = run(bridge_band, &ctx, bridge_tasks);
        if (rc) return rc;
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
        memset(f.u.labels, 0, sizeof(f.u.labels));

        // Two-pass 8-connected component filter on compact eighth-res grid
        uint16_t next_lbl = 1;
        f.uf_parent[0] = 0; f.uf_size[0] = 0; f.uf_seeds[0] = 0;
        for (int v = 0; v < eh; v++) {
            const uint8_t* mr = f.mask[v];
            uint16_t* lr = f.u.labels[v];
            each(mr, [&](int u) {
                uint8_t mv = mr[u];
                if (!(mv & 1)) return;
                uint16_t best = 0;
                auto check_nb = [&](int ny2, int nx2) {
                    if (ny2 < 0 || nx2 < 0 || nx2 >= ew) return;
                    uint16_t l = f.u.labels[ny2][nx2];
                    if (!l) return;
                    l = f.uf_find(l);
                    if (!best) best = l;
                    else if (l != best) {
                        f.uf_union(best, l);
                        best = f.uf_find(best);
                    }
                };
                check_nb(v - 1, u - 1);
                check_nb(v - 1, u);
                check_nb(v - 1, u + 1);
                check_nb(v, u - 1);
                if (!best) {
                    if (next_lbl < max_labels) {
                        best = next_lbl++;
                        f.uf_parent[best] = best;
                        f.uf_size[best] = 0;
                        f.uf_seeds[best] = 0;
                    } else {
                        best = max_labels - 1;
                    }
                }
                lr[u] = best;
                f.uf_size[best]++;
                f.uf_seeds[best] += (mv >> 1) & 1;
            });
        }

        // Assign compact component IDs (1..max_comps) to kept components
        int kept = 0, n_comps = 0;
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
        for (int v = 0; v < eh; v++) {
            const uint16_t* lr = f.u.labels[v];
            uint8_t* mr = f.mask[v];
            uint8_t* cr = f.comp[v];
            memset(cr, 0, ew);
            each(mr, [&](int u) {
                uint16_t l = lr[u];
                uint8_t cid = l ? f.uf_keep[l] : 0;
                cr[u] = cid;
                uint8_t k = cid ? 1 : 0;
                mr[u] = k;
                kept += k;
            });
        }
        if (kept < min_cells || kept > (ew * eh) / 3) return 0;

        // Classify interior (3), rim (2), 1-cell border (1), bg (0)
        rc = run(morph_band<false, true>, &ctx, jobs);
        if (rc) return rc;
        rc = run(morph_band<true, true>, &ctx, jobs);
        if (rc) return rc;
        // Interior cells lie in the mask and mask cells in the dilated
        // one, so the class is the number of maps that hold the cell.
        for (int v = 0; v < eh; v++)
            for (int i = 0; i < ew / 8; i++)
                words(f.mask[v])[i] += words(f.u.s.a[v])[i] + words(f.u.s.b[v])[i];

        // Fit one small foreground sway vector (vx16, vy16) per kept component (<= 8 components)
        // using strided quarter-res samples for half-pixel full-res accuracy at minimal cost.
        Sway sway{&f, &j.s->g[j.src & 1], &j.s->g[(j.src + 1) & 1]};
        sway.collect(n_comps);
        rc = run(Sway::fit, &sway, n_comps);
        if (rc) return rc;
        // Populate tile_fg, tile_halo, vx16, vy16 from eighth-res mask and per-component sway
        sway.bound_mask();
        rc = run(Sway::tiles, &sway, ny);
        if (rc) return rc;
        f.spread_tiles();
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
#endif

    template<int Count, class OffsetType>
    void paint_tiles(const Job& window, const Job* source, int i0, int row) const {
        if (!active) return;
        const int y0 = row * 32, y1 = low(H, y0 + 32);
        for (int tx = i0; tx < i0 + group; tx++) {
            if (!tile_fg[row][tx]) continue;
            const int x0 = tx * 32;
            const int fvx = vx16[row][tx], fvy = vy16[row][tx];
            for (int slot = 0; slot < Count; slot++) {
                const float t = window.schedule.time(Count, slot);
                const int part = phase(window, Count, slot);
                const OffsetType oa(x0, nearest(-t * fvx), nearest(-t * fvy));
                const OffsetType ob(x0, nearest((1.f - t) * fvx), nearest((1.f - t) * fvy));
                const bool here = oa.local(y0, y1, window.first_row) && ob.local(y0, y1, window.first_row);
                const Job& j = (source && !here) ? *source : window;
                const int last = H - 1 - j.first_row;
                for (int y = y0; y < y1; y++) {
                    const uint8_t* mr = mask[y >> 3] + tx * 4;
                    uint32_t m_int = 0, m_rim = 0, m_bdr = 0;
                    for (int c = 0; c < 4; c++) {
                        uint8_t mv = mr[c];
                        if (mv == 3) m_int |= 0xffu << (8 * c);
                        else if (mv == 2) m_rim |= 0xffu << (8 * c);
                        else if (mv == 1) m_bdr |= 0xffu << (8 * c);
                    }
                    if (!(m_int | m_rim | m_bdr)) continue;
                    const int ry = y - j.first_row;
                    uint8_t* out = j.output(slot) + ry * pitch + x0 * 4;
#ifdef __hexagon__
                    V fa = oa.read(j.a, ry, last);
                    V fb = ob.read(j.b, ry, last);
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
                    auto p_int = mask_pred(m_int);
                    auto p_rim = mask_pred(m_rim);
                    auto p_bdr = mask_pred(m_bdr);
                    auto full = Q6_Q_or_QQ(p_int, Q6_Q_or_QQ(Q6_Q_and_QQ(p_rim, rim_take),
                                                             Q6_Q_and_QQ(p_bdr, bdr_take)));
                    auto soft = Q6_Q_and_QQ(p_rim, rim_soft);
                    V res = Q6_V_vmux_QVV(soft, mean(bg, fg_col), bg);
                    res = Q6_V_vmux_QVV(full, fg_col, res);
                    *reinterpret_cast<V*>(out) = res;
#else
                    for (int i = 0; i < 32; i++) {
                        uint8_t mv = mr[i >> 3];
                        if (!mv) continue;
                        int fg_c[4], fg_sad = 0, fg_vs_bg = 0;
                        for (int c = 0; c < 4; c++) {
                            int a_c = oa.read(j.a, ry, last, i, c);
                            int b_c = ob.read(j.b, ry, last, i, c);
                            fg_c[c] = lerp(a_c, b_c, part);
                            fg_sad += diff(a_c, b_c);
                            fg_vs_bg += diff(fg_c[c], out[4 * i + c]);
                        }
                        bool take = (mv == 3);
                        bool soft = false;
                        if (mv == 2) {
                            take = fg_sad <= 36 && (fg_sad <= 18 || 2 * fg_sad <= fg_vs_bg + 12);
                            soft = !take && fg_sad <= 52 && fg_sad <= fg_vs_bg;
                        } else if (mv == 1) {
                            take = fg_sad <= 24 && 2 * fg_sad <= fg_vs_bg + 12;
                        }
                        if (take) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(fg_c[c]);
                        } else if (soft) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(avg(out[4 * i + c], fg_c[c]));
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
