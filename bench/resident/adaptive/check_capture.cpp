// Diagnostic output must stay opt-in and require a complete paired replay.
// Run with a fresh writable directory, valid adaptive backing planes and no
// inherited RESIDENT_CROP, RESIDENT_DETAIL or RESIDENT_FRAME settings.
#ifdef NDEBUG
#error Run with assertions enabled
#endif
#include "detail.h"
#include <cassert>
#include <cstdio>
#include <filesystem>

using namespace zr;
namespace fs=std::filesystem;
using diagnostic::Observer;
static void frame(const char* value){
    if(value)assert(!setenv("RESIDENT_FRAME",value,1));
    else assert(!unsetenv("RESIDENT_FRAME"));
}
template<class F>
static void fails(F fn){
    bool failed=false;
    try{fn();}catch(const std::runtime_error&){failed=true;}
    assert(failed);
}
int main(int argc,char** argv){
    assert(argc==2 && !getenv("RESIDENT_CROP") && !getenv("RESIDENT_DETAIL") && !getenv("RESIDENT_FRAME"));
    const std::string root=argv[1];
    assert(fs::is_empty(root));
    Observer quiet(root,1,true);
    quiet.finish();
    assert(fs::is_empty(root));
    for(auto value:{"","-1","8","999999999999999999999999","a","7?","1.0"}){
        frame(value);
        fails([&]{Observer w(root,3,true);});
    }
    frame("7");
    fails([&]{Observer w(root,3,false);});
    assert(fs::is_empty(root));
    fails([&]{Observer w(root,3,true);w.finish();});
    std::vector<uint8_t> a(bytes,10),b(bytes,20);
    fails([&]{Observer w(root,3,true);w.measure(7,1,2,a.data(),a.data(),b.data());});
    auto state=std::make_unique<State>();
    Job j{state.get(),a.data(),b.data(),nullptr,7,43,2,false};
    adaptive::Work pair{j,nullptr,3};
    pair.sheets.front={1,-1,500};
    pair.sheets.back={-3,4,60};
    pair.sheets.active=true;
    Observer w(root,3,true);
    w.model(pair);
    j.src=8;
    pair.sheets.active=false;
    w.model(pair);
    for(int k=0;k<3;k++){
        w.measure(6,k,k+1,a.data(),b.data(),a.data());
        a[0]=uint8_t(40+k);
        w.measure(7,k,k+1,a.data(),a.data(),b.data());
    }
    w.finish();
    fs::path dir(root);
    std::ifstream trace(dir/"models.csv");
    std::string line;
    assert(getline(trace,line) && line=="slot,separated,front_x,front_y,back_x,back_y,cut");
    assert(getline(trace,line) && line=="7,1,1,-1,-3,4,0");
    assert(getline(trace,line) && line=="8,0,0,0,0,0,0");
    assert(!getline(trace,line));
    std::ifstream images(dir/"selected.rgba",std::ios::binary);
    std::vector<uint8_t> row(bytes);
    for(int k=0;k<3;k++){
        a[0]=uint8_t(40+k);
        for(auto p:{&a,&b}){
            assert(images.read(reinterpret_cast<char*>(row.data()),bytes));
            assert(*p==row);
        }
    }
    assert(images.get()==EOF);
    frame("all");
    fails([&]{Observer q(root,1,false);});
    fails([&]{Observer q(root,0,true);});
    fails([&]{Observer q(root,4,true);});
    fails([&]{Observer q(root,1,true);q.model(pair);});
    j.src=0;j.mode=52;
    pair.sheets={};
    pair.camera.valid=pair.camera.guide=pair.projected=true;
    pair.camera.model.p[4]=4.25f;
    fails([&]{Observer q(root,3,true);q.model(pair);q.finish();});
    fails([&]{Observer q(root,3,true);q.measure(0,0,1,a.data(),b.data(),a.data());});
    fails([&]{Observer q(root,3,true);q.model(pair);q.measure(1,0,1,a.data(),b.data(),a.data());});
    fails([&]{Observer q(root,3,true);q.model(pair);q.model(pair);});
    Observer q(root,3,true);
    for(int i=0;i<8;i++){
        j.src=i;
        q.model(pair);
        for(int k=0;k<3;k++){
            a[0]=uint8_t(3*i+k);
            q.measure(i,k,k+1,a.data(),b.data(),a.data());
        }
    }
    q.finish();
    std::ifstream sequence(dir/"sequence.rgba",std::ios::binary);
    std::ifstream projection(dir/"camera.csv");
    assert(getline(projection,line) && line.find("slot,valid,guide,continuity,projected,shape,")==0);
    for(int i=0;i<8;i++){
        assert(getline(projection,line) && line==std::to_string(i)+",1,1,0,1,0,1,1,0,0,0,0,4.25,0,0,0");
        for(int k=0;k<3;k++){
            a[0]=uint8_t(3*i+k);
            for(auto p:{&b,&a}){
                assert(sequence.read(reinterpret_cast<char*>(row.data()),bytes));
                assert(*p==row);
            }
        }
    }
    assert(sequence.get()==EOF && !getline(projection,line));
    frame(nullptr);
    puts("Pair and sequence selection, scalar traces and capture order passed");
}
