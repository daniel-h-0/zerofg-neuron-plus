// The outline of a large striped surface can distinguish displacements
// that are one or more periods apart. Require an outline in both inputs,
// several agreeing rows and a sharp local minimum before moving a pixel.
#pragma once
#include "coats.h"
namespace zr::adaptive {
struct Envelope {
    static constexpr int ncol=W/64,none=0x7fff;
    static_assert(W%64==0 && W>640);
    struct Edge {
        int left,right;
        int width()const{return right-left;}
        bool valid()const{return width()>=128;}
    };
    Edge spans[ny]{};
    int dx[ny]{};
    int16_t shift[ny][ncol]{};
    uint32_t ca[2]{},cb[2]{};
    bool valid=false;

    // Count transitions across the whole line, including the boundary
    // of a 32-pixel word. A solid rectangle is not a repeated pattern.
    static Edge scan(const uint8_t* row,const uint32_t (&col)[2]){
        int hits=0,x0=W,x1=0,intervals=0;
        uint32_t carry=0;
        for(int x=0;x<W;x+=32){
            uint32_t p=Coats::mask(row+4*x,col[0]),q=Coats::mask(row+4*x,col[1]);
            uint32_t u=p|q;
            int n=__builtin_popcount(u);
            if(n>=4){
                x0=low(x0,x+__builtin_ctz(u));
                x1=x+32-__builtin_clz(u);
                hits+=n;
                intervals+=__builtin_popcount(p & ~((p<<1)|carry));
            }
            carry=p>>31;
        }
        if(x1-x0<128 || hits*4<(x1-x0)*3 || intervals<6 || intervals*80<x1-x0)return {};
        return {x0,x1};
    }
    void measure(const Job& j,int row){
        spans[row]={};
        int off=low(32*row+16,H-1)*pitch;
        auto p=scan(j.a+off,ca),q=scan(j.b+off,cb);
        if(!p.valid() || !q.valid())return;
        bool left=p.left>3 && q.left>3,right=p.right<W-3 && q.right<W-3;
        int dl=q.left-p.left,dr=q.right-p.right;
        if(!left && !right)return;
        if(left && right && diff(dl,dr)>12)return;
        int v=left?(right?rnd(dl+dr,2):dl):dr;
        if(diff(v,0)>140)return;
        dx[row]=v;
        spans[row]={low(p.left,q.left),high(p.right,q.right)};
    }
    bool consistent(){
        int sum=0,used=0;
        for(int y=0;y<ny;y++)if(spans[y].valid()){sum+=dx[y];used++;}
        if(used*4<ny)return false;
        int m=rnd(sum,used),ok=0,nearby[ny];
        for(int y=0;y<ny;y++)if(spans[y].valid()){
            if(diff(dx[y],m)>6){spans[y]={};continue;}
            ++ok;
            int q=0,n=0;
            for(int k=high(0,y-2);k<=low(ny-1,y+2);++k)
                if(spans[k].valid() && diff(dx[k],m)<=6){q+=dx[k];n++;}
            nearby[y]=rnd(q,n);
        }
        if(ok*4<ny || 4*ok<3*used)return false;
        for(int y=0;y<ny;y++)if(spans[y].valid())dx[y]=nearby[y];
        return true;
    }

