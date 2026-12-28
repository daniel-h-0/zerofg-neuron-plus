// Build a mixed local and camera case that actually reaches mode 70's
// short final strip. Draw only the suspect taps again with the old center.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include <zlib.h>
#include "pipeline.h"

using namespace zr;
using namespace zr::adaptive;
using Image=std::vector<uint8_t>;
static_assert(H==1080 && H%32==24);

static void scene(Image& out,int phase){
    View::Model m{};
    m.p[0]=9; m.p[1]=14; m.p[2]=14; m.p[3]=12;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float dx,dy;
        View::symmetric(m,Project::coord(x-W/2),Project::coord(y-H/2),dx,dy);
        if(y<H/3 && x>W/9 && x<W*8/9){dx=-21;dy=-8;}
        float u=x-.5f*phase*dx,v=y-.5f*phase*dy;
        float pattern=std::sin(v*.8f+u*.05f)+std::sin(u*.3f-v*.1f);
        for(int c=0;c<3;c++)out[4*(x+W*y)+c]=uint8_t(128+50*pattern+.5f);
        out[4*(x+W*y)+3]=255;
    }
}

static void bottom(Work& w,Image& dst,int center_height){
    auto& j=w.job;
    j.dest=dst.data();
    Project project{w.camera,w.overlay};
    const auto p=w.camera.model.p;
    int y=(ny-1)*32;
    const auto& turn=w.camera.model.rotation;
    Project::Times times{};
    if(turn.bend)times={turn.at(-.5f),turn.at(.5f)};
    for(int i=0;i<nx;i++){
        int x=32*i;
        if(!project.use(j,w.plans->p[ny-1][i],x,y))continue;
        float cx=Project::coord(x+16-W/2),cy=Project::coord(y+16-H/2);
        float rate=32.f/W*(std::abs(p[2]+2*p[4]*cx+p[5]*cy)+std::abs(p[3]+p[4]*cy));
        if(rate<1)project.strip_pair(j,nullptr,1,x,H-8,H,center_height,rate>.70f,
                                     false,false,turn.bend?&times:nullptr);
    }
    if(w.overlay)for(int k=draw_tasks-nx/group;k<draw_tasks;k++)w.overlay->paint(j,1,k);
}

static void write(gzFile f,const Image& v,int skip=0){
    int n=int(v.size())-skip;
    assert(gzwrite(f,v.data()+skip,n)==n);
}

int main(int argc,char** argv){
    assert(argc==2);
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Image a(bytes),b(bytes),out(bytes),truth(bytes);
    scene(a,-1);scene(b,1);scene(truth,0);
    Job j{s.get(),a.data(),b.data(),out.data(),0,70,2,false};
    assert(j.schedule.set(0x102u,1));
    Work w{j,levels.get(),1,false,plans.get()};
    w.run();
    assert(!j.cut && !w.projected && !w.fg && !w.line.valid && w.needs_plans());
    assert(w.camera.valid && w.camera.guide && !w.camera.translation);
    Image wrong=out;
    bottom(w,wrong,8);
    assert(wrong==out);
    bottom(w,wrong,16);
    constexpr int skip=bytes-8*pitch;
    assert(!memcmp(wrong.data(),out.data(),skip));
    int changed=0,error=0;
    for(int i=skip;i<bytes;i+=4){
        changed+=memcmp(out.data()+i,wrong.data()+i,3)!=0;
        for(int c=0;c<3;c++)error+=diff(wrong[i+c],out[i+c]);
    }
    assert(changed>0);
    std::printf("1080p strip differs at %d pixels, absolute RGB error %d\n",changed,error);
    auto f=gzopen(argv[1],"wb1");assert(f);
    write(f,a);write(f,b);write(f,truth);
    write(f,out,skip);write(f,wrong,skip);assert(gzclose(f)==Z_OK);
}
