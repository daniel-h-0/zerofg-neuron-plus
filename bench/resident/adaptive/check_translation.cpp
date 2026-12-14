// Exercise both the proposal and the places where a local match can
// overrule it. These checks use no recorded images or camera metadata.
#ifdef NDEBUG
#error Run with assertions enabled
#endif
#include "bands.h"
#include "check_crossing.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
namespace {
constexpr int size=W*H;
using Image=std::vector<uint32_t>;
uint8_t* plane(Image& image){return reinterpret_cast<uint8_t*>(image.data());}

using zr::crossing::texture;
void make(Image& image,int xoff,int yoff,bool quantized=false){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        image[y*W+x]=texture(x-xoff,y-yoff)+(quantized?0x10101:0);
}
void seed(State& s,int dx,int dy){
    for(auto& row:s.coarse)for(auto& m:row)m={dx,dy,0};
}
int reverse(void(*fn)(void*,int,int),void* ctx,int n){
    for(int i=n;i-->0;)fn(ctx,i,0);
    return 0;
}

struct PairTest {
    std::unique_ptr<State> state=std::make_unique<State>();
    Image a=Image(size),b=Image(size),out=Image(size*3);
    Job j{state.get(),plane(a),plane(b),plane(out),0,55,2,false};
    void shift(int x,int y,int cx,int cy){
        make(a,0,0);
        make(b,x,y,true);
        // A small, fixed overlay does not share either displacement.
        for(int v=H/3;v<H/3+24;v++)for(int u=W/3;u<W/3+96;u++)
            a[v*W+u]=b[v*W+u]=texture(21,9);
        seed(*state,cx,cy);
        View hint;
        assert(!Translation::find(j,hint,reverse));
        assert(hint.valid && hint.translation && !hint.continuity && !hint.guide);
        assert(!distance(hint.motion(W/2,H/2),Move{x,y,0}));
        assert(!distance(hint.motion(W-1,H-1),Move{x,y,0}));
        assert(!Translation::screen_grid<true>(j));
        assert(!Translation::screen_grid<false>(j));
        // On a failed barrier do not publish an unverified proposal.
        for(int stop=1;stop<=4;stop++){
            View other;
            int calls=0;
            auto fail=[&](auto fn,void* ctx,int n){
                return ++calls==stop?83:reverse(fn,ctx,n);
            };
            assert(Translation::find(j,other,fail)==83 && calls==stop);
            assert(!other.valid && !other.translation);
        }
    }
    void reject(){
        View hint;
        auto none=[&](){
            assert(!Translation::find(j,hint,reverse));
            assert(!hint.translation && !hint.valid);
        };
        // Zero votes avoid the expensive checks entirely.
        make(a,0,0);make(b,12,4,true);
        seed(*state,0,0);
        assert(!Translation::find(j,hint,[](auto,void*,int){return 7;}));
        assert(!hint.valid);
        // A repeated stationary pattern can have perfect endpoint
        // agreement and still be wrong at a fractional displacement.
        for(bool row:{false,true}){
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                auto px=[&](int u,int v){
                    uint32_t base=((row?v:u)&1)?0xffb0b0b0u:0xff101010u;
                    return base+(texture(u,v)&0x3f3f3fu);
                };
                a[y*W+x]=px(x,y);
                b[y*W+x]=px(x-(row?0:16),y-(row?8:0));
            }
            seed(*state,row?0:16,row?8:0);
            auto t=Translation::Search{j}.verify(row?0:16,row?8:0);
            assert(t.accepts());
            assert(Translation::screen_grid<true>(j)==row);
            assert(Translation::screen_grid<false>(j)!=row);
            none();
        }
        seed(*state,16,8);
        make(a,0,0);make(b,0,0,true);
        none();
        make(b,600,-179); // Unrelated scene.
        none();
        make(b,16,8);
        for(int k=0;k<size/2;k++)b[k]=texture(k,13);
        none();
    }
    void parallax(int dx,int dy,int x,int y){
        // Give the conventional seeds the wrong plane and supply
        // a single translation for the faster plane.
        make(a,0,0);make(b,x,y);
        seed(*state,8*rnd(dx,8),8*rnd(dy,8));
        auto hint=[=](int,int){return Move{dx,dy,0};};
        for(int r:{0,ny/2,ny-1}){
            refine_row<4,true,0,true,true>(j,r,0,nx,hint);
            for(int i=2;i<nx-2;i++){
                if((r==0 && y<0) || (r==ny-1 && y>0))continue;
                assert(!distance(state->fine[r][i],Move{x,y,0}));
            }
        }
        // Stationary content must still win when present.
        make(b,0,0);
        refine_row<4,true,0,true,true>(j,1,0,nx,hint);
        for(auto m:state->fine[1])assert(!m.x && !m.y);
    }
    void periods(){
        j.mode=57;
        using Search=Translation::Search;
        using Support=Search::Support;
        // Distinct nearby guesses survive until the common grid. Include
        // the same tie order that the original candidate used.
        Translation::Ranked rank;
        rank.check(5,0,80);
        rank.check(6,0,79);
        assert(rank.pick.x==5 && rank.second.pick.x==6);
        rank.check(7,0,52);
        assert(rank.pick.x==7 && rank.second.pick.x==5);
        rank.check(8,0,55);
        assert(rank.pick.x==7 && rank.second.pick.x==8);
        View::Periods limits;
        limits.admit(15);
        assert(!limits.has(15) && !limits.has(30));
        limits.admit(16);
        limits.admit(400);
        assert(!limits.has(399));
        limits.admit(399);
        assert(limits.has(16) && limits.has(17) && !limits.has(18));
        assert(limits.has(31) && limits.has(32) && limits.has(33));
        assert(limits.has(399) && !limits.has(400));
        // Most rows have a 32-pixel period but a distinct strip establishes
        // which direction is correct. A foreground at another speed can
        // also have the opposite velocity without sharing a single match.
        auto arrange=[&](bool pattern){
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                bool repeated=pattern && y<3*H/4;
                int dx=pattern || y<H*9/10?-19:13;
                a[y*W+x]=texture(repeated?x%32:x,y);
                b[y*W+x]=texture(repeated?(x-dx)%32:x-dx,y);
            }
            seed(*state,-16,0);
        };
        Search search{j};
        Support left{},right{};
        // Two strips of complete agreement are sufficient. With
        // only 64 common pixels, nine unique ones protect a real
        // second layer even if both shifts align other regions.
        left.word[0]=left.word[1]=right.word[0]=~0u;
        right.word[1]=0x7fffffffu;
        assert(!left.repeats(right));
        right.word[1]=~0u;
        right.word[2]=0xff;
        assert(left.repeats(right));
        right.word[2]=0x1ff;
        assert(!left.repeats(right) && right.repeats(left));
        auto common=[&](){
            auto a=search.verify<true>(-19,0,&left);
            auto b=search.verify<true>(13,0,&right);
            assert(a.wins && b.wins && left.x==-19 && right.x==13);
            return left.repeats(right);
        };
        arrange(true);
        assert(common());
        View hint;
        assert(!Translation::find(j,hint,reverse) && hint.translation && hint.valid);
        assert(hint.model.p[0]==-19 && !hint.continuity);
        assert(hint.periods.has(32) && hint.periods.has(64));
        for(int shift:{12,13,14,45,-51}){
            Plan primary{{-19,0,19},{shift,0,23},true,true,false};
            Plan alt{primary.second,primary.main,true,true,false};
            for(auto plan:{primary,alt}){
                assert(resolve_period(hint.periods,-19,plan));
                assert(plan.main.x==-19 && plan.main.cost==19 && plan.layers && !plan.dual);
                assert(!plan.second.x && plan.prefer_main);
            }
        }
        for(auto m:{Move{13,1,0},Move{0,0,0},Move{-8,0,0},Move{35,0,0}}){
            Plan plan{{-19,0,0},m,true,true,false};
            assert(!resolve_period(hint.periods,-19,plan) && plan.dual);
        }
        Plan plan{{-19,0,0},{13,0,0},true,true,false};
        assert(!resolve_period(hint.periods,0,plan));
        assert(!resolve_period(hint.periods,-25,plan));
        plan.dual=false;
        assert(!resolve_period(hint.periods,-19,plan));
        plan.dual=true;
        arrange(false);
        assert(!common());
        hint={};
        assert(!Translation::find(j,hint,reverse));
        assert(hint.translation && hint.model.p[0]==-19 && !hint.periods.has(32));
        assert(!resolve_period(hint.periods,-19,plan) && plan.dual);