    // One forward search per visible boundary. The narrow
    // neighborhood stays centered on the last supported displacement.
    static void costs(const uint8_t* a,const uint8_t* b,int (&scores)[7]){
#ifdef __hexagon__
        V p=load(a);
        auto offset=[&](int i){return sad(p,load(b+4*i));};
        alignas(128) int sums[32];
        reduce(offset(-3),offset(-2),offset(-1),offset(0),offset(1),offset(2),offset(3),
               Q6_V_vzero(),sums);
        for(int i=0;i<7;i++)scores[i]=sums[i*4];
#else
        for(int i=0;i<7;i++){
            int v=0;
            for(int k=0;k<128;k++)v+=diff(a[k],b[4*(i-3)+k]);
            scores[i]=v;
        }
#endif
    }
    bool improve_row(const Job& j,int row){
        auto& e=spans[row];
        for(auto& s:shift[row])s=none;
        if(!e.valid())return false;
        int d=dx[row];
        if(diff(d,0)<3)return false;
        int lo=e.left+(d<0?-d:d),hi=e.right-(d<0?-d:d);
        // Only trust regions with both a plausible silhouette and a repeated
        // local displacement. Work inward from a visible edge.
        int y=low(row*32+16,H-1);
        bool reverse=e.left<=3;
        int middle=lo+(hi-lo)/2;
        int nx0=bound((lo+32)/64,ncol-1);
        int nx1=bound((hi+32)/64,ncol);
        if(nx1-nx0<3)return false;
        int max_err=Coats::diff_rgb(ca[0],ca[1])*32/6;
        auto edge=[&](int x,int span){
            int h=bound(x,W-32-span);
            return high(h,span);
        };
        int accurate=0,checked=0;
        for(int step=0;step<2;step++){
            int seed=d;
            bool rtl=step!=0;
            if((!rtl && reverse) || (rtl && e.right>=W-3))continue;
            for(int i=rtl?nx1-1:nx0;rtl?i>=nx0:i<nx1;i+=rtl?-1:1){
                int x=i*64+32;
                if(!reverse && e.right<W-3 && (rtl?x<middle:x>=middle))break;
                int z=bound(x-16-rnd(seed,2),W-32);
                int p=edge(z,diff(seed,0)+4);
                const uint8_t* a=j.a+(pitch*y+4*p),*b=j.b+(pitch*y+4*(p+seed));
                int scores[7],best=3;
                costs(a,b,scores);
                for(int k=1;k<6;k++)if(scores[k]<scores[best])best=k;
                int u=scores[best-1],v=scores[best],w=scores[best+1];
                int out=seed+best-3;
                checked++;
                if(v>max_err || u<v || w<v || diff(d,out)>16 || diff(out,0)>150 || u+w-2*v<256)continue;
                // Fit the three scores around the winning integer tap
                // with a parabola. Result is in sixteenths of a pixel.
                int delta=rnd(8*(u-w),u+w-2*v);
                shift[row][i]=int16_t(out*16+delta);
                seed=out;
                accurate++;
            }
        }
        return checked>=3 && 4*accurate>=3*checked;
    }

    // Fill an interior hole only when both neighbors agree. Allow one
    // strip on each side for clipped edges. Visibility is still tested
    // per pixel, including in the extended region.
    void extend(){
        for(int y=0;y<ny;y++){
            if(!spans[y].valid()){
                for(auto& q:shift[y])q=none;
            }else{
                for(int i=1;i+1<ncol;i++)if(shift[y][i]==none){
                    int a=shift[y][i-1],b=shift[y][i+1];
                    if(a!=none && b!=none && diff(a,b)<48)shift[y][i]=int16_t(rnd(a+b,2));
                }
            }
        }
        for(int y=1;y+1<ny;y++)for(int i=0;i<ncol;i++)if(shift[y][i]==none){
            int a=shift[y-1][i],b=shift[y+1][i];
            if(a!=none && b!=none && diff(a,b)<48)shift[y][i]=int16_t(rnd(a+b,2));
        }
        for(auto& row:shift){
            int first=ncol,last=-1;
            for(int i=0;i<ncol;i++)if(row[i]!=none){first=low(i,first);last=high(i,last);}
            if(first>0 && first<ncol)row[first-1]=row[first];
            if(last>=0 && last<ncol-1)row[last+1]=row[last];
        }
        for(int i=0;i<ncol;i++){
            int first=ny,last=-1;
            for(int y=0;y<ny;y++)if(shift[y][i]!=none){first=low(y,first);last=high(y,last);}
            if(first>0 && first<ny)shift[first-1][i]=shift[first][i];
            if(last>=0 && last<ny-1)shift[last+1][i]=shift[last][i];
        }
    }

