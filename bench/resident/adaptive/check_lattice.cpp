// Test the partial single-color path independently of the normal,
// whole-frame motion separation and the two-color overlay search.
#ifdef NDEBUG
#error Run with assertions enabled
#endif
#include "remaining.h"
#include "check_lattice.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
using namespace zr;
using namespace zr::adaptive;
using Image=std::vector<uint8_t>;

static void ambiguous(){
    Image regular(bytes),other(bytes);
    // The same period-34 mask can move left by 16 pixels or right by 18.
    // All visible endpoint colors agree. Their midpoints strongly differ.
    for(int t:{0,2,4}){
        witness::lattice(regular.data(),W,H,t);
        witness::lattice(other.data(),W,H,t,0,false,-17*t/2);
        int differ=0;
        for(int i=0;i<bytes;i+=4)differ+=regular[i]!=other[i];
        if(t==2)assert(differ>W*H/4);
        else assert(!differ);
    }
}
// Horizontal stripes have no observable horizontal speed. A whole
// column of the same color presents the analogous vertical ambiguity.
// Demand agreement on both endpoints, including first and last pixels.
static void stripes(){
    Image a(bytes),b(bytes),truth(bytes),out(3*bytes),split(3*bytes);
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    for(int variant=0;variant<5;variant++)for(int gap:{2,3,4}){
        bool cut=variant==4;
        int shape=cut?0:variant;
        witness::rail(a.data(),W,H,0,shape);
        witness::rail(b.data(),W,H,gap,shape,cut);
        Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
        Work w{j,levels.get(),gap-1,false,plans.get()};
        w.run();
        const auto& s=w.sheets;
        if(variant>=2){
            assert(!s.active);
            continue;
        }
        assert(s.active && !s.solid && !j.cut);
        if(!shape)assert(s.bands && !s.front.x && s.front.y==3*gap);
        else assert(s.front.x==-4*gap);
        for(int k=1;k<gap;k++){
            witness::rail(truth.data(),W,H,k,shape);
            auto actual=j.output(k-1);
            long long sum=0;
            int severe=0;
            for(int i=0;i<bytes;i+=4){
                assert(actual[i+3]==255);
                int peak=0;
                for(int c=0;c<3;c++){
                    int e=diff(actual[i+c],truth[i+c]);
                    sum+=e;peak=high(peak,e);
                }
                severe+=peak>=64;
            }
            assert(sum<19LL*W*H && 10*severe<W*H);
            if(!shape){
                assert(sum<6LL*W*H && 80*severe<W*H);
                if(gap==2)assert(sum<W*H && severe<H/4);
            }
        }
        if(gap==2)continue;
        j.dest=split.data();
        Remaining rest;
        rest.take(w,a.data(),b.data());
        for(int i=draw_tasks;i-->0;)w.render(i);
        auto tail=rest.restore(*plans);
        for(int i=draw_tasks;i-->0;)tail.render(i);
        assert(!std::memcmp(out.data(),split.data(),(gap-1)*bytes));
    }
}
int main(){
    ambiguous();
    stripes();
    Image a(bytes),b(bytes),truth(bytes),out(3*bytes),split(3*bytes);
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    for(int variant:{0,1,2})for(bool edit:{false,true})for(int gap:{2,3,4}){
        witness::lattice(a.data(),W,H,0,variant);
        witness::lattice(b.data(),W,H,gap,variant,edit);
        *state=State{};
        Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
        Work w{j,levels.get(),gap-1,false,plans.get()};
        w.run();
        const auto& s=w.sheets;
        if(edit || variant==2 || (!variant && gap==4)){
            // Leave both ambiguous paths and uncertain backgrounds to
            // the ordinary motion and cut logic.
            assert(!s.active);
            continue;
        }
        assert(s.active && !s.solid && !j.cut);
        assert(s.front.x==-4*gap && s.front.y==gap);
        assert(s.back.x==-3*gap && s.back.y==2*gap);
        int left=variant?W/8+11:W/4+5,right=variant?W*5/8-3:W*3/4-4;
        assert(s.window.left==left && s.window.right==right);
        for(int k=1;k<gap;k++){
            witness::lattice(truth.data(),W,H,k,variant);
            auto actual=j.output(k-1);
            long long sum=0;
            int bad=0,edge_bad=0;
            for(int i=0;i<bytes;i+=4){
                assert(actual[i+3]==255);
                int peak=0;
                for(int c=0;c<3;c++){
                    int e=diff(actual[i+c],truth[i+c]);
                    sum+=e;peak=high(peak,e);
                }
                if(peak<64)continue;
                int x=i/4%W;
                bad++;
                edge_bad+=diff(x,left)<32 || diff(x,right)<32;
            }
            assert(sum*2<3LL*W*H && bad<2*H && edge_bad<H/3);
        }
        if(gap<3)continue;
        j.dest=split.data();
        Remaining rest;
        rest.take(w,a.data(),b.data());
        for(int i=draw_tasks;i-->0;)w.render(i);
        auto tail=rest.restore(*plans);
        for(int i=draw_tasks;i-->0;)tail.render(i);
        assert(!std::memcmp(out.data(),split.data(),(gap-1)*bytes));
    }
    printf("%dx%d clipped lattice, aperture edges, stripes, aliases, edits and split phases passed\n",W,H);
}