        // Equality, unrelated content and stationary screen grids never
        // provide the moving-pixel support required for a repeat.
        make(a,0,0);
        for(int i=0;i<size;i++)b[i]=a[i];
        search.verify<true>(16,0,&left);
        assert(!left.repeats(left));
        reject();
        shift(192,64,192,64);
        shift(-192,-64,-192,-64);
    }
    void local(){
        // A small object moves down seven pixels. Stationary detail and
        // a ten-pixel pan win the two population votes around it.
        constexpr int c=10,r=7;
        auto plans=std::make_unique<Plans>();
        auto& f=plans->middle.adjusted;
        auto& raw=state->fine;
        View hint;
        hint.valid=hint.translation=hint.guide=true;
        hint.model.p[0]=-10;
        Move object{0,7,495};
        make(a,0,0);
        make(b,object.x,object.y);
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++)
            raw[y][x]=f[y][x]={x%3==0?-10:0,0,100};
        raw[r][c]=f[r][c]=object;
        auto choose=[&](int mode){
            j.mode=mode;
            plans->collect(raw,r,mode);
            plans->finalize(j,r,hint);
            return plans->p[r][c];
        };
        Plan old=choose(55);
        assert(old.layers && !distance(old.main,{}) && !distance(old.second,{-10,0,0}));
        hint.guide=false;
        assert(choose(56).layers);
        hint.guide=true;
        hint.translation=false;
        assert(choose(56).layers);
        hint.translation=true;
        Plan keep=choose(56);
        assert(!keep.layers && !keep.dual && !keep.bracket && !keep.prefer_main);
        assert(!distance(keep.main,object) && keep.main.cost==object.cost);
        plans->middle.screened[r][c]=true;
        assert(distance(choose(56).main,object));
        plans->middle.screened[r][c]=false;

        // A clipped window must not treat the tile itself or a diagonal as
        // an independent neighbor. One genuine adjacent match is enough.
        for(int x:{0,nx-1})for(int y:{0,ny-1}){
            int i=x?x-1:1,k=y?y-1:1;
            f[y][x]=f[k][i]=object;
            assert(!local_wins(j,x,y,f,old));
            f[y][i]={1,7,0};
            assert(local_wins(j,x,y,f,old));
            f[y][i]={};
            f[k][x]={0,6,0};
            assert(local_wins(j,x,y,f,old));
        }
        // Full and rebased inputs must give the same evidence.
        int first=r*32-64;
        Job band=j;
        band.a+=first*pitch;
        band.b+=first*pitch;
        band.first_row=first;
        assert(local_wins(band,c,r,f,old));
        auto reject=[&](Move m){
            make(b,m.x,m.y);
            raw[r][c]=f[r][c]=m;
            assert(!local_wins(j,c,r,f,old));
        };
        reject({0,7,4097});    // Inconsistent with the original search.
        reject({0,1,0});       // Too close to a population vote.
        reject({119,-45,0});   // A far copy of the same motif.
        reject({-20,0,0});     // Extrapolating a repeating horizontal pattern.
        // A weak two-tone match is enough inside one tile. Beyond
        // it, even an exact local match needs stronger counterevidence.
        auto stripes=[&](int d,int contrast){
            raw[r][c]=f[r][c]={0,d,0};
            for(int y=0;y<H;y++){
                for(int x=0;x<W;x++){
                    auto at=[&](int v){return 0xff000000u|uint32_t((v&2)?contrast:0);};
                    a[y*W+x]=at(y);b[y*W+x]=at(y-d);
                }
            }
            return local_wins(j,c,r,f,old);
        };
        assert(stripes(30,20));
        assert(!stripes(34,20));
        assert(stripes(34,40));
        raw[r][c]=f[r][c]=object;
        make(a,0,0);
        make(b,0,0);
        assert(!local_wins(j,c,r,f,old));
        make(b,-10,0);
        assert(!local_wins(j,c,r,f,old));
    }
    void crossing(){
        // A repeated background gets two horizontal votes. The center
        // is dropping 38 pixels and every overlapping patch sees it.
        auto plans=std::make_unique<Plans>();
        auto& m=plans->middle;
        constexpr int y=6,x=7,task=y*(nx/group)+x/group;
        auto& p=plans->p[y][x];
        Move local{0,38,0};
        p={{-27,0,0},{-13,0,0},true,true,true};
        m.adjusted[y][x]=state->fine[y][x]=local;
        for(int q=0;q<4;q++)m.corner[y+q/2][x+q%2]=local;
        auto accepts=[&](){return supported_center(j,*plans,x,y,-27);};
        assert(accepts() && !supported_center(j,*plans,x,y,0));
        m.screened[y][x]=true;
        assert(!accepts());
        m.screened[y][x]=false;
        for(int* axis:{&p.main.y,&p.second.y}){
            *axis=1;
            assert(!accepts());
            *axis=0;
        }
        state->fine[y][x].x=4;
        assert(!accepts());
        state->fine[y][x]=local;
        for(int q=0;q<4;q++){
            m.corner[y+q/2][x+q%2]={3,38,0};
            assert(accepts()==(q<2));
        }
        auto place=[&](int dx,int dy){
            m.adjusted[y][x]=state->fine[y][x]={dx,dy,0};
            for(int q=0;q<4;q++)m.corner[y+q/2][x+q%2]={dx,dy,0};
        };
        place(0,3);assert(!accepts());
        place(0,52);assert(!accepts());
        place(-27,0);assert(!accepts());
        p.main.x=5;
        place(-28,0);assert(accepts());
        place(-29,0);assert(!accepts());
        p.main.x=-27;
        place(0,38);
        make(a,0,0);
        make(b,0,38);
        // Isolate the final decision. The preferred layer already
        // equals the camera shift so the camera cannot win the tile.
        Job test{state.get(),plane(a),plane(b),plane(out),0,58,2,false};
        Work w{test,nullptr,1,false,plans.get()};
        w.camera.valid=w.camera.guide=w.camera.translation=true;
        w.camera.model.p[0]=-27;
        constexpr int at=(y*32+15)*W+x*32+16;
        auto read=[&](){
            w.render(task);
            return out[at];
        };
        auto before=read();
        assert(before!=a[at-19*W]);
        test.mode=59;
        assert(read()==a[at-19*W]);
        w.camera.guide=false;
        assert(read()==before);
        w.camera.guide=true;
        w.camera.model.p[1]=1;
        test.mode=58;
        auto vertical=read();
        test.mode=59;
        assert(read()==vertical);
    }
    void fall(){
        // Recover the motion from the two images alone. No seeded
        // vectors or reused frame history, even between the two modes.
        zr::crossing::draw(plane(a),0,2);
        zr::crossing::draw(plane(b),2,2);
        auto render=[&](int mode){
            auto cold=std::make_unique<State>();
            auto levels=std::make_unique<Eighth[]>(2);
            Job test{cold.get(),plane(a),plane(b),plane(out),0,mode,2,false};
            Work w{test,levels.get(),1};
            w.run();
            assert(!test.cut && w.camera.translation && w.camera.guide);
            Image truth(size);
            zr::crossing::draw(plane(truth),1,2);
            return zr::crossing::score(plane(truth),plane(out));
        };
        auto before=render(58);
        auto after=render(59);
        std::printf("%dx%d crossing tile changed %d -> %d, severe %d -> %d\n",
                    W,H,before.changed,after.changed,before.severe,after.severe);
        assert(2*after.changed<before.changed && 2*after.severe<before.severe);
    }
    void ties(){
        constexpr int r=6,c=8;
        auto plans=std::make_unique<Plans>();
        View hint;
        hint.valid=hint.translation=hint.guide=true;
        hint.model.p[0]=-12;
        auto choose=[&](int mode){
            j.mode=mode;
            for(int y=0;y<ny;y++)for(int x=0;x<nx;x++)
                state->fine[y][x]=plans->middle.adjusted[y][x]=Move{x==c-1?20:-12,0,0};
            plans->collect(state->fine,r,mode);
            plans->finalize(j,r,hint);
            return plans->p[r][c];
        };
        assert(!choose(54).prefer_main);
        hint.guide=false;
        assert(!choose(55).prefer_main);
        hint.guide=true;
        hint.model.p[0]=20;
        assert(!choose(55).prefer_main);
        hint.model.p[0]=-12;
        plans->middle.screened[r][c]=true;
        assert(!choose(55).prefer_main);
        plans->middle.screened[r][c]=false;
        Plan p=choose(55);
        assert(p.layers && p.dual && p.prefer_main && p.main.x==-12 && p.second.x==20);
        // Both vectors explain a 32-pixel repeat perfectly. Only the
        // phase distinguishes them. Use an interior and a clamped strip.
        for(int i=0;i<size;i++){
            a[i]=texture(i%32,0);
            b[i]=texture((i+12)%32,0);
        }
        for(int x:{0,c*32,W-32}){
            constexpr int offset=15;
            int pos=x+offset;
            auto render=[&](){
                synth<1,true,true,true,true>(j,x,0,1,p);
                assert(out[pos]>>24==255);
                return out[pos];
            };
            p.prefer_main=false;
            assert(render()==a[pos-10]);
            p.prefer_main=true;
            assert(render()==a[pos+6]);
            uint32_t saved=b[pos-6];
            b[pos-6]^=0x00ffffff;
            // If only the alternate matches, it wins unconditionally.
            assert(render()==a[pos-10]);
            b[pos-6]=saved;
            b[pos+10]^=0x00ffffff;
            assert(render()==a[pos+6]);
            b[pos+10]^=0x00ffffff;
        }
    }
};
}
int main(){
    PairTest t;
    t.shift(13,-3,8,0);
    t.shift(-33,17,-32,16);
    t.shift(-104,0,24,0); // Wrong horizontal period.
    t.shift(192,64,192,64);
    t.shift(-192,-64,-192,-64);
    t.reject();
    t.parallax(-17,0,-9,0);
    t.parallax(24,-6,12,-3);
    t.parallax(18,6,9,3);
    t.ties();
    t.local();
    t.periods();
    t.crossing();
    t.fall();
    std::printf("%dx%d translation, parallax, local motion and repeated layer checks passed\n",W,H);
}
