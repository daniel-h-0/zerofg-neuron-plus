// Fit a screen-space motion field on the two existing luminance grids.
// Projection affects the velocity at a pixel through x², xy and y².
// Constant scrolling, roll and uniform zoom are nested within the model.
// No focal length, depth, pose or motion data from the game are required.
#pragma once
#include "settled.h"
#include "warp.h"
namespace zr::adaptive {
struct View {
    // Half of a rotation in homogeneous image coordinates. In units
    // of a half-width the endpoint rays have coordinates p-d and p+d.
    // Their depths are proportional to 1-h and 1+h. The Cayley
    // transform of the rotation constrains d and h simultaneously.
    struct Twist {
        float x,y,r,tx,ty;
        struct Point {float u,v,h,inv;};
        Point offsets(float a,float b,float h)const{
            float d=r*h,inv=1.f/(1+d*d);
            float u=x-b*r-a*h,v=y+a*r-b*h;
            return {(u-d*v)*inv,(v+d*u)*inv,h,inv};
        }
        // Classify a batch once. In the frame, |a| and |b| are
        // below 1.25 including the last partially visible block.
        bool small()const{
            return absf(r)<=1.f/512 && absf(tx)+absf(ty)<=1.f/16 &&
                   absf(x)+absf(y)<=.25f;
        }
        // For a small turn, |s| < .079, |z-1| < .016 and |t| < .001.
        // The initial |h| < .081. While |h| <= .1 the derivative
        // exceeds .96 and a Newton update has magnitude below
        // (.079*1.01+2*.001*.001)/.96 < .084. Thus |r*h| < 2^-12
        // and 1+(r*h)² rounds to exactly one in binary32.
        Point inner(float a,float b)const{
            float s=a*tx+b*ty;
            float w=r*(a*ty-b*tx);
            float z=1+x*tx+y*ty+w,t=r*r-w;
            float h=-s/(z+.90f*absf(s));
            for(int i=0;i<2;i++){
                float h2=h*h;
                float den=z-2*s*h+3*t*h2;
                h-=((s+z*h)+h2*(t*h-s))/den;
            }
            float d=r*h;
            float u=x-b*r-a*h,v=y+a*r-b*h;
            return {u-d*v,v+d*u,h,1.f};
        }
        // The midpoint map can fold at the rim of a very wide view.
        // A negative derivative does not disprove a match. Count
        // visible solutions, rejecting ambiguous or singular samples.
        // Only the fit needs this inverse. Rendering goes forward.
        Point folded(float a,float b,float s,float z,float t)const{
            auto value=[&](float h){return (s+z*h)+h*h*(t*h-s);};
            Point none{4,4,0,0},result=none;
            float knots[4]={-1,1};
            int n=1;
            // F(-1)<0<F(1). For z>=0 the quotient F/(1-h*h)
            // is monotone. Otherwise split F at its extrema.
            if(z<0){
                float d=__builtin_sqrtf(s*s-3*t*z);
                float p=(s-d)/(3*t),q=(s+d)/(3*t);
                if(p>-1)knots[n++]=p;
                if(q<1)knots[n++]=q;
                knots[n]=1;
            }
            for(int i=0;i<n;i++){
                float l=knots[i],u=knots[i+1];
                float fl=value(l),fu=value(u);
                if((fl>0 && fu>0) || (fl<0 && fu<0))continue;
                for(int j=0;j<23;j++){
                    float h=(l+u)*.5f;
                    if((fl<fu)==(value(h)<0))l=h;
                    else u=h;
                }
                float h=(l+u)*.5f;
                Point p=offsets(a,b,h);
                if(absf(a)+absf(p.u)>1 || absf(b)+absf(p.v)>float(H)/W)continue;
                if(result.inv || absf(z-2*s*h+3*t*h*h)<.02f)return none;
                result=p;
            }
            return result;
        }
        Point at(float a,float b,bool rim=false)const{
            float s=a*tx+b*ty;
            float w=r*(a*ty-b*tx);
            float z=1+x*tx+y*ty+w,t=r*r-w;
            // s + z*h - s*h*h + t*h*h*h = 0. Start near the
            // small root. Out-of-view rays need no extrapolation.
            if(rim && z<.10f)return folded(a,b,s,z,t);
            float start=z+.90f*absf(s);
            float h=-s/(start>.10f?start:.10f);
            // A ray near the horizon can have a small derivative.
            for(int i=0;i<(z<.30f?5:rim?3:2);i++){
                float h2=h*h;
                float den=z-2*s*h+3*t*h2;
                if(!(den>.01f))return {4,4,0,0};
                h-=((s+z*h)+h2*(t*h-s))/den;
            }
            if(!(absf(h)<1.f))return {4,4,0,0};
            return offsets(a,b,h);
        }
    };
    // At a point (x,y) in units of a half-width from screen center,
    // write the apparent displacement in pixels from A to B as
    //
    //   (tx,ty) + (x,y) * (s + qx*x + qy*y)
    //           + (-y,x) * (r + bx*y - by*x).
    //
    // The first six parameters cover translation, zoom, roll and
    // perspective curvature. The last two allow the cross-axis motion
    // to depart from a rectilinear view. Depth and object motion can
    // produce the same coefficients. Treat this as a prediction.
    struct Model {
        float p[8]{}; // tx,ty,s,r,qx,qy,bx,by
        enum Shape {General,Perspective,Panini,Equidistant,Pitch,Depth};
        Shape shape=General;
        float radius=0; // square of the angular scale for an equidistant view
        bool oblique=false;
        bool twist=false,rim=false;
        Twist axes()const{return {p[0]/W,p[1]/W,p[3]/W,p[4]/W,p[5]/W};}
        // For a fixed-axis turn, travel along the axis scales with
        // tan(t * angle). The perpendicular component scales with the
        // tangent of the half angle. Keep both terms for large turns.
        struct Interval { float along,across; };
        struct Rotation {
            float angle2=0,slope=0,bend=0;
            void prepare(const float* p){
                *this={};
                float v=(p[4]*p[0]+p[5]*p[1]+p[3]*p[3])*(1.f/(W*W));
                if(!(v>.0025f && v<.27f))return;
                // v = tan(angle)^2 / 4. Compute sec(angle) once by
                // Newton iteration, then q = tan(angle/2)^2.
                float sec=1+2*v;
                for(int i=0;i<3;i++)sec=.5f*(sec+(1+4*v)/sec);
                float q=(sec-1)/(sec+1);
                // [2/2] rational approximations of atan(z)/z and
                // tan(z)/z in z². The half angle keeps q below 0.19.
                float a=(945+q*(735+q*64))/(945+q*(1050+q*225));
                angle2=q*a*a;
                slope=(1-q)*a;
                bend=v;
            }
            void chord(float q){
                float a=(945+q*(735+q*64))/(945+q*(1050+q*225));
                angle2=q*a*a;
                slope=a;
                bend=q;
            }
            Interval at(float t)const{
                float u=angle2*t*t;
                float b=t*slope*(945-u*(105-u))/(945-u*(420-15*u));
                return {b/(1-bend*b*b),b};
            }
        } rotation{};