    struct Search {
        Envelope& data;
        const Job& job;
        static void boundary(void* p,int i,int){
            auto& s=*static_cast<Search*>(p);
            s.data.measure(s.job,i);
        }
        static void align(void* p,int i,int){
            auto& s=*static_cast<Search*>(p);
            if(!s.data.improve_row(s.job,i))s.data.spans[i]={};
        }
    };
    template<class Run>
    int find(const Job& j,const Coats& c,Run run){
        valid=false;
        for(int k=0;k<2;k++){ca[k]=c.t[k].a;cb[k]=c.t[k].b;}
        Search s{*this,j};
        int rc=run(Search::boundary,&s,ny);
        if(rc || !consistent())return rc;
        if((rc=run(Search::align,&s,ny)))return rc;
        int n=0;
        for(auto e:spans)n+=e.valid();
        valid=n*6>=ny;
        if(valid){
            extend();
            if(j.mode==49){back.prepare(ca);front.prepare(cb);}
        }
        return 0;
    }
    static int divides(int a){return a>=0?a/16:-((-a+15)/16);}
#ifdef __hexagon__
    static V blend(V a,V b,int part){
        auto w=Q6_Wh_vmpa_WubRub(Q6_W_vcombine_VV(b,a),(16-part+part*256)*0x10001);
        // The maximum is 16*255. 2048/32768 gives an exact rounded /16.
        V l=Q6_Vh_vmpy_VhRh_s1_rnd_sat(Q6_V_lo_W(w),0x08000800);
        V h=Q6_Vh_vmpy_VhRh_s1_rnd_sat(Q6_V_hi_W(w),0x08000800);
        return Q6_Vb_vshuffe_VbVb(h,l);
    }
    static HVX_VectorPred matches(V p,const uint32_t (&col)[2]){
        return Q6_Q_or_QQ(Coats::eq(p,col[0]),Coats::eq(p,col[1]));
    }
#else
    static int blend(int a,int b,int part){return (a*(16-part)+b*part+8)>>4;}
#endif
    // Mode 49 is a separate experiment. Keep the default stripe
    // reconstruction in subsequent modes for independent comparisons.
    // For a filtered two-color step, an interior sample is proportional
    // to the area covered. Advancing by f pixels changes that coverage
    // by f times the difference between the two endpoints. Clamp at the
    // nearest flat color. Keep the ordinary blend for all other taps.
    struct Coverage {
        uint32_t bottom=0,top=0,span[17]{};
        void prepare(const uint32_t (&pair)[2]){
            bottom=top=0;
            for(auto& q:span)q=0;
            for(int shift=0;shift<32;shift+=8){
                int u=(pair[0]>>shift)&255,v=(pair[1]>>shift)&255;
                bottom|=uint32_t(low(u,v))<<shift;
                top|=uint32_t(high(u,v))<<shift;
                for(int k=0;k<=16;k++)span[k]|=uint32_t((diff(u,v)*k+8)/16)<<shift;
            }
        }
#ifdef __hexagon__
        V apply(V a,V b,int f)const{
            V lo=Q6_V_vsplat_R(bottom),hi=Q6_V_vsplat_R(top);
            V part=Q6_V_vsplat_R(span[f]),rest=Q6_V_vsplat_R(span[16-f]);
            auto limit=Q6_Q_or_QQ(Q6_Q_vcmp_gt_VubVub(Q6_Vub_vmax_VubVub(a,b),hi),
                                  Q6_Q_vcmp_gt_VubVub(lo,Q6_Vub_vmin_VubVub(a,b)));
            auto candidate=[&](V p,V q,V amount,V fallback){
                V l=Q6_Vub_vmax_VubVub(lo,Q6_Vub_vsub_VubVub_sat(q,amount));
                V r=Q6_Vub_vmin_VubVub(hi,Q6_Vub_vadd_VubVub_sat(q,amount));
                V value=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VbVb(p,lo),l,fallback);
                return Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VbVb(p,hi),r,value);
            };
            V base=blend(a,b,f);
            V value=candidate(a,b,rest,candidate(b,a,part,base));
            return Q6_V_vmux_QVV(limit,base,value);
        }
#else
        int apply(int a,int b,int f,int c)const{
            int l=(bottom>>(8*c))&255,r=(top>>(8*c))&255;
            if(a>=l && a<=r && b>=l && b<=r){
                int step=(span[f]>>(8*c))&255;
                int rest=(span[16-f]>>(8*c))&255;
                if(a==l)return high(l,b-rest);
                if(a==r)return low(r,b+rest);
                if(b==l)return high(l,a-step);
                if(b==r)return low(r,a+step);
            }
            return blend(a,b,f);
        }
#endif
    };
    Coverage back,front;
    // An exact visibility decision can save the whole regular pass. Track
    // every lane and phase. Partial strips get a complete ordinary draw,
    // then the verified lanes are applied to it, as in the two-pass path.
    template<bool First>
    unsigned paint(const Job& j,int n,int task,unsigned skip=0) const{
        int row=task/(nx/group);
        if(!valid)return 0;
        unsigned done=0;
        int start=task%(nx/group)*group*32;
        int end=start+group*32;
        int lo=row*32,last=low(H,lo+32);
        for(int tile=start;tile<end;tile+=32){
            const unsigned bit=1u<<((tile-start)/32);
            if(skip&bit)continue;
            int i=tile/64;
            int center=shift[row][i];
            if(center==none)continue;
            int k2=i+((tile%64)?1:-1);
            int delta=k2>=0&&k2<ncol?shift[row][k2]:none;
            if(delta==none || diff(delta,center)>80)delta=center;
            int m=rnd(3*center+delta,4);
#ifdef __hexagon__
            V z0=Q6_V_vzero();
            auto complete=Q6_Q_vcmp_eq_VwVw(z0,z0);
#else
            bool complete=true;
#endif
            for(int y=lo;y<last;y++){
                int other=y-lo<16?row-1:row+1;
                int z=m,r=diff(y,lo+16);
                if(other>=0 && other<ny && diff(m,shift[other][i])<80)
                    z=rnd(m*(32-r)+r*shift[other][i],32);
                int v=y-j.first_row;
                auto a=j.a+v*pitch,b=j.b+v*pitch;
#ifdef __hexagon__
                V pa=load(a+4*tile),pb=load(b+4*tile);
                auto near=Q6_Q_or_QQ(matches(pa,ca),matches(pb,cb));
#else
                auto fetch=[&](const uint8_t* p,int x,int c){
                    return p[4*bound(x,W-1)+c];
                };
#endif
                for(int k=0;k<n;k++){
                    auto dst=j.output(k)+v*pitch;
                    int offset=-rnd(j.schedule.step(k)*z,j.schedule.span(n)),w=offset+z;
                    int x0=divides(offset),x1=divides(w);
                    int f=offset-16*x0,g=w-16*x1;
#ifdef __hexagon__
                    V l=strip(a,tile+x0,0),r=strip(b,tile+x1,0);
                    V al=f?strip(a,tile+x0+1,0):l,br=g?strip(b,tile+x1+1,0):r;
                    V p=f>=8?al:l,q=g>=8?br:r;
                    auto known=Q6_Q_or_QQ(matches(p,ca),matches(q,cb));
                    auto weak=Q6_Q_vcmp_gt_VwVw(sad(p,q),Q6_V_vsplat_R(192));
                    auto ok=Q6_Q_or_QQ(known,Q6_Q_and_QQ(near,Q6_Q_not_Q(weak)));
                    V s=f?(j.mode==49?back.apply(l,al,f):blend(l,al,f)):l;
                    V t=g?(j.mode==49?front.apply(r,br,g):blend(r,br,g)):r;
                    V result=lerp(s,t,phase(j,n,k));
                    auto out=reinterpret_cast<V*>(dst+4*tile);
                    if constexpr(First){
                        *out=result;
                        complete=Q6_Q_and_QQ(complete,ok);
                    }else *out=Q6_V_vmux_QVV(ok,result,*out);
#else
                    for(int x=tile;x<tile+32;x++){
                        int u=x+x0,q=x+x1;
                        auto p=Coats::word(a+4*bound(u+(f>=8),W-1)),t=Coats::word(b+4*bound(q+(g>=8),W-1));
                        bool fga=p==ca[0] || p==ca[1],fgb=t==cb[0] || t==cb[1];
                        if(!fga && !fgb){
                            auto c=Coats::word(a+x*4),d=Coats::word(b+x*4);
                            if(Coats::diff_rgb(p,t)>192 ||
                               (c!=ca[0] && c!=ca[1] && d!=cb[0] && d!=cb[1])){
                                if constexpr(First)complete=false;
                                continue;
                            }
                        }
                        for(int c=0;c<4;c++){
                            int a0=fetch(a,u,c),a1=fetch(a,u+1,c);
                            int b0=fetch(b,q,c),b1=fetch(b,q+1,c);
                            int pa=j.mode==49?back.apply(a0,a1,f,c):blend(a0,a1,f);
                            int pb=j.mode==49?front.apply(b0,b1,g,c):blend(b0,b1,g);
                            dst[4*x+c]=uint8_t(lerp(pa,pb,phase(j,n,k)));
                        }
                    }
#endif
                }
            }
            if constexpr(First){
#ifdef __hexagon__
                V missing=Q6_V_vmux_QVV(complete,z0,Q6_V_vsplat_R(1));
                if(!Coats::total(missing))done|=bit;
#else
                if(complete)done|=bit;
#endif
            }
        }
        return done;
    }
};
} // namespace zr::adaptive
