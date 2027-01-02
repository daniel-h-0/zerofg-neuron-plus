// Shortcuts of the projected renderer against what they replace:
// 1) displacements interpolated from the mesh of a drawing task,
// 2) one mask lookup for a strip instead of one for every sample,
// 3) the end of a camera fit that only follows its sampling grid.
// Also the short strip that ends the bottom row of tiles at 1080p.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "pipeline.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

using namespace zr;
using namespace zr::adaptive;

namespace {
std::mt19937 rng(20261223);
float any(float a,float b){return std::uniform_real_distribution<float>(a,b)(rng);}

View camera(int kind){
    View v;
    v.valid=v.guide=true;
    auto& m=v.model;
    float yaw=any(-190,190)*W/1920,pitch_=any(-60,60)*H/1080,roll=any(-60,60)*W/1920;
    // The curvature of a yaw or a pitch grows with the turn itself.
    float lens=any(.05f,.9f);
    m.p[0]=yaw;m.p[1]=pitch_;m.p[3]=roll;
    m.p[4]=lens*yaw;m.p[5]=lens*pitch_;
    if(kind==0){m.p[2]=any(-8,8);m.p[6]=any(-6,6);m.p[7]=any(-6,6);}
    if(kind==1){
        m.twist=true;m.p[2]=0;
        m.rotation.chord((m.p[0]*m.p[4]+m.p[1]*m.p[5]+m.p[3]*m.p[3])*(1.f/(W*W)));
    }
    if(kind==2){m.shape=View::Model::Perspective;m.p[1]=m.p[2]=m.p[3]=m.p[5]=0;}
    return v;
}

void check_displacements(){
    static_assert(Project::Mesh::cols==group+1);
    Job j{};j.mode=70;
    long samples=0,moved=0,refused=0,lines=0;
    int worst=0;
    for(int n=0;n<240;n++){
        View v=camera(n%3);
        Project p{v};
        const int count=1+n%3;
        Project::Times times[outputs];
        const bool bend=v.model.rotation.bend;
        if(bend)for(int k=0;k<count;k++){
            float t=j.schedule.time(count,k);
            times[k]={v.model.rotation.at(-t),v.model.rotation.at(1-t)};
        }
        for(int row=0;row<ny;row+=3)for(int i0=0;i0<nx;i0+=group){
            Project::Mesh mesh;
            mesh.build(p,j,count,i0,row,bend?times:nullptr);
            for(int i=0;i<group;i++)for(int q=1;q<4;q++){
                Project::Mesh::Line line;
                lines++;
                if(!mesh.line(i,.25f*q,line)){refused++;continue;}
                for(int y=4;y<32;y+=8){
                    Project::Step s{Project::coord((i0+i)*32+8*q-W/2),Project::coord(row*32+y-H/2),v.model};
                    for(int k=0;k<count;k++)for(int side=0;side<2;side++){
                        float t=j.schedule.time(count,k);if(!side)t=-t;else t=1-t;
                        auto a=line.tap(0,k,side,(y-16)*(1.f/16));
                        auto b=bend?s.travel(0,side?times[k].b:times[k].a):s.tap(0,t);
                        int du=diff(16*a.x+a.fx,16*b.x+b.fx),dv=diff(16*a.y+a.fy,16*b.y+b.fy);
                        worst=high(worst,high(du,dv));
                        samples++;moved+=du||dv;
                    }
                }
            }
        }
    }
    printf("mesh %d: %ld samples, %.2f%% differ, at most %d/16 pixel, %ld of %ld lines left to the exact path\n",
           H,samples,100.*moved/samples,worst,refused,lines);
    assert(worst<=1 && moved*50<samples && refused*100<lines);
}

void check_mask(bool combined=false){
    auto f=std::make_unique<Foreground>();
    memset(f.get(),0,sizeof(*f));
    f->active=true;
    auto graphic=std::make_unique<fixed::Overlay>();
    View v{};
    v.partial=combined;
    Project p{v,combined?graphic.get():nullptr,nullptr,f.get()};
    long skipped=0,near=0,total=0;
    for(int n=0;n<400;n++){
        memset(f->mask,0,sizeof(f->mask));memset(f->tile_fg,0,sizeof(f->tile_fg));
        // A few cells, alone or in blocks, some on the image border.
        for(int k=1+n%4;k--;){
            int x=int(any(0,ew)),y=int(any(0,eh)),w=1+int(any(0,12)),h=1+int(any(0,12));
            for(int r=y;r<low(eh,y+h);r++)for(int c=x;c<low(ew,x+w);c++){
                f->mask[r][c]=1+(r+c)%3;f->tile_fg[r/4][c/4]=1;
            }
        }
        if(combined){
            memset(graphic.get(),0,sizeof(*graphic));
            using O=fixed::Overlay;
            for(int k=0;k<16;k++){
                int y=int(any(0,ny)),c=int(any(0,O::groups)),i=int(any(0,2*O::width));
                graphic->part[y][c].value[i]=0xaaf5aaf5;
                graphic->used[y][c]=1;
            }
            graphic->spread();
        }
        f->spread_tiles(combined?graphic.get():nullptr);
        auto independent=std::make_unique<Foreground>(*f);
        independent->spread_tiles(nullptr);
        Project reference{v,combined?graphic.get():nullptr,nullptr,independent.get()};
        for(int ty=0;ty<ny;ty++)for(int tx=0;tx<nx;tx++){
            bool any_near=false;
            for(int r=high(0,ty-1);r<=low(ny-1,ty+1);r++)for(int c=high(0,tx-1);c<=low(nx-1,tx+1);c++)
                any_near|=f->tile_fg[r][c]!=0;
            assert(f->near_tile(tx,ty)==any_near);
        }
        for(int k=0;k<4000;k++){
            int x=32*int(any(0,nx)),y=4*int(any(0,H/4)),end=low(H,y+(k%2?4:8));
            Project::Quarters q[2]={Project::Quarters::from({x,0,0},{x,0,0}),Project::Quarters::from({x,0,0},{x,0,0})};
            for(auto& s:q){
                int u=int(any(-3200,3200)),w=int(any(-1200,1200));
                s=Project::Quarters::from({x,u,w},{x,u+int(any(-90,90)),w+int(any(-60,60))},k%3);
            }
            bool hit=false;
            for(int i=0;i<4;i++){
                auto a=q[0].tap[i],b=q[1].tap[i];
                if(!(k%3)){a.sharpen();b.sharpen();}
                hit|=p.visible_pair(y,end,8*i+4,a,b,true)!=0;
            }
            auto same=[](const Project::Offset& u,const Project::Offset& v){
                return u.x==v.x && u.y==v.y && u.fx==v.fx && u.fy==v.fy;
            };
            auto probe=[&](int stop,int ox,Project::Offset a,Project::Offset b){
                auto u=a,v=b;
                int expected=reference.visible_pair(y,stop,ox,u,v,true);
                int got=p.visible_pair(y,stop,ox,a,b,true);
                assert(expected==got && same(u,a) && same(v,b));
                return got;
            };
            int stop=low(H,y+4*(1+k%8));
            auto a=q[0].tap[0],b=q[1].tap[0],c=q[0].tap[3],d=q[1].tap[3];
            bool narrow=k%2;
            bool found=probe(stop,narrow?8:16,a,b)!=0;
            if(narrow)found|=probe(stop,24,c,d)!=0;
            if(p.clear_pair(y,stop,narrow,a,b,c,d))assert(!found);
            bool clear=p.clear(y,end,q[0],q[1]);
            assert(!(clear && hit));
            total++;skipped+=clear;near+=hit;
        }
    }
    printf("mask %d: %ld strips, %ld near a silhouette, %ld need no look at each sample\n",H,total,near,skipped);
    assert(near>total/250 && skipped>total/4);
}

void check_settled(){
    // A fit that still moves goes on. One that has arrived ends, and
    // the mean is closer to the answer than its last step.
    Settled<4> moving;
    float p[4]={0,0,0,0};
    for(int i=0;i<30;i++){for(float& v:p)v+=3.f/(1+.1f*i);assert(!moving.add(p));}
    double last=0,mean=0;
    int steps=0;
    for(int n=0;n<2000;n++){
        Settled<4> s;
        float at[4]={any(-9,9),any(-9,9),any(-9,9),any(-9,9)},out[4];
        const float goal[4]={any(-9,9),any(-9,9),any(-9,9),any(-9,9)};
        int i=0;
        for(;i<40;i++){
            for(int k=0;k<4;k++)at[k]=goal[k]+.35f*(at[k]-goal[k])+any(-.5f,.5f);
            if(s.add(at))break;
        }
        assert(i<40);
        s.mean(out);steps+=i+1;
        for(int k=0;k<4;k++){last+=std::fabs(at[k]-goal[k]);mean+=std::fabs(out[k]-goal[k]);}
    }
    printf("settled: %.1f steps, error %.3f, %.3f without the mean\n",steps/2000.,mean/8000,last/8000);
    assert(mean<.8*last && steps<2000*14);
    Settled<2> again;
    float z[2]={1,1};
    for(int i=0;i<4;i++)assert(!again.add(z));
    again.reset();
    for(int i=0;i<4;i++)assert(!again.add(z));
}

// Tiles that share the picture with local plans are drawn in 16-row strips.
// The last one at 1080p has eight rows and must be placed by its own center.
void check_bottom(){
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    View v;
    v.valid=v.guide=true;
    v.model.p[0]=9;v.model.p[1]=14;v.model.p[2]=14;v.model.p[3]=12;
    std::vector<uint8_t> a(bytes),b(bytes),out(bytes),want(bytes),wrong(bytes);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u,w;
        View::symmetric(v.model,Project::coord(x-W/2),Project::coord(y-H/2),u,w);
        auto f=[](float c,float r){return uint8_t(128+50*std::sin(r*.8f+c*.05f)+50*std::sin(c*.3f-r*.1f));};
        memset(&a[y*pitch+4*x],f(x+.5f*u,y+.5f*w),4);
        memset(&b[y*pitch+4*x],f(x-.5f*u,y-.5f*w),4);
    }
    Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
    for(int row=0;row<qh;row++)prepare(j,row);
    Project p{v};
    const int y=32*(ny-1);
    int drawn=0,sensitive=0;
    for(int i0=0;i0<nx;i0+=group){
        unsigned done=p.draw(j,nullptr,plans.get(),1,(ny-1)*(nx/group)+i0/group);
        for(int i=0;i<group;i++)if(done>>i&1){
            const int x=32*(i0+i);
            auto strips=[&](std::vector<uint8_t>& to,bool clipped){
                Job k=j;k.dest=to.data();
                for(int r=y;r<H;r+=16)
                    p.strip_pair(k,nullptr,1,x,r,low(r+16,H),clipped?low(16,H-r):16,false,false);
            };
            strips(want,true);strips(wrong,false);
            bool other=false;
            for(int r=y;r<H;r++){
                const int at=r*pitch+4*x;
                assert(!memcmp(&out[at],&want[at],128));
                other|=memcmp(&wrong[at],&want[at],128)!=0;
            }
            drawn++;sensitive+=other;
        }
    }
    printf("bottom %d: %d tiles, %d of them differ with a 16-row center\n",H,drawn,sensitive);
    assert(drawn>nx/4 && sensitive>0);
}
}

int main(){
    if constexpr(H%16!=0)check_bottom();
    check_displacements();
    check_mask();
    check_mask(true);
    check_settled();
}