        static float angular(float a){
            // Series for 3*(1-sqrt(a)*cot(sqrt(a)))/a, finite at center.
            return 1+a*(1.f/15+a*(2.f/315+a*(1.f/1575+a*(2.f/31185+a*(.0000065f+a*.000001f)))));
        }
        bool vertical()const{
            return shape==Pitch || (shape==Equidistant && p[1]!=0);
        }
        void calibrate(){
            if(shape==Equidistant){
                int d=vertical();
                radius=p[d]!=0?3*p[4+d]/p[d]:0;
                if(!(radius>=0 && radius<=3.6f))radius=0;
            }
        }
        void basis(float x,float y,float& a,float& b)const{
            if(shape==Equidistant){
                float bend=angular(radius*(x*x+y*y));
                a=-y*y*bend;
                b=x*y*bend;
            }else{
                a=x*x;
                b=shape==Panini?2*x*y:x*y;
            }
        }
        // Constrain a predominantly horizontal turn when its two
        // curvature components suggest a familiar projection. All
        // three choices get a fresh photometric fit and validation.
        bool classify(){
            float ax=absf(p[0]),q=absf(p[4]),z=absf(p[6]);
            if(ax<2 || q+z<3 || q>230 || p[0]*(p[4]+p[6])<=0 ||
               (absf(p[1])+absf(p[2])+absf(p[3]))>1.5f+.12f*ax ||
               absf(p[5])+absf(p[7])>2.5f+.2f*(q+z))return false;
            if(z>.7f*(q+z) && z<1.4f*ax){
                shape=Equidistant;p[4]=p[6]*.82f;
            }else if(z>.23f*(q+z) && p[4]*p[6]>0 && q<1.3f*ax){
                shape=Panini;p[0]+=p[6]*.13f;p[4]=(p[4]+p[6])*.52f;
            }else if(z<.2f*(q+z))shape=Perspective;
            else return false;
            p[1]=p[2]=p[3]=p[5]=p[6]=p[7]=0;
            calibrate();
            return true;
        }
        void at(float x,float y,float& u,float& v)const{
            if(shape==Depth){
                float s=p[2]+p[4]*x+p[5]*y+p[6]*absf(x)+p[7]*absf(y);
                u=p[0]+x*s-p[3]*y;v=p[1]+y*s+p[3]*x;
                return;
            }
            if(shape==Pitch){u=x*y*p[5];v=p[1]+y*y*p[5];return;}
            if(shape==Equidistant && vertical()){basis(y,x,v,u);u*=p[5];v=p[1]+v*p[5];return;}
            if(shape){basis(x,y,u,v);u=p[0]+u*p[4];v*=p[4];return;}
            polynomial(x,y,u,v);
        }
        void polynomial(float x,float y,float& u,float& v)const{
            float s=p[2]+p[4]*x+p[5]*y;
            u=p[0]+x*s-p[3]*y+p[7]*x*y-p[6]*y*y;
            v=p[1]+y*s+p[3]*x+p[6]*x*y-p[7]*x*x;
        }
        float variation()const{
            return absf(p[2])+absf(p[3])+.5f*(absf(p[4])+absf(p[5]))+.2f*(absf(p[6])+absf(p[7]));
        }
        // In layered 2D scrolling the fit can invent curvature in
        // each axis while the cross terms cancel. Require a measurable
        // cross term, roll or zoom to continue a weak fit.
        bool flat()const{
            float q=absf(p[4])+absf(p[5])+absf(p[6])+absf(p[7]);
            float cross=absf(p[4]+p[6])+absf(p[5]+p[7]);
            return variation()<1.30f || cross+4*(absf(p[2])+absf(p[3]))<.25f*q;
        }
        bool legal(bool axial=false,bool high_curve=false)const{
            // Curvature in pixels grows with image width. Keep the
            // ordinary ceiling for unconstrained motion and deltas.
            float limit=high_curve?.65f*W:axial && W>1600?.28f*W:450;
            return variation()<limit && absf(p[0])<192 && absf(p[1])<89;
        }
    };
    // Verified spacings between repeated columns. Keep them with the
    // pair so drawing never consults another row's unfinished plans.
    struct Periods {
        // Possible signed shifts are in [-199,200]. Mark a distance,
        // its second multiple and the two adjoining quantized shifts.
        unsigned map[13]{};
        void admit(int n){
            if(n<16 || n>=400)return;
            for(int t=n;t<=2*n;t+=n)for(int i=t-1;i<=t+1;i++)
                if(i<400)map[i/32]|=1u<<(i%32);
        }
        bool has(int n)const{
            return n>=16 && n<400 && (map[n/32]&(1u<<(n%32)));
        }
    };
    // A twist is expressed in pixels. A batch probing one fixed
    // model can share the conversion to normalized ray coordinates.
    // Keep this short-lived. Fitting can change the model between
    // batches, even when the two input images remain the same.
    struct Rays {
        const Model& model;
        Twist axes;
        bool ordinary;
        explicit Rays(const Model& m):model(m),axes(m.twist?m.axes():Twist{}),
            ordinary(m.twist && !m.rim && axes.small()){}
        void at(float x,float y,float& u,float& v)const{
            if(!model.twist)return symmetric(model,x,y,u,v);
            auto q=ordinary && absf(x)<=1.25f && absf(y)<=1.25f?
                   axes.inner(x,y):axes.at(x,y,model.rim);
            u=q.u*W;v=q.v*W;
        }
    };
    Periods periods{};
    Model model{};
    bool valid=false,guide=false,continuity=false,translation=false,paired=false,partial=false;
    float ratio=1,relative=1;
    static float absf(float v){return __builtin_fabsf(v);}
    static constexpr int nearest(float u){return int(u+(u>=0?.5f:-.5f));}
    // Accumulate a symmetric normal matrix for the eight coefficients.
    struct Equations {
        float h[8][9]{};
        template<int N=8>
        void add(float a,float b,float x,float y,float z,float weight,bool depth=false){
            float d=a*x+b*y,tangent=b*x-a*y;
            float j[]={a,b,d,tangent,d*x,d*y,tangent*y,-tangent*x,z};
            if(depth){j[6]=d*absf(x);j[7]=d*absf(y);}
            for(int i=0;i<N;i++){
                float w=weight*j[i];
                for(int t=i;t<N;t++)h[i][t]+=w*j[t];
                h[i][8]+=w*z;
            }
        }
        void pair(float x,float y,float u,float v,float w){
            // Radial (x,y) and tangential (-y,x) axes are orthogonal.
            // Both have squared length r². Fill their joint normal
            // equations directly for a two-component motion sample.
            float X=w*x,Y=w*y,XX=X*x,XY=X*y,YY=Y*y;
            float R=XX+YY;
            auto* a=h[0];auto* b=h[1];
            a[0]+=w;
            a[2]+=X;a[3]-=Y;
            a[4]+=XX;a[5]+=XY;a[6]-=YY;a[7]+=XY;
            a[8]+=w*u;
            b[1]+=w;
            b[2]+=Y;b[3]+=X;
            b[4]+=XY;b[5]+=YY;b[6]+=XY;b[7]-=XX;
            b[8]+=w*v;
            float radial=X*u+Y*v,tangent=X*v-Y*u,rx=R*x,ry=R*y;
            h[2][2]+=R;h[2][4]+=rx;h[2][5]+=ry;h[2][8]+=radial;
            h[3][3]+=R;h[3][6]+=ry;h[3][7]-=rx;h[3][8]+=tangent;
            h[4][4]+=rx*x;h[4][5]+=rx*y;h[4][8]+=radial*x;
            h[5][5]+=ry*y;h[5][8]+=radial*y;
            h[6][6]+=ry*y;h[6][7]-=rx*y;h[6][8]+=tangent*y;
            h[7][7]+=rx*x;h[7][8]-=tangent*x;
        }
        // During initialization, constrain roll to zero. The two
        // extra radial derivatives are only needed for changing depth.
        template<bool depth>
        void radial_pair(float x,float y,float u,float v,float w){
            float X=w*x,Y=w*y,XX=X*x,XY=X*y,YY=Y*y;
            float R=XX+YY,rx=R*x,ry=R*y;
            float z=X*u+Y*v;
            h[0][0]+=w;h[0][2]+=X;h[0][4]+=XX;h[0][5]+=XY;h[0][8]+=w*u;
            h[1][1]+=w;h[1][2]+=Y;h[1][4]+=XY;h[1][5]+=YY;h[1][8]+=w*v;
            h[2][2]+=R;h[2][4]+=rx;h[2][5]+=ry;h[2][8]+=z;
            h[4][4]+=rx*x;h[4][5]+=rx*y;h[4][8]+=z*x;
            h[5][5]+=ry*y;h[5][8]+=z*y;
            if constexpr(depth){
                float i=absf(x),j=absf(y);
                h[0][6]+=X*i;h[0][7]+=X*j;
                h[1][6]+=Y*i;h[1][7]+=Y*j;
                h[2][6]+=R*i;h[2][7]+=R*j;
                h[4][6]+=rx*i;h[4][7]+=rx*j;
                h[5][6]+=ry*i;h[5][7]+=ry*j;
                h[6][6]+=rx*x;h[6][7]+=R*i*j;h[6][8]+=z*i;
                h[7][7]+=ry*y;h[7][8]+=z*j;
            }
        }
        bool axial(Model& delta,bool pitch)const{
            float a=h[0][0]+.05f,b=h[0][4],c=h[4][4]+.05f;
            float determinant=a*c-b*b;
            if(!(determinant>0))return false;
            delta.p[pitch]=(c*h[0][8]-b*h[4][8])/determinant;
            delta.p[4+pitch]=(a*h[4][8]-b*h[0][8])/determinant;
            return delta.legal();
        }
        bool solve(Model& m,float regularizer,bool high_curve=false){
            for(int i=0;i<8;i++){
                h[i][i]+=regularizer;
                if(!(h[i][i]>0))return false;
                float inv=1/h[i][i];
                for(int j=i+1;j<8;j++){
                    float k=h[i][j]*inv;
                    for(int t=j;t<=8;t++)h[j][t]-=k*h[i][t];
                }
            }
            for(int i=7;i>=0;i--){
                float z=h[i][8];
                for(int j=i+1;j<8;j++)z-=h[i][j]*m.p[j];
                m.p[i]=z/h[i][i];
            }
            return m.legal(false,high_curve);
        }
    };
    static constexpr float coord(int x){return x*(2.f/W);}
    // Do not give static UI or featureless sky a vote in the initial
    // estimate. Test the resulting motion on both full luminance planes.
    static constexpr int jobs=4;
    struct alignas(128) Chunk {
        Equations e;
        int moving=0,support=0,wins=0,strong=0;
        float sectors[12][3]{};
        float side=0,up=0,fixed_x=0,fixed_y=0;
        float trial[2]{};
        struct Witness {
            int count=0,close=0;
            float base=0;
        } witness[2]{};
    };
    static_assert(sizeof(Chunk)==512);
    struct Batch {
        const Job& j;
        Model& q;
        int k=0;
        float u=0,v=0;
        bool sparse=false,coupled=false;
        Chunk t[jobs]{};
        const uint8_t* fixed=nullptr;
        bool shifted=false;
        bool tight=false;
        Equations& sum(){
            for(int i=1;i<jobs;i++)for(int y=0;y<8;y++)
                for(int x=y;x<9;x++)t[0].e.h[y][x]+=t[i].e.h[y][x];
            return t[0].e;
        }
        static void initialize(void* ptr,int slot,int){
            auto& b=*static_cast<Batch*>(ptr);
            const auto& job=b.j;
            auto& q=b.q;
            auto& c=b.t[slot];
            auto& e=c.e;
            e={};
            c.moving=0;
            int pass=b.k;
            constexpr int stride=W>=1920?3:2;
            for(int row=slot*stride;row<ny;row+=stride*jobs)for(int i=(row/stride)%stride;i<nx;i+=stride){
                auto m=job.s->coarse[row][i];
                if(!m.x&&!m.y)continue;
                c.moving++;
                float x=coord(32*i+16-W/2),y=coord(32*row+16-H/2);
                float u,v;q.at(x,y,u,v);
                float dx=m.x-u,dy=m.y-v;
                float r=1+(dx*dx+dy*dy)*(pass==1?1.f/256:1.f/49);
                float w=512.f/((512.f+m.cost)*(pass?r*r:1.f));
                {
                    const auto& f=job.s->coarse;
                    int neighbors=0;
                    auto near=[&](Move z){neighbors+=distance(z,m)<=16;};
                    if(row>0)near(f[row-1][i]);
                    if(row<ny-1)near(f[row+1][i]);
                    if(i>0)near(f[row][i-1]);
                    if(i<nx-1)near(f[row][i+1]);
                    if(neighbors<3)w*=.01f;
                }
                e.pair(x,y,float(m.x),float(m.y),w);
            }
        }
        // Gauss-Newton on the luma mismatch between two samples
        // placed symmetrically around the proposed middle position.
        // Taper the weights of occlusions and independent movement.
        // A large turn can saturate the outer block search. The first
        // two adjustments usually recover the speed near the center
        // before the curvature at the edges has converged. Keep the
        // center fixed and test a wider range of positive corrections
        // to the magnitude, plus two in the other direction.
        static float bend(const Model& m,int i){
            float q=m.p[m.shape==Model::Pitch?5:4];
            return q+q*(i-2)*.07f;
        }
        static void spread(void* ptr,int slot,int){
            auto& b=*static_cast<Batch*>(ptr);
            const auto& a=b.j.s->g[b.j.src&1];
            const auto& z=b.j.s->g[(b.j.src+1)&1];
            for(int side=0;side<2;side++){
                Model m=b.q;
                m.p[m.shape==Model::Pitch?5:4]=bend(b.q,2*slot+side);
                float cost=0;
                if(m.legal(true)){
                    // Identical points for all candidates. Validation
                    // still uses the ordinary, independent field grid.
                    for(int r=0;r<3;r++)for(int i=0;i<8;i++){
                        int x=qw/6+(8*i+3*r+1)*qw/96;
                        int y=qh/6+(8*r+5*i%7+1)*qh/36;
                        float dx,dy;
                        symmetric(m,coord(x*4+2-W/2),coord(y*4+2-H/2),dx,dy);
                        cost+=cap(error(a,z,x,y,dx*.125f,dy*.125f));
                    }
                }else cost=1.e9f;
                b.t[slot].trial[side]=cost;
            }
        }
        void select_bend(){
            static_assert(jobs==4);
            int pick=2; // Keep the existing estimate on a tie.
            for(int i=0;i<2*jobs;i++)
                if(t[i/2].trial[i%2]<t[pick/2].trial[pick%2])pick=i;
            q.p[q.shape==Model::Pitch?5:4]=bend(q,pick);
        }
        // A fit stalled on two different lattice phases is unlikely
        // to recover. Compare the same robust loss at the fitted
        // displacement and at rest, using samples already in flight.
        // Reuse the two trial costs after the axial sweep.
        // The ordinary general model has no twist or axial term.
        // Dispatch once per batch, preserving sample and summation order.
        template<bool measure,bool general,bool screen=false>
        static void sweep(void* ptr,int slot){
            if constexpr(general){
                if(static_cast<Batch*>(ptr)->coupled)return sweep_region<measure,general,screen,true>(ptr,slot);
            }
            sweep_region<measure,general,screen,false>(ptr,slot);
        }
        template<bool measure,bool general,bool screen,bool coupled>
        static void sweep_region(void* ptr,int slot){
            auto& r=*static_cast<Batch*>(ptr);
            auto& e=r.t[slot].e;
            e={};
            auto& j=r.j;
            auto& q=r.q;
            int k=r.k;
            auto& a=j.s->g[j.src&1];auto& b=j.s->g[(j.src+1)&1];
            float excess=0;
            [[maybe_unused]] Chunk::Witness seen;
            float scale=k==0?1.f/576:k==1?1.f/196:k==2?1.f/64:1.f/25;
            // Each job advances by four lattice rows. Their parity
            // never changes. Advance the column phase once per tap,
            // even for a clipped tap or a first site past one step.
            static_assert(jobs%2==0);
            int col=2+k*5%step,row=2+k*3%step+slot*step;
            int first=col>=step,flip=(row/step)&1,half=k>=2?2:0;
            for(int i=row;i<qh-2;i+=step*jobs)for(int x=col,odd=first;x<qw-2;x+=step,odd^=1){
                int ox=(odd^flip)*half,oy=odd*half;
                float px=coord(x*4+2+ox-W/2),py=coord(i*4+2+oy-H/2);
                float dx,dy;
                if constexpr(general){
                    q.polynomial(px,py,dx,dy);
                    chord<true>(q,px,py,dx,dy);
                }else symmetric(q,px,py,dx,dy);
                dx*=.125f;dy*=.125f;
                float fx=x+.25f*ox,fy=i+.25f*oy;
                if(!inside(fx,fy,dx,dy))continue;
                auto p=sample<true>(a,fx-dx,fy-dy),other=sample<true>(b,fx+dx,fy+dy);
                float diff=p.value-other.value;
                if constexpr(measure){
                    float reference=cap(absf(float(a.y[i][zr::edge+x]-b.y[i][zr::edge+x])));
                    excess+=cap(absf(diff))-.9f*reference-.125f;
                    if constexpr(screen){
                        seen.count++;
                        seen.close+=absf(diff)<2;
                        seen.base+=reference;
                    }
                }
                float ux=(p.dx+other.dx)*.125f,uy=(p.dy+other.dy)*.125f,w=1/(1+scale*diff*diff);
                if(!general && q.shape==Model::Depth)e.add(ux,uy,px,py,diff,w,true);
                else if(!general && q.shape){
                    if(q.vertical()){
                        float a=px,b=ux;px=py;py=a;ux=uy;uy=b;
                    }
                    float sx,sy;q.basis(px,py,sx,sy);
                    float v=ux*sx+uy*sy;
                    e.h[0][0]+=ux*w*ux;e.h[0][4]+=ux*w*v;e.h[0][8]+=ux*w*diff;
                    e.h[4][4]+=v*w*v;e.h[4][8]+=v*w*diff;
                }else if(coupled || (!general && r.coupled))e.add<6>(ux,uy,px,py,diff,w);
                else e.add(ux,uy,px,py,diff,w);
            }
            // Adjacent lattice steps alternate the two residual slots.
            if constexpr(measure)r.t[slot].trial[k&1]=excess;
            if constexpr(screen)r.t[slot].witness[k&1]=seen;
        }
        template<bool measure>
        static void improve(void* ptr,int slot,int){
            const auto& m=static_cast<Batch*>(ptr)->q;
            if(m.shape==Model::General && !m.twist)sweep<measure,true>(ptr,slot);
            else sweep<measure,false>(ptr,slot);
        }
        static void adjust(void* ptr,int slot,int thread){
            improve<false>(ptr,slot,thread);
        }
        // The two lattice phases must independently have textured
        // stationary samples but little improvement and few agreements
        // to within two luma codes. Always retain sparse hypotheses.
        static void compare(void* ptr,int slot,int){
            const auto& m=static_cast<Batch*>(ptr)->q;
            if(m.shape==Model::General && !m.twist)sweep<true,true,true>(ptr,slot);
            else sweep<true,false,true>(ptr,slot);
        }
        bool unsupported(float minimum,int fraction=8)const{
            for(int i=0;i<2;i++){
                int n=0,close=0;
                float base=0,loss=0;
                for(const auto& c:t){
                    const auto& w=c.witness[i];
                    n+=w.count;close+=w.close;
                    base+=w.base;loss+=c.trial[i];
                }
                if(n<48 || fraction*close>=n || base<8*n ||
                   loss+.9f*base+.125f*n<8*n || loss+(.9f-minimum)*base<=1)return false;
            }
            return true;
        }
        bool stalled()const{
            float a=0,b=0;
            for(const auto& c:t){a+=c.trial[0];b+=c.trial[1];}
            return a>0 && b>0;
        }
        // At a truly screen-fixed edge, two nearby samples remain on
        // opposite sides of the same contrast interval in both images.
        // The two views can agree at a stationary HUD edge while the
        // scenery moves by hundreds of pixels. Such an edge should
        // neither drive a camera update nor veto the resulting warp.
        static bool fixed_edge(const Grid& a,const Grid& b,float x,float y,const uint8_t* bits=nullptr){
            int i=nearest(x),j=nearest(y);
            if(i<1 || j<1 || i>=qw-1 || j>=qh-1)return false;
            if(bits)return (bits[(j>>3)*((qw+127)&~127)+i]>>(j&7))&1;
            auto l=a.row(j)+i,r=b.row(j)+i;
            int p=diff(*l,*r);
            int ceiling=low(*l,*r),floor=high(*l,*r);
            auto touch=[&](int col,int row){
                int s=a.row(row)[col],t=b.row(row)[col];
                ceiling=high(ceiling,low(s,t));
                floor=low(floor,high(s,t));
            };
            touch(i-1,j-1);touch(i+1,j-1);
            touch(i-1,j+1);touch(i+1,j+1);
            return ceiling-floor>high(p,16);
        }
        static void validate(void* ptr,int slot,int){
            auto& batch=*static_cast<Batch*>(ptr);
            auto& piece=batch.t[slot];
            auto& j=batch.j;
            auto& a=j.s->g[j.src&1];
            auto& b=j.s->g[(j.src+1)&1];
            const Rays rays(batch.q);
            int spacing=batch.tight?(step+1)/2:step;
            int sy=batch.shifted?1:batch.tight?1+spacing/2:6,sx=sy+1;
            for(int i=sy+slot*spacing;i<qh-1;i+=jobs*spacing){
                float py=coord(i*4+2-H/2),hx,hy;
                batch.q.at(0,py,hx,hy);
                for(int x=sx;x<qw-1;x+=spacing){
                float px=coord(x*4+2-W/2);
                float u,v;rays.at(px,py,u,v);
                if(!inside(x,i,u*.125f,v*.125f))continue;
                if(j.mode>=63 && batch.q.twist){
                    float du=u*.125f,dv=v*.125f;
                    if(fixed_edge(a,b,x-du,i-dv,batch.fixed) || fixed_edge(a,b,x+du,i+dv,batch.fixed))continue;
                }
                float c=absf(sample<true>(a,x-u*.125f,i-v*.125f).value-
                             sample<true>(b,x+u*.125f,i+v*.125f).value);
                float f=error(a,b,x,i,batch.u*.125f,batch.v*.125f);
                float z=float(diff(a.row(i)[x],b.row(i)[x]));
                float h,w;
                batch.q.at(px,0,h,w);
                piece.up+=cap(error(a,b,x,i,h*.125f,w*.125f));
                piece.side+=cap(error(a,b,x,i,hx*.125f,hy*.125f));
                // Leaving the input coordinates unchanged, freeze one
                // component of velocity. This differs from removing a
                // spatial axis above. A pile of horizontal layers can
                // depend on both x and y without moving vertically.
                if(batch.sparse){
                    piece.fixed_x+=cap(error(a,b,x,i,batch.u*.125f,v*.125f));
                    piece.fixed_y+=cap(error(a,b,x,i,u*.125f,batch.v*.125f));
                }
                auto& e=piece.sectors[(3*i/qh)*4+4*x/qw];
                e[0]+=cap(c);e[1]+=cap(f);e[2]+=cap(z);
                piece.strong+=z>=3 && c<.6f*f;
                if(z>=3){piece.support++;piece.wins+=c*3<2*z;}
                }
            }
        }
    };
    struct Tap {float value,dx,dy;};
    template<bool Interior=false>
    static Tap sample(const Grid& g,float x,float y){
        int u=int(x),v=int(y);
        // Even after a strict inside test, a floating sum can round
        // onto the final scanline. Keep the bottom row clamped.
        auto a=(Interior?g.y[v]+zr::edge:g.row(v))+u;
        auto b=(Interior?g.y[low(v+1,qh-1)]+zr::edge:g.row(v+1))+u;
        float fx=x-u,fy=y-v;
        float du=float(a[1]-a[0]),dv=float(b[0]-a[0]),d=float(b[1]-b[0])-du;
        return {a[0]+fx*du+fy*(dv+fx*d),du+fy*d,dv+fx*d};
    }
    static bool inside(float x,float y,float u,float v){
        return absf(u)<x && absf(v)<y && absf(u)<(qw-1)-x && absf(v)<(qh-1)-y;
    }
    // Work on quarter-size grids. Each adjustment changes its lattice
    // phase. Validation uses a separate set of locations.
    static constexpr int step=W>=1920?16:11;
    static float error(const Grid& a,const Grid& b,int x,int y,float dx,float dy){
        if(!inside(x,y,dx,dy))return float(diff(a.row(y)[x],b.row(y)[x]));
        return absf(sample<true>(a,x-dx,y-dy).value-sample<true>(b,x+dx,y+dy).value);
    }
    static float cap(float v){return v<32?v:32;}
    bool accept(const Batch& batch,bool measured_y=false){
        int support=0,wins=0,strong=0;
        float loss=0,flat=0,still=0;
        float sectors[12][3]{};
        for(auto& part:batch.t){
            strong+=part.strong;wins+=part.wins;support+=part.support;
            for(int i=0;i<12;i++)for(int k=0;k<3;k++)
                sectors[i][k]+=part.sectors[i][k];
        }
        float side=0,up=0;
        for(const auto& q:batch.t){side+=q.side;up+=q.up;}
        int spread=0,regions=0;
        for(auto& e:sectors){
            float best=e[1]<e[2]?e[1]:e[2];
            spread+=e[0]*1.2f<best && e[2]>36;
            regions+=e[0]*1.5f<e[2] && e[2]>64;
            loss+=e[0];flat+=best;still+=e[2];
        }
        ratio=loss/(still+.001f);
        relative=loss/(flat+.001f);
        if(batch.sparse){
            float x=0,y=0;
            for(const auto& q:batch.t){x+=q.fixed_x;y+=q.fixed_y;}
            if(!(loss<.875f*x && (measured_y || loss<.875f*y)))return false;
        }
        // Only let the fit overturn a cut if it demonstrates continuity.
        // Require improvement in at least eight of twelve sectors and
        // a two-thirds majority among individual changing samples.
        continuity=regions>=8 && ratio<.55f && wins*3>=support*2;
        // Compare to each sector's better of still and flat motion.
        // Also remove each spatial axis in turn. If one axis suffices,
        // horizontal or vertical layers already explain the motion.
        return strong>=16 && spread>=2 && wins*3>=support && ratio<.65f && relative<0.85f
               && loss<.90f*side && (measured_y || loss<.90f*up);
    }
    // Both the axial proposal and the last wide fit use the same
    // immutable coarse field. Preserve a failed search too. Fits update
    // their own coefficients without mutating this seed.
    struct WideSeed {
        bool tried=false,valid=false;
        Model value{};
        bool pick(const Job& j,Model& dst){
            if(!tried){
                valid=sweep(j,value);
                tried=true;
            }
            if(valid)dst=value;
            return valid;
        }
    };

