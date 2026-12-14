// A translation is useful even when every pixel has changed slightly.
// Select a displacement on textured strips, check different strips
// across the frame and let local matches compete with the result.
// The proposal cannot trigger whole-frame rendering or suppress a cut.
#pragma once
#include "scroll.h"
namespace zr::adaptive {
struct Translation {
    struct Test {
        int dx=0,dy=0,sum=0,still=0,close=0,hard=0,wins=0,score=0;
        static constexpr int samples=192,n=32*samples;
        bool accepts()const{
            // Require broad agreement and a small high-error tail.
            return wins>n/30 && still>4*n && 10*sum<6*still && hard*16<n && close*6>=5*n;
        }
    };
    struct Candidate {
        Move pick{0,0,1<<28};
        void check(int x,int y,int v){
            int score=v+diff(x,0)+diff(y,0);
            if(score<pick.cost)pick={x,y,score};
        }
    };
    // Ranking a single shift per 16-pixel interval can discard the
    // real motion before it reaches the common verification grid.
    struct Ranked : Candidate {
        Candidate second{};
        void check(int x,int y,int v){
            int score=v+diff(x,0)+diff(y,0);
            if(score<pick.cost){
                second.pick=pick;
                pick={x,y,score};
            }else if(score<second.pick.cost)second.pick={x,y,score};
        }
    };
    struct Search {
        static constexpr int radius=7,height=2*radius+1;
        static constexpr int seeds=3,sample=20;
        const Job& j;
        static constexpr int finalists=7;
        Move seed[finalists]{};
        int used=0;
        Candidate options[height*seeds]{};
        Test checked[finalists]{};
        int active=0,peak=0;
        // A pan can line up two different copies of the same texture.
        // Record which of the same 1,024 reference pixels improved for
        // each horizontal finalist. Only sample strips anchored in A.
        struct Support {
            int x=0;
            unsigned word[32];
            // Two real layers can also overlap on the common grid.
            // Keep the alternate if it explains a substantial set of
            // moving pixels that the winner cannot explain.
            bool repeats(const Support& alternate)const{
                int both=0,extra=0;
                for(int i=0;i<32;i++){
                    auto v=alternate.word[i];
                    both+=__builtin_popcount(v&word[i]);
                    extra+=__builtin_popcount(v&~word[i]);
                }
                return both>=64 && both>=8*extra;
            }
        };
        Support matches[seeds+finalists]{};
        int start=0;
        void periods(int dx,View::Periods& output)const{
            const Support* winner=nullptr;
            for(auto& m:matches)if(m.x==dx)winner=&m;
            if(!winner)return;
            for(auto& m:matches){
                int space=diff(dx,m.x);
                if(m.x && space>=16 && winner->repeats(m))output.admit(space);
            }
        }
        bool poll(){
            unsigned short hist[17*49]{};
            for(int y=0;y<ny;y+=2)for(int x=(y/2)%2;x<nx;x+=2){
                auto v=j.s->coarse[y][x];
                if(!v.x&&!v.y)continue;
                int u=v.x/8+24,r=v.y/8+8;
                if(unsigned(u)<49 && unsigned(r)<17){
                    peak=high(peak,++hist[r*49+u]);
                    active++;
                }
            }
            if(active<16||peak<7||peak*9<active)return false;
            for(int k=0;k<seeds;k++){
                int top=0;
                for(int q=1;q<49*17;q++)if(hist[q]>hist[top])top=q;
                if(hist[top]<4)break;
                seed[used++]={(top%49-24)*8,(top/49-8)*8,hist[top]};
                hist[top]=0;
            }
            return used;
        }
#ifdef __hexagon__
        static auto detail(V a,const uint8_t* next){
            return Q6_Q_vcmp_gt_VwVw(sad(a,load(next)),Q6_V_vsplat_R(14));
        }
        static V weighted(V v,HVX_VectorPred edge){
            return Q6_V_vmux_QVV(edge,Q6_Vw_vasl_VwR(v,3),v);
        }
#endif
        // Leave one pixel on the right for a full vector of gradients.
        // Sum 8-bit RGB differences in 32-bit lanes even for 8x weights.
        template<bool Track=false>
        Test verify(int dx,int dy,Support* proof=nullptr)const{
            unsigned marker=1;
            if constexpr(Track){
                proof->x=dx;
#ifndef __hexagon__
                for(auto& w:proof->word)w=0;
#endif
            }
            constexpr int samples=Test::samples;
            int e=dx*4+dy*pitch;
#ifdef __hexagon__
            V sum{},still{},wins{},hard{},right{},score{},mask{};
            V one=Q6_V_vsplat_R(1),cap=Q6_V_vsplat_R(96);
#else
            int sum=0,still=0,wins=0,hard=0,right=0;
            int score=0;
#endif
            for(int k=0;k<samples;k++){
                int x=k%16,y=k/16;
                // All contenders see the same reference pixels. Keep
                // a common margin for all possible shifts and the
                // extra gradient pixel, including at the right edge.
                constexpr int sx=200,sy=72;
                constexpr int ix=W-33-2*sx,iy=H-1-2*sy;
                int u=sx+x*ix/15+(x&&x<15?(13*k+7*y)%43-21:0);
                int v=sy+y*iy/11+(y&&y<11?(11*k+3*x)%35-17:0);
                int p=u*4+v*pitch;
                bool side=(x+y)&1;
#ifdef __hexagon__
                V a=load(j.a+p),b=load(j.b+(p+e));
                V z=side?sad(load(j.a+(p+e)),b):sad(a,load(j.b+p));
                V t=sad(a,b);
                sum=add(sum,Q6_Vw_vmin_VwVw(t,cap));
                still=add(still,Q6_Vw_vmin_VwVw(z,cap));
                wins=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(z,add(t,Q6_V_vsplat_R(8))),wins,one);
                V e160=Q6_Vw_vmin_VwVw(t,Q6_V_vsplat_R(160));
                score=add(score,weighted(e160,detail(a,j.a+p+4)));
                auto close=Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(19),t);
                right=Q6_Vw_condacc_QVwVw(close,right,one);
                if constexpr(Track)if(!side && k%3==0){
                    auto moved=Q6_Q_vcmp_gt_VwVw(z,Q6_V_vsplat_R(18));
                    mask=Q6_Vw_condacc_QVwVw(Q6_Q_and_QQ(close,moved),mask,Q6_V_vsplat_R(int(marker)));
                }
                hard=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(t,Q6_V_vsplat_R(63)),hard,one);
#else
                for(int i=p;i<p+128;i+=4){
                    int c=i+(side?e:0);
                    int z=Sheets::error(j.a+c,j.b+c),t=Sheets::error(j.a+i,j.b+(i+e));
                    sum+=low(t,96);still+=low(z,96);
                    int nb=i+4;
                    int grad=Sheets::error(j.a+i,j.a+nb);
                    int w=grad>14;
                    score+=low(t,160)*(1+7*w);
                    wins+=t+8<z;hard+=t>=64;right+=t<=18;
                    if constexpr(Track)if(!side && k%3==0 && t<=18 && z>18)
                        proof->word[(i-p)/4]|=marker;
                }
#endif
                if constexpr(Track)if(!side && k%3==0)marker<<=1;
            }
#ifdef __hexagon__
            if constexpr(Track)memcpy(proof->word,&mask,sizeof(mask));
#endif
            auto total=[](auto q){
#ifdef __hexagon__
                return Sheets::total(q);
#else
                return q;
#endif
            };
            return {dx,dy,total(sum),total(still),total(right),total(hard),total(wins),total(score)};
        }
        // Sample a jittered grid. A closely clustered probe pattern
        // would allow one repeated tile to monopolize the vote.
        static int probe(int k) {
            const int cols=5,rows=4;
            static_assert(sample==cols*rows);
            int w=W-464,h=H-160;
            int x=216+((k%cols)*64+((k*37+k*k*13)%46+9))*w/(64*cols);
            int y=80+((k/cols)*64+((k*17+k*k*7)%52+6))*h/(64*rows);
            return y*pitch+x*4;
        }
        template<int N,class C>
        static void span(const Job& j,int x,int y,C& c){
#ifdef __hexagon__
            // Evaluate eight adjacent integer shifts of a 32-pixel strip.
            V p[8]{};
            V cap=Q6_V_vsplat_R(96);
#pragma clang loop unroll(disable)
            for(int k=0;k<N;k++){
                int i=probe(k),m=i+x*4+y*pitch;
                V a=load(j.a+i);
                auto edge=detail(a,j.a+i+4);
                V left=load(j.b+m),right=load(j.b+m+128);
#pragma clang loop unroll(full)
                for(int r=0;r<8;r++){
                    V b=r?Q6_V_valign_VVR(right,left,4*r):left;
                    p[r]=add(p[r],weighted(Q6_Vw_vmin_VwVw(sad(a,b),cap),edge));
                }
            }
            alignas(128) int sums[32];
            reduce(p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],sums);
            for(int r=0;r<8;r++)c.check(x+r,y,sums[4*r]);
