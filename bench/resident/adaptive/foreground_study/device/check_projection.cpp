#include <cstdio>
#include "pipeline.h"
using namespace zr;
using namespace zr::adaptive;

namespace {
// Keep inputs unavailable to constant folding. Each case lies within
// one representable float of a half-unit on the sixteenth-pixel grid.
volatile float models[][8]={
    {0x1.d4ep+7f,0x1.18p-2f,0,0x1.266p+6f,0x1.496cp+7f,0x1.9p-3f,0,0},
    {0x1.85d8p+6f,0x1.8p-5f,0,0x1.eap+4f,0x1.1268p+6f,0x1p-5f,0,0},
    {-0x1.1e4ep+8f,-0x1.1p-2f,0,-0x1.69p+6f,-0x1.93e4p+7f,-0x1.8p-3f,0,0},
    {0x1p-6f,0x1.4p-5f,-0x1.d5p+2f,0x1.4ecp+3f,0x1p-6f,0x1.cp-5f,0x1.8p-5f,0x1.ap-4f},
};
View camera{};
Job job{};
int projected(int index,int x,int first,int height,int count,int right){
    auto& m=camera.model;
    m={};
    for(int c=0;c<8;c++)m.p[c]=models[index][c];
    m.twist=index!=3;
    if(m.twist)m.rotation.chord((m.p[0]*m.p[4]+m.p[1]*m.p[5]+m.p[3]*m.p[3])*(1.f/(W*W)));
    Project p{camera};
    if(!count){
        Project::Step tap{p.coord(x+16-W/2),p.coord(first+height/2-H/2),m};
        auto left=tap.flow(-.5f);
        return p.nearest(left.u);
    }
    int col=x/32,row=first/32,start=col/group*group;
    Project::Mesh mesh{};
    mesh.build(p,job,count,start,row,nullptr);
    Project::Mesh::Line line{};
    if(!mesh.line(col-start,right?.75f:.25f,line))return 0;
    float y=(2*(first%32)+height-32)*(1.f/32);
    auto q=line.at(count-1,right,y);
    return p.nearest(q.u);
}
}
int main(){
    static_assert(H==720);
    int a=projected(0,1088,272,4,3,0);
    int b=projected(1,256,432,8,3,0);
    int c=projected(2,960,468,4,2,1);
    int d=projected(3,1216,48,16,0,0);
    std::printf("projected %d %d %d %d\n",a,b,c,d);
    if (a==-3502 && b==-1476 && c==-1655 && d==14) return 0;
    std::puts("Expected -3502 -1476 -1655 14. Check multiply-add contraction and target support.");
    return 1;
}
