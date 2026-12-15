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
    View::Twist axes()const{return {x/W,y/W,r/W,x*(k/W),y*(k/W)};}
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
    template<bool coarse,bool robust>
    static void update(void* ptr,int slot,int){
        auto& t=*static_cast<Fit*>(ptr);
        const auto& planes=[&](){
            if constexpr(coarse)return t.levels;
            else return t.j.s->g;
        }();
        auto a=t.model.axes();
        float k=t.model.k;
        auto& p=planes[t.j.src&1];
        auto& q=planes[1-(t.j.src&1)];
        auto& e=t.part[slot];e={};
        int it=t.iteration;
        int step=(coarse?7:13)*(H/360)/2;
        if(t.final)step=(step+1)/2;
        constexpr int block=coarse?8:4,sw=W/block,sh=H/block;
        constexpr float unit=.5f/block;
        float scale=coarse?1.f/400:it<early+2?1.f/100:1.f/25;
        if(t.ring)scale=coarse?1.f/1600:it<early+4?1.f/900:it<early+9?1.f/225:1.f/25;
        if(t.final && it<22)scale=1.f/100;
        for(int j=2+it*3%step+slot*step;j<sh-2;j+=step*jobs)for(int i=2+it*5%step;i<sw-2;i+=step){
            int ox=it<2?0:(block/2)*((i/step+j/step)&1),oy=it<2?0:(block/2)*(i/step&1);
            float x=View::coord(block*i+block/2+ox-W/2),y=View::coord(block*j+block/2+oy-H/2);
            if(it<7 && x*x+y*y>(0.28f+it*0.086f)*(0.28f+it*0.086f))continue;
            auto d=a.at(x,y);
            float dx=d.u*(W*unit),dy=d.v*(W*unit);
            float u=i+(1.f/block)*ox,v=j+(1.f/block)*oy;
            if(!(mag(dx)<u && mag(dy)<v && mag(dx)<(sw-1)-u && mag(dy)<(sh-1)-v))continue;
            auto l=fetch(p,u-dx,v-dy),m=fetch(q,u+dx,v+dy);
            float z=l.value-m.value;
            float w;
            if constexpr(robust){
                float gradient=l.dx*l.dx+l.dy*l.dy+m.dx*m.dx+m.dy*m.dy;
                w=1/(1+scale*z*z+gradient*(1.f/1024));
                float ux=(block*.25f)*(u+.5f)-.5f,vy=(block*.25f)*(v+.5f)-.5f;
                if(View::Batch::fixed_edge(t.j.s->g[0],t.j.s->g[1],ux-block*.25f*dx,vy-block*.25f*dy,t.fixed) ||
                   View::Batch::fixed_edge(t.j.s->g[0],t.j.s->g[1],ux+block*.25f*dx,vy+block*.25f*dy,t.fixed))continue;
            }else w=1/(1+scale*z*z);
            if(it>=(t.ring?2:4) && it<=6){
                e.residual+=mag(z);e.reference+=diff(p.row(j)[i],q.row(j)[i]);++e.count;
            }else if constexpr(robust && !coarse){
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
            if(k>2) e.add(fx/k-h*xx,fy/k-h*yy,fy*xx-fx*yy,4*(fx*a.tx+fy*a.ty),z,w);
            else e.add(fx-h*k*xx,fy-h*k*yy,fy*xx-fx*yy,-4*h*(a.x*xx+a.y*yy),z,w);
        }
    }
    enum class Refine { Normal, Existing, Extreme };
    template<class Run>
    int fit(const Job& j,Run run,View& result,const Eighth* levels,int start=0,bool ring=false,
            bool dense=false,Stencil* edges=nullptr,Refine refine=Refine::Normal){
        Fit t{j,*this,levels};t.ring=ring;t.final=dense;
        float residual=0,short_loss=0;
        int reference=0,count=0,short_base=0;
        // Keep the original dynamic bound through mode 62.
        int limit=refine==Refine::Extreme?30:dense?22:ring?28:k>4?36:25;
        for(int i=start;i<(j.mode>=63?limit:k>4?36:25);i++){
            // Wait until the weak proposals have failed their early
            // checks. A later fit of this pair can reuse the same table.
            if(edges && (edges->ready || i>early)){
                int rc=edges->prepare(run);if(rc)return rc;
                t.fixed=edges->dst;
            }
            t.iteration=i;
            auto fn=j.mode>=63?(i<early?update<true,true>:update<false,true>):
                                (i<early?update<true,false>:update<false,false>);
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
                if(i==6){residual=0;reference=count=0;}
            }
            // Reject a poor fresh hypothesis on three finer grids.
            // Cap outliers equally in both scores. A small visible
            // patch on a very wide turn cannot overrule the full fit.
            if(!start && j.mode>=64 && i>=7 && i<10){
                residual+=e.residual;reference+=e.reference;count+=e.count;
                if(i==9 && count>=256 && residual>.60f*reference+.75f*count)return 0;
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
                if(level<1.f/144)level=1.f/144;
                k=1/level;
                x=u*level;y=v*level;r+=rate*d[2];
            }else{
                x+=rate*d[0];y+=rate*d[1];r+=rate*d[2];k+=rate*(4.f/W)*d[3];
            }
            if(k<0)k=0;
            bool shallow=j.mode>=65 && k<.55f;
            if(k>145 || momentum()>.18f || mag(x)>(shallow?.67f:.45f)*W ||
               mag(y)>(shallow?.73f:.69f)*H)return 0;
            // A short focal estimate may still be moving toward a
            // narrow lens at the last regular iteration.
            if(ring && i==27 && k<2 && norm>4)limit=36;
            if(!dense && i>=early+3 && norm<(k>45?.025f:.16f))break;
        }
        // With a short focal length the center can move only a few
        // pixels while the outer image still moves by tens of pixels.
        const float bend=j.mode>=63 && k>=6?.085f:.3f;
        if(momentum()<.0001f || (refine!=Refine::Existing && mag(r)<W*.005f && k*(mag(x)+mag(y))<W*bend))return 0;
        auto& m=result.model;
        m.twist=true;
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
        result.valid=accept&&result.continuity&&result.ratio<.30f&&result.relative<.50f;
        if(j.mode>=65 && accept && k<.55f && !result.valid && mag(x)+mag(y)>W*.08f &&
           result.ratio<.36f && result.relative<.58f && supported(b)){
            View::Batch extra{j,m};
            extra.shifted=true;extra.u=m.p[0];extra.v=m.p[1];extra.fixed=t.fixed;
            if((rc=run(View::Batch::validate,&extra,jobs)))return rc;
            View check;
            if(check.accept(extra) && check.ratio<.38f && check.relative<.62f && supported(extra)){
                result.partial=true;result.continuity=true;result.valid=true;
            }
        }
        return 0;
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
        if(k<.02f || k>145)return 0;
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
        if(k<0 || k>145)return 0;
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
        if(k>144)return 0;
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
                if(trial.k>144)trial.k=144;
                if(trial.momentum()>.18f)break;
                int cost=score<4,20>(prev,next,trial.axes());
                if(cost<best){best=cost;z=trial;}
                if(trial.k==144)break;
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
            t.scan<-limit,limit,false,1>(v,y,record);
            t.scan<-limit,limit,false,-1>(v,y,record);
        }
    }
    // Cheap first estimate of the two symmetric displacements. Use
    // one rational approximation on the sparse grids and reserve
    // the implicit solve for fitting the best-scoring hypothesis.
    template<int radius,int radius2>
    static int score(const Eighth& prev,const Eighth& next,View::Twist a){
        int sum=0;
        for(int j=-radius;j<=radius;j++)for(int i=-radius;i<=radius;i++){
            if(i*i+j*j>radius2)continue;
            int u=ew/2+i*(ew/25),v=eh/2+j*(ew/25);
            float x=View::coord(u*8+4-W/2),y=View::coord(v*8+4-H/2);
            float s=a.tx*x+a.ty*y;
            float div=1+a.tx*a.x+a.ty*a.y+a.r*(a.ty*x-a.tx*y)+s*s;
            float gain=1/div,dot=gain*s,q=dot*a.r;
            float dx=a.x-a.r*y+x*dot,dy=a.y+a.r*x+y*dot;
            int n=View::nearest((dx+q*dy)*ew),m=View::nearest((dy-q*dx)*ew);
            int x0=u-(n>>1),y0=v-(m>>1);
            if(unsigned(x0)>=ew || unsigned(x0+n)>=ew || unsigned(y0)>=eh || unsigned(y0+m)>=eh)sum+=24;
            else sum+=low(32,diff(prev.row(y0)[x0],next.row(y0+m)[x0+n]));
        }
        return sum;
    }
    struct Wide {
        const Turn& t;
        float x,y;
        int spin;
        struct Trial {float x=0,y=0,r=0,k=0;int cost=1<<28;};
        Trial tests[5]{};
        static void grade(void* ctx,int id,int){
            auto& a=*static_cast<Wide*>(ctx);
            auto& pick=a.tests[id];
            float x=a.x,y=a.y,r=(a.spin*2+id-2)*(W/64.f);
            auto test=[&](float u,float v,float k){
                Bank trial{u,v,r,k};
                if(trial.momentum()>.2f)return;
                int cost=score<4,20>(a.t.a,a.t.b,trial.axes());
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
                    int cost=score<3,13>(w.t.a,w.t.b,{x/ew,y/ew,r/ew,x*(k/ew),y*(k/ew)});
                    if(cost<best.cost)best={8*r,k,cost};
                    if(x==0 && y==0)break;
                }
            }
        }
    };
    static void consider(View& target,const View& out){
        if(out.valid && (!target.valid || (out.ratio+.07f<target.ratio && out.relative<target.relative)))target=out;
    }
    template<class Run>
    static int third(Turn& turn,const Job& j,View& target,Run run,Stencil* edges=nullptr){
        Move best{0,0,1<<28};
        for(auto m:turn.row)if(m.cost<best.cost)best=m;
        if(best.cost>3050)return 0;
        Wheel w{turn,best};
        int rc=run(Wheel::grade,&w,Wheel::groups);if(rc)return rc;
        Wheel::Trial choice;
        for(auto p:w.best)if(p.cost<choice.cost)choice=p;
        Bank model{8.f*best.x,8.f*best.y,choice.r,choice.k};
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges)))return rc;
        consider(target,out);
        return 0;
    }
    template<class Run>
    static int second(Turn& turn,const Job& j,View& target,Run run,Stencil* edges=nullptr){
        int rc=run(another,&turn,jobs);
        if(rc)return rc;
        Initial z{turn.a,turn.b};
        z.collect(turn.row,2*Turn::extra+1,turn.still);
        if((rc=run(Initial::inspect,&z,z.size)))return rc;
        Initial::Proposal best;
        for(auto& p:z.patch)if(p.cost<best.cost)best=p;
        if(best.cost>864*20)return third(turn,j,target,run,edges);
        Wide w{turn,8.f*best.m.x,8.f*best.m.y,best.spin};
        if((rc=run(Wide::grade,&w,5)))return rc;
        Wide::Trial trial;
        for(auto p:w.tests)if(p.cost<trial.cost)trial=p;
        Bank model{trial.x,trial.y,trial.r,trial.k};
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges)))return rc;
        if(out.valid)consider(target,out);
        else return third(turn,j,target,run,edges);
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
        Bank model{turn.model.p[0],turn.model.p[1],p.r,p.k};
        View out;
        if((rc=model.fit(j,run,out,turn.levels,0,false,false,edges)))return rc;
        if(out.valid)consider(target,out);
        else return second(turn,j,target,run,edges);
        return 0;
    }
};
} // namespace zr::adaptive
