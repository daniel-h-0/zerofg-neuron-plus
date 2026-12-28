// Host diagnostic. Estimate and render an ordinary mode 70 sequence,
// then reuse each pair's fitted state to draw alternate endpoint colors.
// Motion, HUD and foreground support are fixed through plan_all(). Any
// per-pixel tests in render() still evaluate the supplied endpoint pixels.
#include <algorithm>
#include <array>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include "pipeline.h"

namespace {
using namespace zr;
using namespace zr::adaptive;
using Image=std::vector<uint8_t>;
struct Source {
    FILE* file;
    Image a=Image(bytes),b=Image(bytes);
    explicit Source(const char* name):file(std::fopen(name,"rb")){}
    ~Source(){if(file)std::fclose(file);}
    bool open(){return file && std::fread(a.data(),1,bytes,file)==bytes;}
    bool step(){return std::fread(b.data(),1,bytes,file)==bytes;}
    bool end(){return std::fgetc(file)==EOF && std::feof(file) && !std::ferror(file);}
};

int replay(int gap,int frames,const char* left,const char* right,const char* ordinary,const char* swapped){
    if(gap<2 || gap>4 || frames<2 || frames>128)return 2;
    Source src(left),alt(right);
    if(!src.open() || !alt.open())return 3;
    FILE* original=std::fopen(ordinary,"wbx");
    if(!original)return 4;
    FILE* other=std::fopen(swapped,"wbx");
    if(!other){std::fclose(original);return 4;}
    auto state=std::make_unique<State>();
    auto grids=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Image output((gap-1)*bytes),alternate(output.size());
    std::puts("pair,cut,moving,sheets,line,camera,guided,translation,projected,overlay,foreground,rejected");
    for(int t=0;t<frames-1;t++){
        if(!src.step() || !alt.step())return 5;
        Job j{state.get(),src.a.data(),src.b.data(),output.data(),0,70,2,false};
        Work w{j,grids.get(),gap-1,false,plans.get()};
        w.run();
        std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",t,int(j.cut),int(w.moving()),
                    int(w.sheets.active),int(w.line.valid),int(w.camera.valid),int(w.camera.guide),
                    int(w.camera.translation),int(w.projected),bool(w.overlay),bool(w.fg),bool(w.rejected));
        if(std::fwrite(output.data(),1,output.size(),original)!=output.size())return 6;
        j.a=alt.a.data();j.b=alt.b.data();
        j.dest=alternate.data();
        std::fill(alternate.begin(),alternate.end(),0xa5);
        for(int k=0;k<draw_tasks;k++)w.render(k);
        if(std::fwrite(alternate.data(),1,alternate.size(),other)!=alternate.size())return 7;
        src.a.swap(src.b);alt.a.swap(alt.b);
    }
    if(!src.end() || !alt.end())return 8;
    return std::fclose(original) || std::fclose(other) || std::fflush(stdout)?9:0;
}
} // namespace
int main(int argc,char** argv){
    return argc==7?replay(std::atoi(argv[1]),std::atoi(argv[2]),argv[3],argv[4],argv[5],argv[6]):2;
}