    // Use a one-dimensional histogram of apparent angular speed. Near
    // the center the constant term dominates. Farther out the displacement
    // is almost radial. Require support from both sides of the screen.
    // A rapidly changing cross component can survive coarse matching
    // even when the outer samples exceed the search radius. Remove the
    // modal motion on the central axis, then vote for the remaining
    // radial term. Use both signs and both sides of the center.
    struct Axial {
        int support=0;
        float t=0,bend=0;
        template<bool Vertical>
        void fit(const Job& j){
            int axis[35]{};
            for(int r=0;r<ny;r++)for(int i=0;i<nx;i++){
                int d=Vertical?32*r+16-H/2:32*i+16-W/2;
                if(diff(d,0)>=W/20)continue;
                auto v=j.s->coarse[r][i];
                int main=Vertical?v.y:v.x,side=Vertical?v.x:v.y;
                if(diff(main,0)<136 && diff(side,0)<32)axis[17+main/8]++;
            }
            int peak=0;
            for(int i=1;i<34;i++){
                int total=axis[i-1]+2*axis[i]+axis[i+1];
                if(total>peak){
                    peak=total;
                    t=8*(i-17)+8.f*(axis[i+1]-axis[i-1])/total;
                }
            }
            if(peak<8 || (!Vertical && absf(t)<20))return;
            constexpr int bins=75;
            unsigned short frequency[2][2][bins]{};
            for(int r=0;r<ny;r++)for(int i=r%2;i<nx;i+=2){
                auto m=j.s->coarse[r][i];
                int u=Vertical?m.y:m.x,v=Vertical?m.x:m.y;
                if(diff(u,0)<=8 || !v || u*t<0)continue;
                int xx=32*i+16-W/2,yy=32*r+16-H/2;
                float x=coord(Vertical?yy:xx),y=coord(Vertical?xx:yy);
                if(absf(x)<=.1f || absf(x)>=.75f || x*x+y*y<.05f || u*v*x*y<=0 ||
                   absf((u-t)*y-v*x)>6+.08f*absf(u))continue;
                int q=nearest(((u-t)*x+v*y)/(12*x*(x*x+y*y)));
                if(q*u<=0 || diff(q,0)>=bins)continue;
                frequency[u<0][x<0][diff(q,0)]++;
            }
            for(int dir=0;dir<2;dir++)for(int i=6;i<bins;i++){
                int l=0,r=0,sum=0,d=2+i/10;
                for(int k=i-d;k<=low(i+d,bins-1);k++){
                    int a=frequency[dir][0][k],b=frequency[dir][1][k];
                    l+=a;r+=b;sum+=(a+b)*k;
                }
                int votes=l+r+low(l,r);
                if(low(l,r)<5 || votes<=support)continue;
                support=votes;
                bend=(dir?-12.f:12.f)*sum/(l+r);
            }
            if(bend*t<0 || absf(bend)<100 || support<high(16,nx*ny/34))support=0;
        }
        // At very wide angles the usual far-field matches saturate.
        // Closer to the center, dy = q*x*y is still measurable and
        // independent of the horizontal translation. Require both
        // sides to agree, then recover the constant from dx - q*x*x.
        static bool inner(const Job& j,int yaw,Model& m){
            constexpr int bins=36;
            struct Cell {int total=0,side=0,up=0;float q=0,x=0,y=0;};
            Cell hist[bins+1]{};
            for(int r=0;r<ny;r++)for(int i=nx/3+(r&1);i<2*nx/3;i+=2){
                auto z=j.s->coarse[r][i];
                if(!z.y || z.x*yaw<0)continue;
                float x=coord(i*32+16-W/2),y=coord(r*32+16-H/2);
                float xy=x*y;
                if(absf(x)<.066f || absf(x)>=.30f || absf(y)<.07f ||
                   absf(xy)<.018f || z.y*yaw*xy<=0)continue;
                float q=z.y/xy;
                int k=nearest(absf(q)*(1.f/32));
                if(k>bins)continue;
                auto& h=hist[k];
                ++h.total;h.side+=x<0;h.up+=z.y<0;
                h.q+=q;h.x+=z.x;h.y+=x*x;
            }
            int at=0,best=0;
            for(int i=7;i<=31;i++){
                int n=0,left=0,up=0;
                for(int k=i-3;k<=i+3;k++){
                    n+=hist[k].total;left+=hist[k].side;up+=hist[k].up;
                }
                // A combined yaw, pitch or roll can appear to bend across
                // left and right with almost all dy in one direction.
                // A yaw alone also has both signs of transverse flow.
                if(5*low(up,n-up)<n)continue;
                int both=low(left,n-left);
                if(both<high(7,nx*ny/145) || n+both<=best)continue;
                at=i;best=n+both;
            }
            if(!at)return false;
            float q=0,x=0,xx=0;
            int count=0;
            for(int k=at-3;k<=at+3;k++){
                auto& h=hist[k];
                count+=h.total;q+=h.q;x+=h.x;xx+=h.y;
            }
            q/=count;
            float t=(x-q*xx)/count;
            if(absf(q)<230 || t*q<=0 || absf(t)>.10f*absf(q))return false;
            m.p[0]=t;m.p[4]=q*1.09f;
            m.shape=Model::Perspective;
            return true;
        }
        static bool begin(const Job& j,Model& m,WideSeed* seed=nullptr){
            // For pitch, horizontal motion changes sign between
            // quadrants. Yaw does that to vertical motion. Use signs
            // rather than magnitudes so a few long jumps cannot choose
            // the axis on an otherwise level side-scroller.
            int yaw=0,tilt=0;
            for(int r=0;r<ny;r+=2)for(int i=(r/2)%2;i<nx;i+=2){
                int xx=32*i+16-W/2,yy=32*r+16-H/2;
                auto z=j.s->coarse[r][i];
                int q=(xx<0)==(yy<0)?1:-1;
                yaw+=z.y>0?q:z.y<0?-q:0;
                tilt+=z.x>0?q:z.x<0?-q:0;
            }
            constexpr int count=(nx/2)*((ny+1)/2);
            if(6*diff(tilt,0)>=count && diff(tilt,0)>diff(yaw,0)){
                Axial v;
                v.fit<true>(j);
                if(!v.support || tilt*v.bend<=0)return false;
                m.p[1]=v.t;m.p[5]=v.bend*1.08f;
                m.shape=Model::Pitch;
            }else{
                if(16*diff(yaw,0)>=count && inner(j,yaw,m))return true;
                if(seed?seed->pick(j,m):sweep(j,m)){
                    m.shape=Model::Perspective;
                    return true;
                }
                if(16*diff(yaw,0)<count)return false;
                Axial h;
                h.fit<false>(j);
                // Leave ordinary lenses to the general solver. Its
                // cross terms distinguish Pannini from perspective.
                if(!h.support || yaw*h.bend<=0 || absf(h.bend)<2*absf(h.t))return false;
                m.p[0]=h.t;m.p[4]=h.bend*1.23f;
                m.shape=Model::Perspective;
            }
            return m.legal();
        }
    };
    static bool sweep(const Job& j,Model& guess) {
        constexpr int bins=100;
        int count[2][2][bins]{};
        int moving=0;
        for(int row=0;row<ny;row++)for(int i=0;i<nx;i++){
            auto m=j.s->coarse[row][i];
            if(!m.x && !m.y)continue;
            int xx=32*i+16-W/2,yy=32*row+16-H/2;
            moving++;
            if(diff(xx,0)<W/7||diff(m.x,0)<16)continue;
            float x=coord(xx),y=coord(yy);
            if(absf(m.x*y-m.y*x)>7+.12f*absf(m.x))continue;
            int b=nearest((m.x*x+m.y*y)/(8*x*(x*x+y*y)));
            if(b==0||diff(b,0)>=bins)continue;
            count[m.x<0][x<0][diff(b,0)]++;
        }
        int vote=0,sum=0;
        for(int dir=0;dir<2;dir++)for(int q=10;q<bins-3;q++){
            int d=2+q/12;
            int l=0,r=0,s=0;
            for(int i=q-d;i<=low(q+d,bins-1);i++){
                int a=count[dir][0][i],b=count[dir][1][i];
                l+=a;r+=b;s+=i*(a+b);
            }
            if(low(l,r)<4||l+r<=vote)continue;
            vote=l+r;
            sum=dir?-s:s;
        }
        if(vote<12 || vote*30<moving)return false;
        float q=8.f*sum/vote;
        if(absf(q)<100)return false;
        int hist[12]{};
        for(int row=0;row<ny;row++)for(int i=nx/3;i<2*nx/3;i++){
            auto m=j.s->coarse[row][i];
            float x=coord(32*i+16-W/2);
            int t=nearest(((q>0?m.x:-m.x)-absf(q)*x*x)*.25f);
            if(t>=0 && t<12)hist[t]++;
        }
        int peak=0,avg=0;
        for(int i=1;i<11;i++){
            int score=hist[i-1]+2*hist[i]+hist[i+1];
            if(score>peak){peak=score;avg=score*i+hist[i+1]-hist[i-1];}
        }
        float a=peak?4.f*avg/peak:.022f*absf(q);
        int center=0,slow=0;
        for(int row=ny/8;row<ny-ny/8;row++){
            for(int i=nx/2-nx/20;i<nx/2+nx/20;i++){
                auto m=j.s->coarse[row][i];
                slow+=diff(m.x,0)<=24 && diff(m.y,0)<=24;
                center++;
            }
        }
        if(slow*4<3*center)return false;
        if(a<.01f*absf(q)||a>.22f*absf(q))a=.022f*absf(q);
        guess={};
        guess.p[0]=q>0?a:-a;
        guess.p[4]=q-guess.p[0]*1.65f;
        if(absf(q)>280)guess.p[4]+=0.40f*(q-(q>0?260:-260));
        return true;
    }
    // Relate the velocity at a point to a chord between two endpoints
    // centered there. For a horizontal turn the chord obeys
    // dx + q*dx^2/W^2 = tx + q*x^2. Two fixed-point updates suffice
    // over most of the frame.
    static void symmetric(const Model& m,float x,float y,float& u,float& v){
        if(m.twist){
            auto q=m.axes().at(x,y,m.rim);
            u=q.u*W;v=q.v*W;
            return;
        }
        m.at(x,y,u,v);
        if(m.shape==Model::Equidistant)return;
        chord<false>(m,x,y,u,v);
    }
    template<bool general>
    static void chord(const Model& m,float x,float y,float& u,float& v){
        float tx=m.p[4],ty=m.p[5],w=1.f/(W*W);
        if(!general && m.shape==Model::Depth){tx+=x>0?m.p[6]:-m.p[6];ty+=y>0?m.p[7]:-m.p[7];}
        float h=(tx*u+ty*v)*w;
        if(absf(h)>.36f){u=v=4*W;return;}
        float gain=1-h*(1-2*h);
        if(absf(h)>.025f)gain=1/(1+h*gain);
        if(m.oblique && (general || m.shape==Model::General)){
            // Along the turn the end positions have a quadratic
            // product. The perpendicular component has a different
            // denominator. Correct it in the local camera basis.
            if(absf(h)>.04f){
                gain=1/(1+h*gain);
                gain=1/(1+h*gain);
            }
            float side=(m.p[0]*v-m.p[1]*u)*(w*gain);
            u=(u+ty*side)*gain;
            v=(v-tx*side)*gain;
            return;
        }
        u*=gain;v*=gain;
        if(absf(tx)>60)v*=1.f-(tx*m.p[0])*w;
        if(!general && m.shape==Model::Pitch)u*=1.f-(ty*m.p[1])*w;
    }
    // Screen a sparse set of tiles for a nearly uniform translation
    // and decide whether to try the wide-turn initializer.
    static int evaluate(const Job& j,bool& sparse){
        // The coarse search returns multiples of eight pixels within
        // +/-192 by +/-64. Histogram just the moving tiles. A partial
        // scroll can have a nonzero common velocity on either axis.
        unsigned short xs[49]{},ys[17]{};
        int shared=0;
        int count=0,hits=0,tall=0,score=0;
        constexpr int samples=((ny+1)/2)*(nx/2);
        Move mode{};
        for(int y=0;y<ny;y+=2)for(int i=y/2%2;i<nx;i+=2){
            auto m=j.s->coarse[y][i];
            if(!score)mode=m;
            score+=int(m.x==mode.x && m.y==mode.y)*2-1;
            count+=bool(m.x || m.y);
            if(m.x || m.y){
                int ax=24+m.x/8,ay=8+m.y/8;
                if(unsigned(ax)<49 && unsigned(ay)<17)
                    shared=high(shared,high(++xs[ax],++ys[ay]));
            }
            tall+=diff(m.x,0)>=32;
        }
        // A large stationary region and a shared velocity
        // component across most of the moving blocks are common in 2D scrolling. Avoid the
        // solve here. A full-screen turn can have a small vertical
        // component too, particularly with a narrow field of view.
        sparse=count*3<=2*samples;
        if(count<16 || (sparse && 4*shared>=3*count))return 0;
        if((mode.x||mode.y) && score>samples/2){
            for(int y=0;y<ny;y+=2)for(int i=y/2%2;i<nx;i+=2){
                auto m=j.s->coarse[y][i];hits+=m.x==mode.x && m.y==mode.y;
            }
            if(hits*20>=19*samples)return 0;
        }
        return tall*7>count?2:1;
    }
    static bool credible(const Job& j,const Model& q) {
        // A sparse check after the initial fit. Only reject large misses.
        auto& a=j.s->g[j.src&1];auto& b=j.s->g[(j.src+1)&1];
        float cost=0,still=0;
        for(int y=qh/16;y<qh;y+=qh/8)for(int x=qw/24;x<qw;x+=qw/12){
            float u,v;q.at(coord(4*x+2-W/2),coord(4*y+2-H/2),u,v);
            cost+=cap(error(a,b,x,y,u*.125f,v*.125f));
            still+=cap(float(diff(a.row(y)[x],b.row(y)[x])));
        }
        return cost<still*1.15f;
    }
    template<class Run>
    int find(const Job& j,Run run,bool screen=false){
        valid=guide=continuity=translation=paired=partial=false;
        model={};
        ratio=relative=1;
        bool sparse=false;
        int level=evaluate(j,sparse);
        if(!level)return 0;
        WideSeed seed;
        if(level>1 && j.mode>=58 && Axial::begin(j,model,&seed)){
            int rc=fit(j,run,sparse,true,true);
            if(rc)return rc;
            if(valid){
                if(j.mode>=60 && ratio>.28f){
                    View trial;
                    rc=trial.oblique(j,run,sparse);
                    if(rc)return rc;
                    if(trial.valid && trial.ratio+.03f<ratio)*this=trial;
                }
                return 0;
            }
            // A mixed turn can agree with a one-axis seed in two
            // quadrants. A rejected seed must not suppress the ordinary
            // camera solver or leave continuity evidence for a cut.
            continuity=false;
            ratio=relative=1;
        }
        bool unsupported=false;
        if(level>1 && j.mode>=60){
            View trial;
            int rc=trial.oblique(j,run,sparse,screen && !sparse?&unsupported:nullptr);
            if(rc)return rc;
            if(trial.valid){
                // A weak coupled fit can explain a roll or a wide
                // lens badly. Test the ordinary independent cross
                // terms before making the choice for the whole pair.
                if(trial.ratio>.24f){
                    View other;
                    rc=other.fit(j,run,sparse,false,false);
                    if(rc)return rc;
                    if(other.valid && other.ratio+.03f<trial.ratio &&
                       (other.continuity || !trial.continuity))trial=other;
                }
                *this=trial;
                return 0;
            }
        }
        bool wide=false;
        model={};
        if(level>1){
            Model guess;
            if((wide=seed.pick(j,guess))){
                guess.shape=Model::Perspective;
                model=guess;
            }
        }
        // A rejected oblique candidate never removes the independent
        // planar fit. Only a second failed witness in that fit can
        // shorten it. Axial, wide and sparse retries stay unchanged.
        const bool single=screen && level>1 && !wide && !sparse;
        return fit(j,run,sparse,wide,false,unsupported && single,single && !unsupported);
    }
    template<class Run>
    int fit(const Job& j,Run run,bool sparse,bool wide,bool probe,bool screen=false,bool independent=false){
        Batch b{j,model};
        b.sparse=sparse;
        int rc=0;
        for(int k=0;!wide && k<3;k++){
            b.k=k;
            if((rc=run(Batch::initialize,&b,jobs)))return rc;
            int moving=0;
            for(auto& t:b.t)moving+=t.moving;
            if(moving<18 || !b.sum().solve(model,.004f))return 0;
        }
        // Three passes above reweight the coarse vectors. Refine
        // from independent luma samples and stop at convergence.
        int loops=wide?(probe?6:8):10;
        bool unsupported_start=false;
        Settled<8> track;
        for(int k=0;k<loops;k++){
            if(probe && k==2){
                if((rc=run(Batch::spread,&b,jobs)))return rc;
                b.select_bend();
            }
            b.k=k;
            bool measure=j.mode>=68 && (k==2 || k==3);
            if((screen && k<2) || (independent && k<4)){
                if((rc=run(Batch::compare,&b,jobs)))return rc;
                if(screen && k==1 && b.unsupported(.7f,6))return 0;
                // A missing oblique guide proves nothing about a
                // planar fit. Require four independent measurements
                // from the latter, with textured, poorly aligned
                // patches and a stronger rejection on the final two.
                if(independent && k==1)unsupported_start=b.unsupported(.625f,6);
                if(unsupported_start && k==3 && !model.shape && b.unsupported(.7f,6))return 0;
            }else if((rc=run(measure?Batch::improve<true>:Batch::adjust,&b,jobs)))return rc;
            if(measure && k==3 && b.stalled())return 0;
            Model d;
            if(!(model.shape?b.sum().axial(d,model.shape==Model::Pitch):b.sum().solve(d,1.f)))return 0;
            float max=0;
            for(float c:d.p)if(absf(c)>max)max=absf(c);
            float cap=wide?35:6;float gain=max>cap?cap/max:1;
            for(int i=0;i<8;i++)model.p[i]+=gain*d.p[i]*(k>2?.80f:1.f);
            if(!model.legal(probe))return 0;
            if(k>=4 && max<0.16f && !wide && !model.shape)break;
            if(!wide && k==2 && model.flat())return 0;
            if(!wide && k==2 &&
               (absf(model.p[6])>.16f*absf(model.p[4]) || absf(model.p[4])>85) &&
               model.classify())loops=k+1+4;
            if(model.shape)model.calibrate();
            if(k==0 && !wide && (model.variation()<1.20f || !credible(j,model)))return 0;
            // The weights keep their final scale from the fourth step.
            if(k>=2 && track.add(model.p)){track.mean(model.p);break;}
        }
        if(model.variation()<=1.5f)return 0;
        // Quantize the fitted coefficients once, before validation.
        // Avoid amplifying tiny platform-specific solver differences
        // when rounding the final subpixel sample locations.
        for(auto& v:model.p)v=nearest(v*128.f)*(1.f/128);
        model.calibrate();
        b.u=model.p[0];b.v=model.p[1];
        if((rc=run(Batch::validate,&b,jobs)))return rc;
        valid=accept(b);
        return 0;
    }
    // Average disagreement at 40 sites. Use it to skip both curvature
    // sweeps when the two real images already line up.
    static float rough(const Batch& t){
        auto& a=t.j.s->g[t.j.src&1];auto& b=t.j.s->g[(t.j.src+1)&1];
        float loss=0;int n=0;
        for(int i=0;i<5;i++)for(int k=0;k<8;k++){
            int x=qw*(4*k+1+(i&1)*2)/32,y=qh*(2*i+1)/10;
            float u,v;
            symmetric(t.q,coord(4*x+2-W/2),coord(4*y+2-H/2),u,v);
            if(!inside(x,y,u*.125f,v*.125f))continue;
            n++;loss+=cap(error(a,b,x,y,u*.125f,v*.125f));
        }
        return n>=10?loss/n:32;
    }
    // Try a new curvature when the outer motion is beyond the search
    // window. In a rectilinear turn about an axis parallel to the
    // screen, center displacement and curvature share a direction.
    // Relax that assumption when there is enough motion to trust both.
    struct Radial {
        Batch& b;
        static constexpr int probes=48;
        float err[probes+1]{};
        Model candidate(int i)const{
            Model m=b.q;
            if(!i)return m;
            float x=m.p[0],y=m.p[1];
            float s=1/(.001f+absf(x)+absf(y));
            x*=s;y*=s;
            if(absf(m.p[0])+absf(m.p[1])>.015f*W){
                float z=absf(m.p[4])+absf(m.p[5]);
                if(z>50 && m.p[4]*x+m.p[5]*y>0){
                    float mix=.40f;
                    x+=(m.p[4]/z-x)*mix;y+=(m.p[5]/z-y)*mix;
                }
            }
            m.shape=Model::General;
            m.p[2]=m.p[3]=m.p[6]=m.p[7]=0;
            float k=W*(i+2)/40.f;
            m.p[4]=x*k;m.p[5]=y*k;
            return m;
        }
        static void step(void* ctx,int slot,int){
            auto& s=*static_cast<Radial*>(ctx);
            auto& t=s.b;
            auto& a=t.j.s->g[t.j.src&1];
            auto& b=t.j.s->g[(t.j.src+1)&1];
            constexpr int dy=qh/8,dx=qw/12;
            for(int k=slot;k<=probes;k+=jobs){
                Model m=s.candidate(k);
                if(!m.legal(true,true)){s.err[k]=1e8f;continue;}
                float sum=0,n=0;
                for(int y=dy/2;y<qh-2;y+=dy)
                    for(int x=dx/2;x<qw-2;x+=dx){
                        float u,v;
                        float px=coord(4*x+2-W/2),py=coord(4*y+2-H/2);
                        if(k && !m.twist){
                            float d=m.p[2]+m.p[4]*px+m.p[5]*py;
                            u=m.p[0]+px*d;
                            v=m.p[1]+py*d;
                            chord<true>(m,px,py,u,v);
                        }else symmetric(m,px,py,u,v);
                        float x0=u*.125f,y0=v*.125f;
                        if(!inside(x,y,x0,y0))continue;
                        auto c=sample<true>(a,x-x0,y-y0).value;
                        auto d=sample<true>(b,x+x0,y+y0).value;
                        sum+=cap(absf(c-d));n++;
                    }
                s.err[k]=(sum+26*4)/(n+4);
            }
        }
        void pick(){
            int best=0;
            for(int i=1;i<=probes;i++)if(err[i]<err[best])best=i;
            if(err[best]+.6f<err[0])b.q=candidate(best);
        }
    };
    // Keep the current direction, roll and zoom. Test smaller changes
    // in both curvature components together, with 1.0 at index eight.
    struct Magnitude {
        Batch& b;
        static constexpr int probes=24;
        float err[probes]{};
        static float scale(int k){return (k+16)*(1.f/24);}
        static void step(void* ctx,int slot,int){
            auto& s=*static_cast<Magnitude*>(ctx);
            auto& t=s.b;
            auto& a=t.j.s->g[t.j.src&1];
            auto& b=t.j.s->g[(t.j.src+1)&1];
            constexpr int dy=qh/8,dx=qw/12;
            for(int k=slot;k<probes;k+=jobs){
                Model m=t.q;
                m.p[4]*=scale(k);m.p[5]*=scale(k);
                if(!m.legal(true,true)){s.err[k]=1e8f;continue;}
                float loss=0;
                for(int y=dy/2;y<qh-2;y+=dy)
                    for(int x=dx/2;x<qw-2;x+=dx){
                        float u,v;
                        symmetric(m,coord(4*x+2-W/2),coord(4*y+2-H/2),u,v);
                        float x0=u*.125f,y0=v*.125f;
                        loss+=inside(x,y,x0,y0)?cap(error(a,b,x,y,x0,y0)):26;
                    }
                s.err[k]=loss;
            }
        }
        void pick(){
            int best=8;
            for(int i=0;i<probes;i++)if(err[i]<err[best])best=i;
            if(err[best]+15<err[8]){
                b.q.p[4]*=scale(best);
                b.q.p[5]*=scale(best);
            }
        }
    };
    // Overlapping motion on the two axes can defeat an initializer
    // which assumes the other rotation vanishes. Seed from the middle
    // two thirds, where a fast turn still falls inside the coarse search.
    // Start with small, mutually supported neighborhoods near the center,
    // then reweight all samples by the current two-dimensional residual.
    struct Coupled {
        Batch& b;
        static void coarse(void* obj,int id,int){
            auto& batch=static_cast<Coupled*>(obj)->b;
            auto& f=batch.j.s->coarse;
            auto& part=batch.t[id];
            auto& e=part.e;
            part.moving=0;
            e={};
            for(int row=id;row<ny;row+=jobs)for(int i=nx/6;i<nx-nx/6;i++){
                auto m=f[row][i];
                if(!m.x&&!m.y)continue;
                float x=coord(32*i+16-W/2),y=coord(32*row+16-H/2);
                float w=256.f/(256.f+m.cost);
                int pass=batch.k;
                if(!pass){
                    int support=int(distance(f[row][i-1],m)<=16)+int(distance(f[row][i+1],m)<=16);
                    support+=row>0 && distance(f[row-1][i],m)<=16;
                    support+=row+1<ny && distance(f[row+1][i],m)<=16;
                    float t=1+8*(x*x+y*y);
                    float cube=t*t*t;
                    w*=(support>=2?1.f:.05f)/(cube*cube);
                    part.moving+=support>=2;
                }else{
                    float u,v;batch.q.at(x,y,u,v);
                    float dx=u-m.x,dy=v-m.y;
                    float r=1+(dx*dx+dy*dy)*(pass==1?1.f/361:pass==2?1.f/144:1.f/81);
                    w/=r*r;
                }
                if(batch.q.shape==Model::Depth)e.radial_pair<true>(x,y,float(m.x),float(m.y),w);
                else e.radial_pair<false>(x,y,float(m.x),float(m.y),w);
            }
        }
    };
    template<class Run>
    int oblique(const Job& j,Run run,bool sparse,bool* unsupported=nullptr){
        Batch b{j,model};
        b.sparse=sparse;
        b.coupled=true;
        model.oblique=true;
        Coupled pair{b};
        int rc=0;
        for(int k=0;k<5;k++){
            b.k=k;
            if(k==3){
                auto p=model.p;
                float q=absf(p[4])+absf(p[5]);
                if(absf(p[2])>W*.005f && absf(p[2])>.04f*q)model.shape=Model::Depth;
            }
            if((rc=run(Coupled::coarse,&pair,jobs)))return rc;
            if(!k){
                int n=0;for(auto& u:b.t)n+=u.moving;
                if(n<20)return 0;
            }
            if(!b.sum().solve(model,.00001f,true))return 0;
            if(k==1){
                auto p=model.p;
                float a=absf(p[4])+absf(p[5]);
                if(a<28 || p[0]*p[4]+p[1]*p[5]<0){
                    if(a<28 || absf(p[0])+absf(p[1])<.017f*W)return 0;
                    Radial trial{b};
                    if((rc=run(Radial::step,&trial,jobs)))return rc;
                    trial.pick();
                    if(p[0]*p[4]+p[1]*p[5]<=0)return 0;
                    break;
                }
            }
        }
        auto p=model.p;
        float a=absf(p[4]),c=absf(p[5]);
        float dot=p[0]*p[4]+p[1]*p[5];
        if(a+c<75 || absf(p[4]*p[1]-p[5]*p[0])>.65f*dot || dot<128)return 0;
        float scale=1+(.001f*(a+c)<.28f?.001f*(a+c):.28f);
        p[4]*=scale;p[5]*=scale;
        if(model.shape==Model::Depth){
            p[6]*=scale;p[7]*=scale;
        }
        Settled<8> track;
        bool weak=false;
        for(int k=0;k<16;k++){
            b.k=k;
            // Let the fit near the center settle before testing the edges.
            if(k==4 && absf(p[4])+absf(p[5])>.06f*W){
                constexpr float threshold=6;
                if(rough(b)>threshold){
                    bool scale=model.shape==Model::General && absf(p[4])+absf(p[5])>.14f*W;
                    if(scale){
                        Magnitude mag{b};
                        if((rc=run(Magnitude::step,&mag,jobs)))return rc;
                        mag.pick();
                    }
                    if(!scale || rough(b)>threshold){
                        Radial trial{b};
                        if((rc=run(Radial::step,&trial,jobs)))return rc;
                        trial.pick();
                    }
                }
            }
            bool verify=j.mode>=70 && !j.schedule.partial && (k==5 || k==6);
            bool measure=(j.mode>=68 && (k==2 || k==3)) || verify;
            if(unsupported && k<4){
                if((rc=run(Batch::compare,&b,jobs)))return rc;
                if(k==1)weak=b.unsupported(.7f);
                // Wide turns can look unpromising until calibration.
                // A start that weakened twice can request an independent
                // screen on a later planar retry, even when the angular
                // solver itself still merits the entire radial sweep.
                if(k==3 && weak && b.unsupported(.75f))*unsupported=true;
                // Never stop on the later grid alone. A distorted but
                // converging combined turn can lose coverage between
                // calibration steps, then recover at the radial sweep.
                if(k==1 && weak && b.unsupported(.85f,10)){
                    *unsupported=true;
                    return 0;
                }
            }else if((rc=run(measure?Batch::improve<true>:Batch::adjust,&b,jobs)))return rc;
            if(measure && k==3 && b.stalled() && absf(p[4])+absf(p[5])<=.06f*W)return 0;
            if(verify && k==6 && b.stalled())return 0;
            Model d;
            if(model.shape==Model::Depth){
                auto& eq=b.sum();
                eq.h[6][6]+=1;eq.h[7][7]+=1;
                if(!eq.solve(d,.1f))return 0;
            }else{
                auto& eq=b.sum();
                if(k<10){
                    // A rectilinear rotation has a shared horizontal and
                    // vertical focal length. Penalize curvature perpendicular
                    // to the central motion, then let the image override it.
                    float speed=p[0]*p[0]+p[1]*p[1];
                    float err=p[1]*p[4]-p[0]*p[5];
                    float h=.05f*(10-k);
                    float w=h*(eq.h[4][4]+eq.h[5][5])/(speed+4);
                    float u=p[1]*w,v=-p[0]*w;
                    eq.h[4][4]+=u*p[1];eq.h[4][5]-=u*p[0];
                    eq.h[5][5]-=v*p[0];
                    eq.h[4][8]-=err*u;
                    eq.h[5][8]-=err*v;
                }
                if(!eq.solve(d,.1f))return 0;
            }
            float m=0;for(float v:d.p)if(absf(v)>m)m=absf(v);
            float gain=(m>42?42/m:1)*(k>=3?.8f:1.f);
            for(int i=0;i<8;i++)p[i]+=d.p[i]*gain;
            if(!model.legal(true,true))return 0;
            if(k>=5 && m<.13f)break;
            if(k>=9 && m<.5f)break;
            // The pull toward one focal length ends at the tenth step.
            if(k>=9 && track.add(p)){track.mean(p);break;}
        }
        for(auto& v:model.p)v=nearest(v*128.f)*(1.f/128);
        b.u=p[0];b.v=p[1];
        if((rc=run(Batch::validate,&b,jobs)))return rc;
        valid=accept(b);
        if(valid){
            // A strong initial bend can disappear after refinement.
            // Require a clear win over flat motion in that case.
            float bend=absf(p[4])+absf(p[5]);
            if(bend<.05f*W && relative>.50f)valid=false;
        }
        paired=valid;
        return 0;
    }
    // Refinement clips large hints. Proposal has different limits on
    // both axes, so carry the original rounded displacement between them.
    static Move bounded(Move m){
        return diff(m.x,0)>192 || diff(m.y,0)>64?Move{}:m;
    }
    Move rounded(const Rays& rays,int x,int y)const{
        float a,b;
        if(translation){a=model.p[0];b=model.p[1];}
        else rays.at(coord(x-W/2),coord(y-H/2),a,b);
        return {nearest(a),nearest(b),0};
    }
    Move motion(int x,int y)const{
        float a,b;
        if(translation){a=model.p[0];b=model.p[1];}
        else symmetric(model,coord(x-W/2),coord(y-H/2),a,b);
        return bounded({nearest(a),nearest(b),0});
    }
    void propose(Job& j,int row,int begin,int end,const Move* centers=nullptr) const;
};
} // namespace zr::adaptive
