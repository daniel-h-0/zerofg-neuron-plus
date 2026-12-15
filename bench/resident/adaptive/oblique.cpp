// Render the real views and each withheld phase directly from a
// procedural scene. Only the two endpoint images enter the worker.
// The mrad field is the requested half angle. For long focal lengths
// it is reduced by 0.6 / (focal length in image widths).
#include "check_meter.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace zr;
using namespace zr::adaptive;
using namespace zr::adaptive::fixture;
namespace {
void rotate(Bytes& a,float angle,float f,float nx,float ny,int seed){
    float c=std::cos(angle),s=std::sin(angle);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u=x+.5f-W/2,v=y+.5f-H/2;
        float m=nx*u+ny*v,n=nx*v-ny*u;
        float k=1/(c-m/f*s),along=(m*c+f*s)*k;
        float X=nx*along-ny*n*k,Y=ny*along+nx*n*k;
        // Smooth detail over irregular, higher contrast patches.
        float z=(720.f/H);
        X=X*z+seed*143.f; Y=Y*z+seed*55.f;
        float h=.107f*X+.0299f*Y,g=.0563f*Y-.009f*X;
        int i=int(std::floor(h)),j=int(std::floor(g));
        float fx=h-i,fy=g-j;
        unsigned p=hash(i,j),q=hash(i+1,j),r=hash(i,j+1),t=hash(i+1,j+1);
        unsigned base=hash(int(std::floor(X/41)),int(std::floor(Y/53)));
        auto d=a.data()+pitch*y+x*4;
        for(int l=0;l<3;l++,p>>=8,q>>=8,r>>=8,t>>=8,base>>=8){
            float top=(p&255)*(1-fx)+(q&255)*fx,bot=(r&255)*(1-fx)+(t&255)*fx;
            d[l]=uint8_t(((top*(1-fy)+bot*fy)*3+(base&255)+2)*.25f);
        }
        d[3]=255;
    }
}
// A plane can run out of texture when a very wide camera turns.
// Paint a sphere instead. Rotate each ray by its own time, using
// Rodrigues' formula independently of the camera estimator.
void sphere(Bytes& a,float angle,float f,float axis,float roll,int seed){
    float q=std::sqrt(1-roll*roll);
    float ax=-q*std::sin(axis),ay=q*std::cos(axis);
    float c=std::cos(angle),s=std::sin(angle);
    float phase=(hash(seed,71)&255)*.023f;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u=x+.5f-W/2,v=y+.5f-H/2;
        float h=1/std::sqrt(u*u+v*v+f*f);
        float d=(1-c)*(ax*u+ay*v+roll*f);
        float X=h*(c*u+ax*d+s*(ay*f-roll*v));
        float Y=h*(c*v+ay*d+s*(roll*u-ax*f));
        float Z=h*(c*f+roll*d+s*(ax*v-ay*u));
        float p=std::sin(21*X+13*Y+31*Z+phase);
        float l=std::sin(37*X-29*Y+14*Z-2*phase);
        float r=std::sin(83*X+53*Y-61*Z+phase);
        float g=std::sin(61*X-78*Y+94*Z-4*phase);
        float b=std::sin(18*X+105*Y+87*Z+3*phase);
        float base=128+32*p+28*l+(p+l>0?22:-22);
        auto out=a.data()+pitch*y+x*4;
        out[0]=uint8_t(base+29*r+9*g);
        out[1]=uint8_t(base+29*g+9*b);
        out[2]=uint8_t(base+29*b+9*r);
        out[3]=255;
    }
}
bool check(int pos,int deg,int point,int seed,bool hud,int count,int baseline=59,float roll=0){
    Bytes a(bytes),b(bytes),got(3*bytes),truth[3];
    float toRad=3.14159265f/180,axis=toRad*deg;
    float focal=.5f/std::tan(toRad*pos*.5f);
    float angle=(point*.001f)*(focal>.6f?.6f/focal:1);
    auto frame=[&](Bytes& l,float t){
        if(roll)sphere(l,(1-2*t)*angle,W*focal,axis,roll,seed);
        else rotate(l,(1-2*t)*angle,W*focal,std::cos(axis),std::sin(axis),seed);
        if(hud)meter(l);
    };
    frame(a,0);frame(b,1);
    for(int s=0;s<count;s++){
        truth[s].resize(bytes);
        frame(truth[s],float(s+1)/float(count+1));
    }
    for(int mode=baseline;mode<=baseline+1;mode++){
        auto grid=std::make_unique<Eighth[]>(2);
        auto plan=std::make_unique<Plans>();
        auto state=std::make_unique<State>();
        Job j{state.get(),a.data(),b.data(),got.data(),0,mode,2,false};
        Work w{j,grid.get(),count,false,plan.get()};
        w.run();
        for(int slot=0;slot<count;slot++){
            if(roll && std::printf("%.3f,%d,",roll,w.camera.model.twist)<0)return false;
            if(std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.6f,%lld,%lld\n",
                seed,pos,deg,point,int(hud),count+1,slot+1,mode,j.cut,w.camera.paired,w.projected,int(w.overlay!=nullptr),
                w.camera.ratio,score(got,truth[slot],slot*bytes,false),
                score(got,truth[slot],slot*bytes,true))<0)return false;
        }
    }
    return true;
}
}
int main(int argc,char** argv){
    bool quick=argc==2 && std::strcmp(argv[1],"--quick")==0;
    bool all=argc==2 && std::strcmp(argv[1],"--all-gaps")==0;
    bool stress=argc==2 && std::strcmp(argv[1],"--stress")==0;
    bool wide=argc==2 && std::strcmp(argv[1],"--wide")==0;
    bool bank=wide || (argc==2 && std::strcmp(argv[1],"--bank")==0);
    if(argc>1 && !(quick || all || stress || bank)){
        std::fprintf(stderr,"usage: oblique [--quick|--all-gaps|--stress|--bank|--wide]\n");
        return 2;
    }
    if(bank && std::printf("axis_z,twist,")<0)return 4;
    if(std::puts("seed,fov,axis,mrad,meter,gap,phase,mode,cut,paired,projected,mask,ratio,rgb_sum,region_sum")<0)return 4;
    if(bank){
        // Six pairs per field of view. Spread the direction, overlay
        // and rotation axis independently of the interpolation gap.
        int seq=0;
        for(int fov:{34,56,72,87,105,119,132,141,152,160,165,169}){
            for(int j=0;j<6;j++){
                int i=seq++;
                int axis=(i*137+j*26)%360-180;
                int travel=27+j*33+(i*11)%23;
                float roll=(i%2?1.f:-1.f)*(.18f+((i*7+j*3)%17)*.045f);
                if(!check(fov,axis,travel,1103+i,(j+i/6)%3==1,1+(j+2*(i/6))%3,wide?62:61,roll))return 4;
            }
        }
        return std::fflush(stdout)==0?0:4;
    }
    if(stress){
        // Larger rotations with independent sweep angles and varied
        // reticle visibility. Compare the wide search to mode 60.
        for(int i=0;i<180;i++){
            int fov=28+(i*19+i/13*11)%80;
            int axis=(i*53+i/17*7)%360-180;
            int travel=94+(i*31+i/7*17)%184;
            if(!check(fov,axis,travel,821+i,i%4==0,1+i%3,60))return 4;
        }
        return std::fflush(stdout)==0?0:4;
    }
    int i=0;
    for(int pos:{36,76,94,114,131,145,155,164})
        for(int angle:{25,64,96})
            for(int dir:{-146,-67,-18,12,51,101}) {
                if(!quick || i==0 || i==56 || i==133 || i==143){
                    for(int n=1;n<=3;n++)
                        if((all || n==1+i%3) && !check(pos,dir,angle,i,(i%7)<2,n))return 4;
                }
                ++i;
            }
    return std::fflush(stdout)==0?0:4;
}
