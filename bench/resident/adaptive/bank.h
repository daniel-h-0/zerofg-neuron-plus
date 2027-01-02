#pragma once
#include "turn.h"

namespace zr::adaptive {
// Fallback for a turn with a rolled camera. The three components of
// the Cayley vector are encoded in x, y and r. k is the squared ratio
// of half-width to focal length. It is fitted from this pair alone.
// A plausible seed is only a proposal. The full-image checks still
// decide whether it can guide synthesis.
struct Bank {
    static constexpr int jobs=View::jobs;
    static float mag(float v){return View::absf(v);}
    // A reliable short-range field explains much of a pair.
    // Measure reliability relative to local contrast, never raw
    // SAD alone. Count pairs on a coarse grid and remove the known
    // regularization penalty from the bidirectional matching cost.
    static bool local(const Job& j,const Eighth& a,const Eighth& b){
        constexpr int extent=3*W/80;
        int n=0,sx=0,sy=0,su=0,sv=0,cross=0,radius=0,energy=0;
        for(int y=1;y<ny-1;y+=2)for(int x=1;x<nx-1;x+=2){
            auto m=j.s->coarse[y][x];
            int u=diff(m.x,0),v=diff(m.y,0);
            if(high(u,v)>extent)continue;
            int cost=m.cost-(u||v?32+(u+v)/2:0);
            // An unchanged HUD can be high contrast even when the
            // background is turning. It casts no vote either way.
            if(!u && !v && !cost)continue;
            int i=128+4*x,r=4*y;
            int contrast=diff(a.y[r][i],a.y[r+4][i+4])+diff(b.y[r][i],b.y[r+4][i+4]);
            if(5*cost>=64*contrast)continue;
            // A shallow roll can also give many short matches. Retain
            // their cross moment so a turn never counts as translation.
            int dx=2*x-nx,dy=2*y-ny;
            ++n;sx+=dx;sy+=dy;su+=m.x;sv+=m.y;
            cross+=dx*m.y-dy*m.x;
            radius+=dx*dx+dy*dy;energy+=u*u+v*v;
        }
        if(3*n<((ny-1)/2)*((nx-1)/2))return false;
        // Subtract the mean position and displacement. In these units
        // (16 pixels per position step), slope 1/5 is about 0.72 degrees.
        // Ignore a weak fit to unrelated moving objects.
        float spin=mag(float(n)*cross-float(sx)*sv+float(sy)*su);
        float area=float(n)*radius-float(sx)*sx-float(sy)*sy;
        float power=float(n)*energy-float(su)*su-float(sv)*sv;
        return 5*spin<area || 25*spin*spin<area*power;
    }
    // Adjacent tiles moving by exactly the same nonzero displacement
    // suggest a layer of flat artwork. Require many such pairs, some
    // shorter than one tile, and the independent low-spin check. The
    // original camera and turn solvers still run on this path.
    static bool repeated(const State& s){
        int same=0,shorter=0;
        constexpr int n=(nx/2)*((ny+1)/2);
        for(int y=0;y<ny;y+=2)for(int x=0;x<nx;x+=2){
            auto a=s.coarse[y][x],b=s.coarse[y][x+1];
            if(a.x!=b.x || a.y!=b.y || (!a.x && !a.y))continue;
            ++same;
            shorter+=diff(a.x,0)+diff(a.y,0)<32;
        }
        return 6*same>=n && 16*shorter>=n;
    }

