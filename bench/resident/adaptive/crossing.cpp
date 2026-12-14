// Host sweep of the crossing scene over all 32 x 32 grid origins.
// Both endpoints use the same origin. Score a fixed 80 x 80 area of
// the world around the falling square, independent of screen position.
#include "pipeline.h"
#include "check_crossing.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using namespace zr;
using Image=std::vector<uint8_t>;

struct Sweep {
    struct Pass {
        std::unique_ptr<State> state=std::make_unique<State>();
        std::unique_ptr<adaptive::Eighth[]> levels=std::make_unique<adaptive::Eighth[]>(2);
        Image output=Image(3*bytes);
        void render(const Image& a,const Image& b,int g,int mode){
            Job j{state.get(),a.data(),b.data(),output.data(),0,mode,2,false};
            adaptive::Work work{j,levels.get(),g-1};
            work.run();
        }
        const uint8_t* frame(int k)const{return output.data()+bytes*(k-1);}
    } before,after;
    Image a=Image(bytes),b=Image(bytes),truth=Image(bytes);
    void pair(int x,int y,int g){
        crossing::draw(a.data(),0,g,x,y);
        crossing::draw(b.data(),g,g,x,y);
        before.render(a,b,g,58);
        after.render(a,b,g,59);
        for(int k=1;k<g;k++){
            crossing::draw(truth.data(),k,g,x,y);
            score(x,y,g,k);
        }
    }
    void score(int x,int y,int g,int k)const{
        int n[2]{},sum[2]{},win=0,lose=0,changed=0;
        int net[ny][nx]{};
        const int left=crossing::left-14-x,top=crossing::top-24-y;
        auto l=before.frame(k),r=after.frame(k);
        for(int i=0;i<H;i++)for(int j=0;j<W;j++){
            bool crop=j>=left && j<left+80 && i>=top && i<top+80;
            int p=(i*W+j)*4;
            bool first=false,second=false,different=false;
            for(int c=0;c<3;c++,p++){
                int da=std::abs(l[p]-truth[p]),db=std::abs(r[p]-truth[p]);
                first|=da>=64;
                second|=db>=64;
                if(crop){sum[0]+=da;sum[1]+=db;}
                different|=l[p]!=r[p];
            }
            if(crop){n[0]+=first;n[1]+=second;}
            win+=first && !second;
            lose+=second && !first;
            changed+=different;
            net[i/32][j/32]+=int(second)-int(first);
        }
        int worst=0,tiles=0;
        for(auto& row:net)for(int d:row){
            if(d>worst)worst=d;
            tiles+=d>0;
        }
        constexpr double channels=80*80*3;
        std::printf("%d,%d,%d,%d,%d,%d,%.5f,%.5f,%d,%d,%d,%d,%d\n",
                    x,y,g,k,n[0],n[1],sum[0]/channels,sum[1]/channels,win,lose,changed,worst,tiles);
    }
};
}
int main(int argc,char** argv){
    bool quick=argc==2 && !std::strcmp(argv[1],"--quick");
    if(argc!=1 && !quick){
        std::fprintf(stderr,"usage: crossing [--quick]\n");
        return 2;
    }
    std::puts("x,y,gap,phase,severe58,severe59,mae58,mae59,removed,added,changed,worst_tile,tiles_worse");
    Sweep test;
    int step=quick?16:1;
    for(int x=-16;x<16;x+=step)for(int y=-16;y<16;y+=step)
        for(int g:{2,4})test.pair(x,y,g);
    return std::fflush(stdout) || std::ferror(stdout) ? 1 : 0;
}