#else
            for(int r=0;r<8;r++){
                int d=4*(x+r)+y*pitch,cost=0;
                for(int k=0;k<N;k++){
                    int i=probe(k);
                    for(int l=i;l<i+128;l+=4){
                        int grad=Sheets::error(j.a+l,j.a+l+4);
                        bool w=grad>14;
                        cost+=low(96,Sheets::error(j.a+l,j.b+(l+d)))*(1+7*w);
                    }
                }
                c.check(x+r,y,cost);
            }
#endif
        }
        static void solve(void* ctx,int i,int){
            auto& s=*static_cast<Search*>(ctx);
            auto v=s.seed[i/height];
            int y=v.y+(i%height)-radius;
            span<sample>(s.j,v.x-7,y,s.options[i]);
            span<sample>(s.j,v.x+1,y,s.options[i]);
        }
        Candidate resolve(int i){
            Candidate c;
            for(int k=i*height;k<(i+1)*height;k++)
                if(options[k].pick.cost<c.pick.cost)c=options[k];
            return c;
        }
        static void wider(void* ctx,int i,int){
            auto& s=*static_cast<Search*>(ctx);
            for(int k=0;k<s.used;k++){
                int y=s.seed[k].y;
                // At most two rows are revisited. The third block of
                // options is available after solving the coarse seeds.
                if(!k && s.j.mode>=57 && s.used<seeds){
                    Ranked c;
                    span<sample>(s.j,16*i-119,y,c);
                    span<sample>(s.j,16*i-111,y,c);
                    s.options[i]=c;
                    s.options[s.used*height+i]=c.second;
                    continue;
                }
                s.options[k*height+i]={};
                span<sample>(s.j,16*i-119,y,s.options[k*height+i]);
                span<sample>(s.j,16*i-111,y,s.options[k*height+i]);
            }
        }
        static void check(void* ctx,int i,int){
            auto& s=*static_cast<Search*>(ctx);
            auto v=s.seed[i];
            if(s.j.mode>=57 && v.x && !v.y)
                s.checked[i]=s.verify<true>(v.x,0,&s.matches[s.start+i]);
            else s.checked[i]=s.verify(v.x,v.y);
        }
        // Preserve distinct minima until the denser common-grid
        // check. A tile period can produce a stronger low-sample match
        // than the true displacement.
        void shortlist(){
            int count=(used+(j.mode>=57 && used<seeds))*height;
            int k=0;
            for(;k<finalists;k++){
                int top=-1;
                for(int i=0;i<count;i++){
                    auto& v=options[i].pick;
                    if(v.cost>=(1<<28))continue;
                    if(top<0 || v.cost<options[top].pick.cost)top=i;
                }
                if(top<0)break;
                seed[k]=options[top].pick;
                options[top].pick.cost=1<<28;
            }
            used=k;
        }
        template<class Run>
        int select(Test& best,Run run){
            int rc=run(check,this,used);
            if(rc)return rc;
            for(int i=0;i<used;i++){
                auto& t=checked[i];
                if((t.dx||t.dy) && (!(best.dx||best.dy) || t.score<best.score))best=t;
            }
            return 0;
        }
    };

    // Dense stationary scanlines can line up after a shift of one
    // period. Moving that pattern in the intermediate images causes
    // a flash even if the endpoint match is perfect. Look for the
    // same signed edge in two widely separated strips of both inputs.
    // A few fixed lines (a HUD, one platform) do not veto a suggestion.
    template<bool Rows>
    static bool screen_grid(const Job& j){
        constexpr int length=Rows?W:H,span=Rows?H:W,tests=48;
        constexpr int stride=Rows?4:pitch,across=Rows?pitch:4;
        static_assert(length>=64 && span>tests);
        int aligned=0;
        for(int k=0;k<tests;k++){
            int line=8+k*(span-21)/tests+((Rows?29:37)*k+(Rows?23:31)*k*k)%11;
            int offset=k*(Rows?229:137)%(length/2-32);
            auto polarity=[&](const uint8_t* src,int side){
                int base=line*across+(offset+side*(length/2))*stride;
                int d=0;
                for(int i=0;i<8;i++){
                    auto a=src+base+4*i*stride,b=a+across;
                    d+=(a[0]+a[1]+a[2])-(b[0]+b[1]+b[2]);
                }
                return int(d>=48*8)-int(d<=-48*8);
            };
            int sign=polarity(j.a,0);
            if(sign && polarity(j.b,0)==sign && polarity(j.a,1)==sign &&
               polarity(j.b,1)==sign && ++aligned>=tests/6)return true;
        }
        return false;
    }

    template<class Run>
    static int find(const Job& j,View& hint,Run run){
        Search s{j};
        if(!s.poll())return 0;
        Test best;
        int rc=run(Search::solve,&s,s.used*Search::height);
        if(rc)return rc;
        for(int i=0;i<s.used;i++)s.seed[i]=s.resolve(i).pick;
        if((rc=s.select(best,run)))return rc;
        // A regular tile map can put the strongest coarse peak a
        // whole period away. Include a broader row at zero vertical
        // displacement and another at the measured vertical offset.
        s.used=1;
        s.seed[0]={};
        if(best.dy)s.seed[s.used++]={0,best.dy,0};
        if((rc=run(Search::wider,&s,Search::height)))return rc;
        s.shortlist();
        s.start=Search::seeds;
        if((rc=s.select(best,run)))return rc;
        constexpr int n=Test::n;
        // A strong gain over staying still on a broadly supported
        // horizontal motion can survive a second moving plane.
        bool broad=j.mode>=57 && !best.dy && diff(best.dx,0)>=4 && diff(best.dx,0)<=64 &&
            best.wins*10>n*3 && best.sum*2<best.still && best.still>6*n &&
            best.close*3>=2*n && best.hard*8<n;
        if((best.accepts()||broad) && !(best.dy && screen_grid<true>(j)) &&
           !(best.dx && screen_grid<false>(j))){
            hint={};
            hint.translation=true;
            hint.valid=true;
            hint.model.p[0]=best.dx;
            hint.model.p[1]=best.dy;
            hint.ratio=float(best.sum)/(best.still+1);
            if(j.mode>=57 && !best.dy)s.periods(best.dx,hint.periods);
        }
        return 0;
    }
};
} // namespace zr::adaptive