    // A gross change of luminance distribution is a poor bet for
    // the additional photometric solve. This only limits the retry.
    // It never forces an edit or changes an accepted fit.
    static bool comparable(const Eighth& a,const Eighth& b){
        int counts[16]{};
        constexpr int dy=H/180,dx=H/120;
        int n=0;
        for(int y=dy/2;y<eh;y+=dy)for(int x=dx/2;x<ew;x+=dx){
            counts[a.y[y][128+x]>>4]++;
            counts[b.y[y][128+x]>>4]--;
            n++;
        }
        int mass=0;
        for(int z:counts)if(z>0)mass+=z;
        return 5*mass<=2*n;
    }
    float x=0,y=0,r=0,k=0;
    float momentum()const{return (k*(x*x+y*y)+r*r)*(1.f/(W*W));}
    constexpr View::Twist axes()const{return {x/W,y/W,r/W,x*(k/W),y*(k/W)};}
    struct Eq {
        float h[4][5]{};
        float residual=0;
        int reference=0,count=0;
        void add(float a,float b,float c,float d,float z,float weight){
            float j[]={a,b,c,d,z};
            for(int i=0;i<4;i++){
                float w=weight*j[i];
                for(int t=i;t<5;t++)h[i][t]+=w*j[t];
            }
        }
        void merge(const Eq& m){
            residual+=m.residual;reference+=m.reference;count+=m.count;
            for(int i=0;i<4;i++)for(int t=i;t<5;t++)h[i][t]+=m.h[i][t];
        }
        bool solve(float* delta){
            for(int i=0;i<4;i++){
                h[i][i]+=.05f;
                if(!(h[i][i]>.001f))return false;
                float s=1.f/h[i][i];
                for(int j=i+1;j<4;j++){
                    float gain=h[i][j]*s;
                    for(int t=j;t<5;t++)h[j][t]-=gain*h[i][t];
                }
            }
            for(int i=3;i>=0;i--){
                float z=h[i][4];
                for(int t=i+1;t<4;t++)z-=h[i][t]*delta[t];
                delta[i]=z/h[i][i];
                if(!(mag(delta[i])<W/3))return false;
            }
            return true;
        }
    };
    // When the common strip is narrow it can contain fewer than
    // eight sectors. Compare the two real images on a second, shifted
    // lattice. Require wins throughout the visible part of both grids.
    static bool supported(const View::Batch& b){
        int n=0,wins=0,changed=0;
        float moving[12]{},fixed[12]{};
        for(const auto& part:b.t){
            wins+=part.wins;n+=part.support;changed+=part.strong;
            for(int i=0;i<12;i++){
                moving[i]+=part.sectors[i][0];fixed[i]+=part.sectors[i][2];
            }
        }
        if(n<112 || 5*wins<4*n || 2*changed<n)return false;
        int seen=0,good=0;
        for(int i=0;i<12;i++)if(fixed[i]>64){
            ++seen;good+=1.5f*moving[i]<fixed[i];
        }
        return good>=6 && 4*good>=3*seen;
    }
    // A fit can visit the same screen edge dozens of times. Its
    // neighborhood depends only on the two real images. Pack one
    // bit per grid cell for the lifetime of the camera search.
    struct Stencil {
        static constexpr int line=(qw+127)&~127;
        static_assert(((qh+7)/8)*line<=sizeof(Field));
        static_assert(edge>=1 && edge+line+1<=stride);
        const State& s;
        uint8_t* dst;
        bool ready=false;
        static void build(void* ptr,int row,int){
            auto& m=*static_cast<Stencil*>(ptr);
            auto& a=m.s.g[0];auto& b=m.s.g[1];
            auto out=m.dst+row*line;
            int y=row*8;
#ifdef __hexagon__
            for(int x=0;x<line;x+=128){
                V packed=Q6_V_vzero();
                for(int k=0;k<8;k++){
                    V l=load(a.row(y+k)+x),r=load(b.row(y+k)+x);
                    V ceiling=Q6_Vub_vmin_VubVub(l,r),floor=Q6_Vub_vmax_VubVub(l,r);
                    auto touch=[&](int i,int j){
                        V p=load(a.row(j)+i),q=load(b.row(j)+i);
                        ceiling=Q6_Vub_vmax_VubVub(ceiling,Q6_Vub_vmin_VubVub(p,q));
                        floor=Q6_Vub_vmin_VubVub(floor,Q6_Vub_vmax_VubVub(p,q));
                    };
                    touch(x-1,y+k-1);touch(x+1,y+k-1);
                    touch(x-1,y+k+1);touch(x+1,y+k+1);
                    V gap=Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(l,r),Q6_V_vsplat_R(0x10101010));
                    auto set=Q6_Q_vcmp_gt_VubVub(Q6_Vub_vsub_VubVub_sat(ceiling,floor),gap);
                    V bit=Q6_V_vsplat_R(0x01010101u<<k);
                    packed=Q6_V_vmux_QVV(set,Q6_V_vor_VV(packed,bit),packed);
                }
                memcpy(out+x,&packed,sizeof(packed));
            }
#else
            memset(out,0,line);
            for(int k=0;k<8 && y+k<qh;k++)for(int x=0;x<qw;x++)
                if(View::Batch::fixed_edge(a,b,float(x),float(y+k)))out[x]|=uint8_t(1u<<k);
#endif
        }
        template<class Run>
        int prepare(Run run){
            if(ready)return 0;
            int rc=run(build,this,(qh+7)/8);
            ready=!rc;
            return rc;
        }
    };
    struct Fit {
        const Job& j;
        Bank& model;
        const Eighth* levels;
        int iteration=0;
        bool ring=false,final=false;
        Eq part[jobs]{};
        const uint8_t* fixed=nullptr;
    };
    static constexpr int early=6;
    template<class Plane>
    static View::Tap fetch(const Plane& g,float x,float y){
        int u=int(x),v=int(y);
        auto a=g.row(v)+u,b=g.row(v+1)+u;
        float fx=x-u,fy=y-v;
        float du=float(a[1]-a[0]),dv=float(b[0]-a[0]),d=float(b[1]-b[0])-du;
        return {a[0]+fx*du+fy*(dv+fx*d),du+fy*d,dv+fx*d};
    }
    // A moderate turn still needs the exact roll denominator, unlike
    // a shallow fit. At these sample sites |a|, |b| <= 1. With
    // |tx|+|ty| <= .5 and |r| <= .125, |s| <= .501, z > .937 and
    // |t| < .079 since x*tx and y*ty are nonnegative. Every ray uses
    // two Newton steps, with no fold or zero derivative.
    static View::Twist::Point turning(const View::Twist& m,float a,float b){
        float s=a*m.tx+b*m.ty;
        float w=m.r*(a*m.ty-b*m.tx);
        float z=1+m.x*m.tx+m.y*m.ty+w,t=m.r*m.r-w;
        float h=-s/(z+.90f*mag(s));
        // Start with u=|h| <= .6, u <= 2|s| and s*h <= 0.
        // The derivative exceeds .937 + 2u|s| - .237u² >= .851.
        // The next numerator -s(1+u²)+2t*h³ keeps the opposite sign
        // to s, and has magnitude at most |s|(1+1.316u²). Dividing
        // by the derivative preserves u <= 2|s|. It also gives u < .6
        // since .501(1+u²-1.2u) + .158u³ + .143u² < .562
        // throughout [0,.6] by convexity.
        for(int i=0;i<2;i++){
            float h2=h*h;
            float den=z-2*s*h+3*t*h2;
            h-=((s+z*h)+h2*(t*h-s))/den;
        }
        return m.offsets(a,b,h);
    }
    static bool turning_fit(const Fit& t){
        auto a=t.model.axes();
        return t.j.mode>=70 && t.fixed && t.model.k>=0 && t.model.k<=145 &&
               mag(a.tx)+mag(a.ty)<=.5f && mag(a.r)<=.125f && !a.small();
    }

    // On a large horizontal turn, both image borders lose entire
    // columns of the sampled grid. Bound that width before computing
    // rays. This is only valid inside turning_fit's domain.
    static int clipped(View::Twist a,int width){
        if(!(mag(a.x)<=.5f && mag(a.y)<=.5f && a.x*a.tx+a.y*a.ty<=.18f))return 0;
        // For |A| >= .75, |B| <= .563, d bounds |s| below. Positive d
        // fixes the sign of s to that of A*tx.
        const float d=.75f*mag(a.tx)-.563f*mag(a.ty);
        if(!(d>.001f))return 0;
        // Also z < 1.25. For u=|h| before a Newton step, the new
        // magnitude is at least |s|*(1+.684u²)/(1.25+1.002u+.237u²).
        // The ratio exceeds .625 throughout [0,.6]. In the horizontal
        // offset, x and -A*h now agree. The other numerator before
        // multiplying by r*h has size at most .5+.125+.563*.6 < .964.
        // Hence |A|-.964*|r|>.629 and 1+(r*h)² < 1.006.
        // The .001 margin covers floating-point rounding at either edge.
        float drop=.993f*mag(a.x)+.38f*d-.57f*mag(a.r)-.001f;
        return drop>0?low(width/8,int(.5f*width*drop)):0;
    }

    template<bool coarse,bool robust,bool close=false,bool turn=false>
    static void update(void* ptr,int slot,int){
        if constexpr(turn && !coarse){
            const auto& ctx=*static_cast<Fit*>(ptr);
            if(ctx.final && ctx.iteration>=10 && ctx.iteration<22 && ctx.model.k<=2)
                return update_region<coarse,robust,close,turn,true>(ptr,slot);
        }
        update_region<coarse,robust,close,turn,false>(ptr,slot);
    }
    template<bool coarse,bool robust,bool close,bool turn,bool dense>
    static void update_region(void* ptr,int slot){
        static_assert(!turn || (robust && !close));
        static_assert(!close || (robust && !coarse));
        auto& t=*static_cast<Fit*>(ptr);
        const auto& planes=[&](){
            if constexpr(coarse)return t.levels;
            else return t.j.s->g;
        }();
        auto a=t.model.axes();
        float k=t.model.k;
        const bool rim=t.j.mode>=67 && k>145;
        const bool ordinary=close || (!turn && !rim && a.small());
        auto& p=planes[t.j.src&1];
        auto& q=planes[1-(t.j.src&1)];
        auto& e=t.part[slot];e={};
        int it=t.iteration;
        int step=(coarse?7:13)*(H/360)/2;
        if(close || dense || t.final)step=(step+1)/2;
        constexpr int block=coarse?8:4,sw=W/block,sh=H/block;
        constexpr float unit=.5f/block;
        float scale=coarse?1.f/400:it<early+2?1.f/100:1.f/25;
        if(t.ring)scale=coarse?1.f/1600:it<early+4?1.f/900:it<early+9?1.f/225:1.f/25;
        if(close || dense || (t.final && it<22))scale=1.f/100;
        // One step flips the sample parity. All rows of a worker
        // have the same parity and the first offsets are below 2*step.
        static_assert(jobs%2==0);
        int col=2+it*5%step,row=2+it*3%step;
        int parity=(slot+(row>=step))&1;
        int half=!close && !dense && it<2?0:block/2;
        int first=col>=step,stop=sw-2;
        if constexpr(turn && !coarse){
            int left=clipped(a,sw);
            while(col<left){col+=step;first^=1;}
            stop=low(stop,sw-left);
        }
        for(int j=row+slot*step;j<sh-2;j+=step*jobs)for(int i=col,odd=first;i<stop;i+=step,odd^=1){
            int ox=(odd^parity)*half,oy=odd*half;
            float x=View::coord(block*i+block/2+ox-W/2),y=View::coord(block*j+block/2+oy-H/2);
            if(!close && !dense && it<7 && x*x+y*y>(0.28f+it*0.086f)*(0.28f+it*0.086f))continue;
            // The lattice excludes one or more cells at every edge.
            auto d=turn?turning(a,x,y):ordinary?a.inner(x,y):a.at(x,y,rim);
            float dx=d.u*(W*unit),dy=d.v*(W*unit);
            float u=i+(1.f/block)*ox,v=j+(1.f/block)*oy;
            if(!(mag(dx)<u && mag(dy)<v && mag(dx)<(sw-1)-u && mag(dy)<(sh-1)-v))continue;
            // Avoid sampling the two gradients and dividing by
            // a robust weight for a fixed screen edge.
            if constexpr(close || turn){
                // Both coordinates lie inside the grid. The coarse
                // sites reach only the interior of the quarter grid.
                // The half-cell lattice is exact in binary32. Nearest
                // can still round to the outermost cell.
                auto fixed=[&](float x,float y){
                    int i=int(x+.5f),j=int(y+.5f);
                    return i>0 && j>0 && i<qw-1 && j<qh-1 &&
                        ((t.fixed[(j>>3)*Stencil::line+i]>>(j&7))&1);
                };
                if constexpr(coarse){
                    float ux=2*(u+.5f)-.5f,vy=2*(v+.5f)-.5f;
                    if(fixed(ux-2*dx,vy-2*dy) || fixed(ux+2*dx,vy+2*dy))continue;
                }else if(fixed(u-dx,v-dy) || fixed(u+dx,v+dy))continue;
            }else if constexpr(robust){
                float ux=(block*.25f)*(u+.5f)-.5f,vy=(block*.25f)*(v+.5f)-.5f;
                if(View::Batch::fixed_edge(t.j.s->g[0],t.j.s->g[1],ux-block*.25f*dx,vy-block*.25f*dy,t.fixed) ||
                   View::Batch::fixed_edge(t.j.s->g[0],t.j.s->g[1],ux+block*.25f*dx,vy+block*.25f*dy,t.fixed))continue;
            }
            auto tap=[](const auto& plane,float x,float y){
                if constexpr(coarse)return fetch(plane,x,y);
                else return View::sample<true>(plane,x,y);
            };
            auto l=tap(p,u-dx,v-dy),m=tap(q,u+dx,v+dy);
            float z=l.value-m.value;
            float w;
            if constexpr(robust){
                float gradient=l.dx*l.dx+l.dy*l.dy+m.dx*m.dx+m.dy*m.dy;
                w=1/(1+scale*z*z+gradient*(1.f/1024));
            }else w=1/(1+scale*z*z);
            if(!close && !dense && it>=(t.ring?2:4) && it<=6){
                e.residual+=mag(z);e.reference+=diff(p.row(j)[i],q.row(j)[i]);++e.count;
            }else if constexpr(!close && !dense && robust && !coarse){
                if(it>=7 && it<10 && t.j.mode>=64){
                    e.residual+=View::cap(mag(z));
                    e.reference+=low(32,high(1,diff(p.row(j)[i],q.row(j)[i])));
                    ++e.count;
                }
            }
            float gx=unit*(l.dx+m.dx),gy=unit*(l.dy+m.dy);
            // Implicit differentiation of the symmetric endpoints.
            float b=a.r*d.h;
            float sx=(gx+b*gy)*d.inv,sy=(gy-b*gx)*d.inv;
            float tx=(a.tx+b*a.ty)*d.inv,ty=(a.ty-b*a.tx)*d.inv;
            float cx=-a.r*d.v-x,cy=a.r*d.u-y;
            float h=(sx*cx+sy*cy)/(1+a.tx*d.u+a.ty*d.v+d.h*(tx*cx+ty*cy));
            float fx=sx-h*d.h*tx,fy=sy-h*d.h*ty;
            float xx=x+d.h*d.u,yy=y+d.h*d.v;
            if(!close && !dense && k>2) e.add(fx/k-h*xx,fy/k-h*yy,fy*xx-fx*yy,4*(fx*a.tx+fy*a.ty),z,w);
            else e.add(fx-h*k*xx,fy-h*k*yy,fy*xx-fx*yy,-4*h*(a.x*xx+a.y*yy),z,w);
        }
    }
    // Once the sampled center has a constrained turn, every remaining
    // step in the shallow fit uses the same lattice spacing and weights.
    // Recheck the actual camera after each solve.
    static bool close_fit(const Fit& t){
        return t.j.mode>=70 && t.final && !t.ring && t.fixed &&
               t.iteration>=10 && t.iteration<22 && t.model.k<=2 && t.model.axes().small();
    }
    enum class Refine { Normal, Existing, Extreme };
    // The error, as a part of the difference between the frames, that
    // a new proposal has to end below. The second is for a narrow lens
    // whose turn leaves only a part of the image to compare.
    static constexpr float limit=.30f,narrow=.36f;
    // A valid camera is only replaced by a clearly better one.
    static constexpr float margin=.07f;
    static float goal(const View& target){
        float v=target.valid?target.ratio-margin:narrow;
        return v<narrow?v:narrow;
    }
    template<class Run>
    int fit(const Job& j,Run run,View& result,const Eighth* levels,int start=0,bool ring=false,
            bool dense=false,Stencil* edges=nullptr,Refine refine=Refine::Normal,float goal=1){
        Fit t{j,*this,levels};t.ring=ring;t.final=dense;
        float residual=0,short_loss=0;
        int reference=0,count=0,short_base=0;
        // Keep the original dynamic bound through mode 62.
        int last=refine==Refine::Extreme?30:dense?22:ring?28:k>4?36:25;
        // A fresh proposal first widens its disc and tightens its
        // weights. Track the steps after that. The last part of an
        // extreme fit shrinks its steps by itself.
        Settled<4> track;
        bool level=k>2;
        const int settle=ring?early+8:start>=9?start-1:early+3;
        auto place=[&](){
            // The same unknowns as the solver, in pixels at the edge.
            float v[4]={x,y,r,k*(W/4)};
            if(level){v[0]=x*k;v[1]=y*k;v[3]=W/(4*k);}
            return track.add(v);
        };
        if(settle<start)place();
        // The edge map is independent of all camera proposals and
        // sample spacings. Build it once, when the first fit starts.
        if(edges){
            int rc=edges->prepare(run);if(rc)return rc;
            t.fixed=edges->dst;
        }
        for(int i=start;i<(j.mode>=63?last:k>4?36:25);i++){
            t.iteration=i;
            auto fn=j.mode>=63?(i<early?update<true,true>:update<false,true>):
                                (i<early?update<true,false>:update<false,false>);
#ifdef __hexagon__
            if(close_fit(t))fn=update<false,true,true>;
            else if(turning_fit(t))fn=i<early?update<true,true,false,true>:update<false,true,false,true>;
#endif
            int rc=run(fn,&t,jobs);
            if(rc)return rc;
            Eq e=t.part[0];
            for(int k=1;k<jobs;k++)e.merge(t.part[k]);
            // A fresh proposal must reduce error within the first
            // seven updates. Direct proposals also have to show
            // progress on three separate grids by the fifth update.
            if(ring && i>=2 && i<=4){
                short_loss+=e.residual;short_base+=e.reference+e.count;
                if(i==4 && short_loss>.82f*short_base)return 0;
            }
            if(!start && i>=4 && i<=6){
                residual+=e.residual;reference+=e.reference;count+=e.count;
                if(i==6 && residual>0.72f*reference+count)return 0;
                // Most proposals that fail do so against a goal which
                // was out of sight here already. The last twenty
                // steps are a good part of the cost of a fast turn.
                if(i==6 && residual>goal*reference+count)return 0;
                if(i==6){residual=0;reference=count=0;}
            }
            // Reject a poor fresh hypothesis on three finer grids.
            // Cap outliers equally in both scores. A small visible
            // patch on a very wide turn cannot overrule the full fit.
            if(!start && j.mode>=64 && i>=7 && i<10){
                residual+=e.residual;reference+=e.reference;count+=e.count;
                if(i==9 && count>=256 && residual>(goal<.60f?goal:.60f)*reference+.75f*count)return 0;
            }
            float d[4];
            if(!e.solve(d))return 0;
            float norm=mag(d[0])+mag(d[1])+mag(d[2])+mag(d[3]);
            float rate=norm>70?70/norm:i>=early+2?.85f:1.f;
            // Finish a difficult short-focal-length fit on a few
            // more sampling phases with progressively smaller steps.
            if(refine==Refine::Extreme && i>=25){
                float cap=2.f/(i-22);
                if(rate>cap)rate=cap;
            }
            if(ring){
                float scaled=norm;
                if(k>6){
                    float delta=4.f/W*d[3];
                    scaled=(mag(d[0])+mag(d[1]))*.19f+mag(d[2])*.6f+
                        mag(d[0]/k+delta*x*k)+mag(d[1]/k+delta*y*k);
                }
                rate=scaled>70?70/scaled:i>=23?.4f:i>=early+2?.92f:1.f;
            }
            // Use curvature times translation and inverse curvature
            // as the unknowns when the field of view is wide.
            if(k>2){
                float u=x*k+rate*d[0],v=y*k+rate*d[1];
                float level=1/k+rate*(4.f/W)*d[3];
                float limit=j.mode>=67?1.f/256:1.f/144;
                if(level<limit)level=limit;
                k=1/level;
                x=u*level;y=v*level;r+=rate*d[2];
            }else{
                x+=rate*d[0];y+=rate*d[1];r+=rate*d[2];k+=rate*(4.f/W)*d[3];
            }
            if(k<0)k=0;
            bool shallow=j.mode>=65 && k<.55f;
            if(k>(j.mode>=67?257:145) || momentum()>.18f || mag(x)>(shallow?.67f:.45f)*W ||
               mag(y)>(shallow?.73f:.69f)*H)return 0;
            // A short focal estimate may still be moving toward a
            // narrow lens at the last regular iteration.
            if(ring && i==27 && k<2 && norm>4)last=36;
            if(!dense && i>=early+3 && norm<(k>45?.025f:.16f))break;
            if(j.mode<63 || refine==Refine::Extreme || i<settle)continue;
            if(level!=(k>2)){level=k>2;track.reset();}
            if(place()){
                float v[4];
                track.mean(v);
                x=v[0];y=v[1];r=v[2];
                if(level){k=W/(4*v[3]);x=v[0]/k;y=v[1]/k;}
                else k=v[3]*(4.f/W);
                break;
            }
        }
        // With a short focal length the center can move only a few
        // pixels while the outer image still moves by tens of pixels.
        const float bend=j.mode>=63 && k>=6?.085f:.3f;
        if(momentum()<.0001f || (refine!=Refine::Existing && mag(r)<W*.005f && k*(mag(x)+mag(y))<W*bend))return 0;
        auto& m=result.model;
        m.twist=true;m.rim=j.mode>=67 && k>145;
        m.p[0]=x;m.p[1]=y;m.p[3]=r;m.p[4]=x*k;m.p[5]=y*k;
        for(auto& c:m.p)c=View::nearest(128*c)*(1.f/128);
        m.rotation.chord((m.p[0]*m.p[4]+m.p[1]*m.p[5]+m.p[3]*m.p[3])*(1.f/(W*W)));
        View::Batch b{j,m};b.u=m.p[0];b.v=m.p[1];b.fixed=t.fixed;
        int rc=run(View::Batch::validate,&b,jobs);if(rc)return rc;
        bool accept=result.accept(b);
        if(refine==Refine::Existing){
            result.valid=accept&&result.continuity;
            return 0;
        }
        result.valid=accept&&result.continuity&&result.ratio<Bank::limit&&result.relative<.50f;
        if(j.mode>=65 && accept && k<.55f && !result.valid && mag(x)+mag(y)>W*.08f &&
           result.ratio<narrow && result.relative<.58f && supported(b)){
            View::Batch extra{j,m};
            extra.shifted=true;extra.u=m.p[0];extra.v=m.p[1];extra.fixed=t.fixed;
            if((rc=run(View::Batch::validate,&extra,jobs)))return rc;
            View check;
            if(check.accept(extra) && check.ratio<.38f && check.relative<.62f && supported(extra)){
                result.partial=true;result.continuity=true;result.valid=true;
            }
        }
        // A steep vertical turn leaves a thin horizontal strip.
        // Demand evidence twice on a denser grid before accepting it.
        if(j.mode>=67 && accept && !result.valid && k<.55f && mag(y)>.40f*H &&
           result.ratio<.26f && result.relative<.40f){
            for(int shift=0;shift<2;shift++){
                View::Batch extra{j,m};
                extra.tight=true;extra.shifted=shift;
                extra.u=m.p[0];extra.v=m.p[1];extra.fixed=t.fixed;
                if((rc=run(View::Batch::validate,&extra,jobs)))return rc;
                View check;
                if(!check.accept(extra) || check.ratio>=.26f || check.relative>=.40f || !supported(extra))
                    return 0;
            }
            result.partial=true;result.continuity=true;result.valid=true;
        }
        return 0;
    }
    // The ordinary fit includes the HUD in its error. A constrained
    // turn can mask fixed edges. Before switching to a whole-frame
    // projection, compare them on exactly the same visible scene sites.
    struct Overlap {
        const Job& j;
        const View::Model& prior;
        const View::Model& trial;
        const uint8_t* fixed;
        struct Loss {float before=0,after=0;int sites=0;};
        Loss part[jobs]{};
        static void compare(void* p,int slot,int){
            auto& o=*static_cast<Overlap*>(p);
            auto& a=o.j.s->g[o.j.src&1];auto& b=o.j.s->g[1-(o.j.src&1)];
            auto& sums=o.part[slot];
            const View::Rays before(o.prior),after(o.trial);
            auto common=[&](int x,int y,float u,float v){
                return View::inside(x,y,u,v) &&
                       !View::Batch::fixed_edge(a,b,x-u,y-v,o.fixed) &&
                       !View::Batch::fixed_edge(a,b,x+u,y+v,o.fixed);
            };
            constexpr int step=View::step;
            for(int y=6+slot*step;y<qh-1;y+=jobs*step)for(int x=7;x<qw-1;x+=step){
                float px=View::coord(4*x+2-W/2),py=View::coord(4*y+2-H/2);
                float u,v,dx,dy;
                before.at(px,py,u,v);
                after.at(px,py,dx,dy);
                u*=.125f;v*=.125f;dx*=.125f;dy*=.125f;
                if(!common(x,y,u,v) || !common(x,y,dx,dy))continue;
                sums.before+=View::cap(View::error(a,b,x,y,u,v));
                sums.after+=View::cap(View::error(a,b,x,y,dx,dy));
                ++sums.sites;
            }
        }
        bool better()const{
            Loss all;
            for(auto c:part){all.before+=c.before;all.after+=c.after;all.sites+=c.sites;}
            return all.sites>=32 && all.after<.90f*all.before;
        }
    };
    // At a strong roll the polynomial may agree well at the
    // symmetric centers yet miss the endpoint of its rendered arc.
    // Check the actual signed step from each real image to the other.
    static bool lands(const Job& j,const View::Model& before,const View::Model& after){
        float a=0,b=0;
        int n=0;
        constexpr int step=qw/18;
        for(int y=step/2;y<qh-1;y+=step)for(int x=step/2;x<qw-1;x+=step){
            int next=((x+y)/step)&1;
            const auto& from=j.s->g[(j.src&1)^next];
            const auto& to=j.s->g[(j.src&1)^next^1];
            auto loss=[&](const View::Model& m){
                float u=View::coord(x*4+2-W/2),v=View::coord(y*4+2-H/2);
                auto d=Project::Step(u,v,m).tap(0,next?-1.f:1.f);
                float px=x+.25f*d.x+d.fx*(1.f/64),py=y+.25f*d.y+d.fy*(1.f/64);
                if(!(px>=0 && px<qw-1 && py>=0 && py<qh-1))return -1.f;
                return View::cap(mag(from.row(y)[x]-View::sample(to,px,py).value));
            };
            float p=loss(before),q=loss(after);
            if(p>=0 && q>=0){a+=p;b+=q;n++;}
        }
        return n>=48 && b<.91f*a;
    }
    // Near a pure roll, a subpixel center shift is too small to
    // determine the focal length. At a short focal length the bend
    // can still move the rim by tens of pixels. Use curvature as the
    // stable starting quantity, then fit all four parameters again.
    template<class Run>
    static int pivot(const Job& j,View& v,const Eighth* levels,Run run,Stencil* edges){
        if(!v.valid || !v.continuity || v.partial || v.translation ||
           v.model.shape!=View::Model::General || !Project{v}.strong())return 0;
        const auto& m=v.model;
        auto p=m.p;
        if(mag(p[3])<.04f*W || p[0]*p[0]+p[1]*p[1]>W*W*.0004f ||
           mag(p[2])>2 || mag(p[4])+mag(p[5])>W*.20f)return 0;
        float span=p[0]*p[0]+p[1]*p[1],dot=p[0]*p[4]+p[1]*p[5];
        bool center=!m.twist && (mag(p[4])+mag(p[5])<8.f || (span>=16 && dot<4*span));
        float k0=center?(dot>0 && span>.0001f && dot<144*span?dot/span:1.f):16.f;
        Bank trial{center?p[0]:p[4]/k0,center?p[1]:p[5]/k0,p[3],k0};
        if(!(trial.momentum()<.18f))return 0;
        View candidate;
        int rc=trial.fit(j,run,candidate,levels,10,false,true,edges,Refine::Existing);
        if(!rc && candidate.valid && Project{candidate}.strong()){
            bool better=candidate.ratio<v.ratio*(m.twist?.94f:1.08f) &&
                        candidate.relative<v.relative*(m.twist?.96f:1.08f);
            if(better || (!m.twist && lands(j,m,candidate.model)))v=candidate;
        }
        return rc;
    }
    // A small roll may first look like a general perspective change.
    // Use that estimate to seed the four rotation parameters. The
    // trial can only replace an already continuous camera.
    template<class Run>
    static int constrain(const Job& j,const View& v,View& trial,const Eighth* levels,Run run,Stencil* edges){
        const auto& m=v.model;
        if(!v.valid || m.twist || v.translation || !v.continuity || m.shape==View::Model::Depth ||
           m.shape==View::Model::Equidistant || m.shape==View::Model::Panini || mag(m.p[2])>W*.02f)return 0;
        // A strong one-axis fit already models a level yaw or pitch.
        // When the other axis and roll are subpixel, the coarser
        // residual can favor a worse guide after adding a free axis.
        if(Project{v}.strong() && mag(m.p[2])+mag(m.p[3])<.5f &&
           (mag(m.p[0])+mag(m.p[4])<.5f || mag(m.p[1])+mag(m.p[5])<.5f))return 0;
        float x,y;
        View::symmetric(m,0,0,x,y);
        float span=m.p[0]*m.p[0]+m.p[1]*m.p[1];
        float k=span>=2?(m.p[4]*m.p[0]+m.p[5]*m.p[1])/span:0;
        if(k<.02f || k>(j.mode>=67?257:145))return 0;
        float r=m.p[3]/(1.f+k*(x*x+y*y)*(1.f/(W*W)));
        Bank z{x,y,r,k};
        if(!(z.momentum()>=.0001f && z.momentum()<.18f))return 0;
        return z.fit(j,run,trial,levels,10,false,true,edges,Refine::Existing);
    }
    template<class Run>
    static int settle(const Job& j,View& v,const Eighth* levels,Run run,Stencil* edges=nullptr){
        if(!v.valid || !v.model.twist || v.ratio<.145f)return 0;
        const auto& p=v.model.p;
        float k=(p[0]*p[4]+p[1]*p[5])/(p[0]*p[0]+p[1]*p[1]+1.e-9f);
        if(k<0 || k>(j.mode>=67?257:145))return 0;
        Bank z{p[0],p[1],p[3],k};
        // Extreme turns amplify a small center error at the rim.
        // Give the sparse fit time to converge before dense sampling.
        bool steep=j.mode>=65 && k>=45 && v.ratio>.2f;
        if(steep){
            Bank warm=z;
            View coarse;
            int rc=warm.fit(j,run,coarse,levels,13,false,false,edges);
            if(rc)return rc;
            if(coarse.valid && coarse.ratio<v.ratio*.98f && coarse.relative<v.relative){
                v=coarse;
                z=warm;
            }
        }
        View next;
        auto finish=steep && z.k>40?Refine::Extreme:Refine::Normal;
        int rc=z.fit(j,run,next,levels,10,false,true,edges,finish);
        if(rc)return rc;
        if(next.valid && next.ratio<v.ratio*1.04f && next.relative<v.relative*1.04f)v=next;
        return 0;
    }
    struct Initial {
        static constexpr int count=12;
        struct Proposal {
            Move m{};
            int cost=1<<28;
            int spin=0;
        };
        const Eighth& a;
        const Eighth& b;
        Proposal patch[count]{};
        int size=0;
        void collect(const Move* rows,int n,int still){
            patch[0].m={0,0,still};
            for(size=1;size<count;size++){
                Move best{0,0,1<<28};
                for(int i=0;i<n;i++){
                    auto p=rows[i];
                    if(p.cost>=best.cost)continue;
                    bool separate=true;
                    for(int j=0;j<size;j++){
                        if(distance(patch[j].m,p)<=(j?2:0)){separate=false;break;}
                    }
                    if(separate)best=p;
                }
                if(best.cost==1<<28)break;
                patch[size].m=best;
            }
        }
        // Find the tangential component before estimating curvature.
        // Four rings of 16 probes. Sample both ends symmetrically so
        // the center proposal remains valid as the camera rolls.
        struct Rings {
            struct Probe {int8_t x,y,u,v;};
            Probe probes[17][64]{};
            // Each displacement in a row has the same two centers. The
            // widest ring remains inside both images horizontally. For
            // taller vertical displacements only the y limits can clip.
            constexpr Rings(){
                constexpr int X[]={16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6,0,6,11,15};
                constexpr int Y[]={0,6,11,15,16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6};
                for(int r=-8;r<=8;r++)for(int j=0;j<4;j++)for(int i=0;i<16;i++){
                    int radius=(8+6*j)*(H/360)/2;
                    int u=(X[i]*radius+8)>>4,v=(Y[i]*radius+8)>>4;
                    int dx=(r*v+16)>>5,dy=(r*u+16)>>5;
                    probes[r+8][j*16+i]={int8_t(u+dx),int8_t(v-dy),int8_t(u-dx),int8_t(v+dy)};
                }
            }
            static constexpr int extent=(H/360)*16+(H/360+1)/2;
            static_assert(ew/2-(H==720?30:48)>extent);
        };
        template<bool clip>
        static void compare(const Initial& z,Proposal& p,int ax,int ay,int bx,int by){
            static constexpr Rings rings{};
            int r=-8;
            for(const auto& ring:rings.probes){
                int error=0;
                for(auto d:ring){
                    if(clip && (unsigned(ay+d.y)>=eh || unsigned(by+d.v)>=eh))error+=24;
                    else error+=low(32,diff(z.a.y[ay+d.y][128+ax+d.x],z.b.y[by+d.v][128+bx+d.u]));
                }
                int score=9*error+2*p.m.cost;
                if(score<p.cost){p.spin=r;p.cost=score;}
                r++;
            }
        }
        static void inspect(void* ptr,int task,int){
            auto& z=*static_cast<Initial*>(ptr);
            auto& p=z.patch[task];
            auto m=p.m;
            int ax=ew/2-(m.x>>1),ay=eh/2-(m.y>>1);
            int bx=ax+m.x,by=ay+m.y;
            constexpr int reach=Rings::extent;
            if(ay>=reach && by>=reach && ay+reach<eh && by+reach<eh)compare<false>(z,p,ax,ay,bx,by);
            else compare<true>(z,p,ax,ay,bx,by);
        }
    };
    struct Lens {
        const Turn& turn;
        int spin;
        struct Result {int cost=1<<28;float r=0,k=0;};
        Result result[5]{};
        static void grade(void* ptr,int task,int){
            auto& g=*static_cast<Lens*>(ptr);
            const auto& t=g.turn;
            auto& best=g.result[task];
            float v=(g.spin*2+task-2)*(W/64.f);
            static constexpr float test[]={0,.125f,.25f,.5f,.75f,1,1.5f,2,3};
            for(float k:test){
                int cost=t.grade(v,k);
                if(cost<best.cost)best={cost,v,k};
                if(!t.model.p[0]&&!t.model.p[1])break;
            }
        }
    };
    template<class Run>
    static int polish(const Job& j,View& v,const Eighth* levels,Run run,Stencil* edges=nullptr){
        auto& p=v.model.p;
        if(!v.valid || v.model.twist || v.model.shape!=View::Model::General ||
           mag(p[2])>W*.02f)return 0;
        float span=p[0]*p[0]+p[1]*p[1];
        float k=span>=2?(p[0]*p[4]+p[1]*p[5])/span:0;
        if(k<0)k=0;
        if(k>(j.mode>=67?256:144))return 0;
        float curve=mag(p[4])+mag(p[5]);
        bool wide=j.mode>=63 && k>6 && v.ratio>.24f && curve>W*.08f;
        if(!wide && mag(p[3])<W*.0125f && curve<W*.3f)return 0;
        float x,y;
        View::symmetric(v.model,0,0,x,y);
        float r=p[3]/(1+k*(x*x+y*y)*(1.f/(W*W)));
        Bank z{x,y,r,k};
        if(z.momentum()>.18f)return 0;
        int start=v.ratio<.14f?9:4;
        // Near the horizon an unconstrained field can recover roll
        // accurately but underestimate radial motion. Keep the center
        // and roll, then test a few larger curvatures before fitting.
        if(v.ratio>.28f && k>4){
            const auto& prev=levels[j.src&1];
            const auto& next=levels[1-(j.src&1)];
            int best=score<4,20>(prev,next,z.axes());
            constexpr float scales[]={1.5f,2.f,3.f,4.f,6.f};
            for(float scale:scales){
                Bank trial{x,y,r,k*scale};
                float ceiling=j.mode>=67?256:144;
                if(trial.k>ceiling)trial.k=ceiling;
                if(trial.momentum()>.18f)break;
                int cost=challenger<4,20>(prev,next,trial.axes(),best,j.mode>=70);
                if(cost<best){best=cost;z=trial;}
                if(trial.k==ceiling)break;
            }
            start=0;
        }
        View checked;
        int rc=z.fit(j,run,checked,levels,start,false,false,edges);if(rc)return rc;
        if(checked.valid && checked.ratio<=v.ratio*1.03f && checked.relative<v.relative*1.1f)v=checked;
        return 0;
    }
    static void another(void* ctx,int slot,int){
        auto& t=*static_cast<Turn*>(ctx);
        constexpr int limit=H==720?60:96;
        for(int v=slot-t.extra;v<=t.extra;v+=jobs){
            auto& best=t.row[t.extra+v];
            auto record=[&](int x,int cost){if(cost<best.cost)best={x,v,cost};};
            int y=eh/2-t.half-(v>>1);
            t.scan<-limit,limit,false,1,true>(v,y,record);
            t.scan<-limit,limit,false,-1,true>(v,y,record);
        }
    }
    // Cheap first estimate of the two symmetric displacements. Use
    // one rational approximation on the sparse grids and reserve
    // the implicit solve for fitting the best-scoring hypothesis.
    struct Endpoints {
        int x,y,u,v;
        constexpr bool visible()const{
            return unsigned(x)<ew && unsigned(u)<ew && unsigned(y)<eh && unsigned(v)<eh;
        }
    };
    static constexpr Endpoints sample(View::Twist a,int i,int j){
        int u=ew/2+i*(ew/25),v=eh/2+j*(ew/25);
        float x=View::coord(u*8+4-W/2),y=View::coord(v*8+4-H/2);
        return site(a,u,v,x,y);
    }
    static constexpr Endpoints site(View::Twist a,int u,int v,float x,float y){
        float s=a.tx*x+a.ty*y;
        float div=1+a.tx*a.x+a.ty*a.y+a.r*(a.ty*x-a.tx*y)+s*s;
        float gain=1/div,dot=gain*s,q=dot*a.r;
        float dx=a.x-a.r*y+x*dot,dy=a.y+a.r*x+y*dot;
        int n=View::nearest((dx+q*dy)*ew),m=View::nearest((dy-q*dx)*ew);
        int x0=u-(n>>1),y0=v-(m>>1);
        return {x0,y0,x0+n,y0+m};
    }
    template<int radius,int radius2>
    static int score(const Eighth& prev,const Eighth& next,View::Twist a){
        int sum=0;
        for(int j=-radius;j<=radius;j++)for(int i=-radius;i<=radius;i++){
            if(i*i+j*j>radius2)continue;
            auto p=sample(a,i,j);
            if(!p.visible())sum+=24;
            else sum+=low(32,diff(prev.row(p.y)[p.x],next.row(p.v)[p.u]));
        }
        return sum;
    }
    // Candidate costs are sums of nonnegative integers. A tie keeps
    // the first trial, so later trials need no further observations
    // once they meet the best completed cost.
    template<int radius,int radius2>
    struct Visits {
        struct Site {int u,v;float x,y;};
        static constexpr int count(){
            int n=0;
            for(int j=-radius;j<=radius;j++)for(int i=-radius;i<=radius;i++)n+=i*i+j*j<=radius2;
            return n;
        }
        Site cells[count()]{};
        constexpr Visits(){
            int k=0;
            for(int d=radius2;d>=0;--d)
                for(int j=-radius;j<=radius;j++)for(int i=-radius;i<=radius;i++){
                    int z=i*i+j*j;
                    if(d!=z)continue;
                    int u=ew/2+i*(ew/25),v=eh/2+j*(ew/25);
                    float x=View::coord(u*8+4-W/2),y=View::coord(v*8+4-H/2);
                    cells[k++]={u,v,x,y};
                }
        }
    };
    template<int radius,int radius2>
    static int challenger(const Eighth& prev,const Eighth& next,View::Twist a,int bound,bool stop){
        if(!stop)return score<radius,radius2>(prev,next,a);
        // The outer sites see the greatest effect of a poor roll or
        // focal length. Each one contributes once in the integer sum.
        static constexpr Visits<radius,radius2> visits;
        int sum=0;
        for(auto z:visits.cells){
            auto p=site(a,z.u,z.v,z.x,z.y);
            if(!p.visible())sum+=24;
            else sum+=low(32,diff(prev.row(p.y)[p.x],next.row(p.v)[p.u]));
            if(sum>=bound)break;
        }
        return sum;
    }
    struct Wide {
        const Turn& t;
        float x,y;
        int spin;
        struct Trial {float x=0,y=0,r=0,k=0;int cost=1<<28;};
        bool stop;
        Trial tests[5]{};
        static void grade(void* ctx,int id,int){
            auto& a=*static_cast<Wide*>(ctx);
            auto& pick=a.tests[id];
            float x=a.x,y=a.y,r=(a.spin*2+id-2)*(W/64.f);
            auto test=[&](float u,float v,float k){
                Bank trial{u,v,r,k};
                if(trial.momentum()>.2f)return;
                int cost=challenger<4,20>(a.t.a,a.t.b,trial.axes(),pick.cost,a.stop);
                if(cost<pick.cost)pick={u,v,r,k,cost};
            };
            if(!x&&!y){
                test(0,0,0);
                for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++)if(i||j){
                    static constexpr float qs[]={12,32,56,79,105,135};
                    for(float q:qs)test(i*5.f,j*5.f,q);
                }
            }else{
                float len=x*x+y*y;
                float n=4.5f/__builtin_sqrtf(len);
                static constexpr float ks[]={0,.25f,.5f,1,2,3,4,5.5f,7.5f,10,14,18,24,32,44,58,76,100,128};
                for(float q:ks){
                    test(x,y,q);
                    if(q<5 || len>W*W*.025f)continue;
                    test(x-n*y,y+n*x,q);test(x+n*y,y-n*x,q);
                }
            }
        }
    };
    // One last search with free roll around the best center match.
    struct Wheel {
        const Turn& t;
        Move center;
        static constexpr int groups=4;
        struct Trial {float r=0,k=0;int cost=1<<28;};
        bool stop;
        Trial best[groups]{};
        static void grade(void* ctx,int id,int){
            auto& w=*static_cast<Wheel*>(ctx);
            auto& best=w.best[id];
            float x=w.center.x,y=w.center.y;
            constexpr float ks[]={0,.5f,1,2,4,8,15,25,41,64};
            for(int l=0;l<4;l++){
                float r=(id*4+l-8)*(ew/32.f);
                for(float k:ks){
                    if((k*(x*x+y*y)+r*r)>.19f*ew*ew)continue;
                    View::Twist a{x/ew,y/ew,r/ew,x*(k/ew),y*(k/ew)};
                    int cost=challenger<3,13>(w.t.a,w.t.b,a,best.cost,w.stop);
                    if(cost<best.cost)best={8*r,k,cost};
                    if(x==0 && y==0)break;
                }
            }
        }
    };
    static void consider(View& target,const View& out){
        if(out.valid && (!target.valid || (out.ratio+margin<target.ratio && out.relative<target.relative)))target=out;
    }
    // The three fallback searches can independently propose exactly
    // the same initial turn. When a normal fit has already rejected
    // that seed, the images, stencil, iteration schedule and goal
    // are still identical. Keep only failed starts from this search.
    bool matches(const Bank* failed)const{
        static_assert(sizeof(Bank)==4*sizeof(float));
        return failed && !memcmp(this,failed,sizeof(Bank));
    }
    template<class Run>
    static int third(Turn& turn,const Job& j,View& target,Run run,Stencil* edges=nullptr,
                     const Bank* first=nullptr,const Bank* next=nullptr){
        Move best{0,0,1<<28};
        for(auto m:turn.row)if(m.cost<best.cost)best=m;
        if(best.cost>3050)return 0;
        Wheel w{turn,best,j.mode>=70};
        int rc=run(Wheel::grade,&w,Wheel::groups);if(rc)return rc;
        Wheel::Trial choice;
        for(auto p:w.best)if(p.cost<choice.cost)choice=p;
        Bank model{8.f*best.x,8.f*best.y,choice.r,choice.k};
        if(j.mode>=70 && (model.matches(first) || model.matches(next)))return 0;
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges,Refine::Normal,goal(target))))return rc;
        consider(target,out);
        return 0;
    }
    template<class Run>
    static int second(Turn& turn,const Job& j,View& target,Run run,Stencil* edges=nullptr,
                      const Bank* first=nullptr){
        int rc=run(another,&turn,jobs);
        if(rc)return rc;
        Initial z{turn.a,turn.b};
        z.collect(turn.row,2*Turn::extra+1,turn.still);
        if((rc=run(Initial::inspect,&z,z.size)))return rc;
        Initial::Proposal best;
        for(auto& p:z.patch)if(p.cost<best.cost)best=p;
        if(best.cost>864*20)return third(turn,j,target,run,edges,first);
        Wide w{turn,8.f*best.m.x,8.f*best.m.y,best.spin,j.mode>=70};
        if((rc=run(Wide::grade,&w,5)))return rc;
        Wide::Trial trial;
        for(auto p:w.tests)if(p.cost<trial.cost)trial=p;
        const Bank seed{trial.x,trial.y,trial.r,trial.k};
        if(j.mode>=70 && seed.matches(first))return third(turn,j,target,run,edges,first);
        Bank model=seed;
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges,Refine::Normal,goal(target))))return rc;
        if(out.valid)consider(target,out);
        else return third(turn,j,target,run,edges,first,&seed);
        return 0;
    }
    template<class Run>
    static int find(Turn& turn,const Job& j,View& target,Run run,Stencil* edges=nullptr){
        if(local(j,turn.a,turn.b) || !comparable(turn.a,turn.b))return 0;
        Initial z{turn.a,turn.b};
        z.collect(turn.row,2*Turn::extra+1,turn.still);
        int rc=run(Initial::inspect,&z,z.size);if(rc)return rc;
        Initial::Proposal best;
        for(auto& p:z.patch)if(p.cost<best.cost)best=p;
        if(best.cost>864*20)return second(turn,j,target,run,edges);
        turn.model.p[0]=8.f*best.m.x;turn.model.p[1]=8.f*best.m.y;
        Lens g{turn,best.spin};
        if((rc=run(Lens::grade,&g,5)))return rc;
        Lens::Result p;
        for(auto v:g.result)if(v.cost<p.cost)p=v;
        const Bank seed{turn.model.p[0],turn.model.p[1],p.r,p.k};
        Bank model=seed;
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges,Refine::Normal,goal(target))))return rc;
        if(out.valid)consider(target,out);
        else return second(turn,j,target,run,edges,&seed);
        return 0;
    }
};
} // namespace zr::adaptive
