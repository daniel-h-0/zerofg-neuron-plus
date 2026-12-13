// Hash the intermediate data too, so address, search and warp failures
// can be distinguished without exporting a recording from the simulator.
#include <stdio.h>
#include <stdlib.h>
#ifdef __hexagon__
#include "qurt.h"
#endif
#include "pipeline.h"
using namespace zr;
using namespace zr::adaptive;
static unsigned hash(const void* data,int n){
    const uint8_t* p=(const uint8_t*)data;
    unsigned v=1;
    for(int k=0;k<n;k+=4){
        uint32_t word;
        memcpy(&word,p+k,4);
        v=(v^word)*16777619u;
    }
    return v;
}
static void* allocate(int size){
#ifdef __hexagon__
    return memalign(128,size);
#else
    return aligned_alloc(128,size);
#endif
}
// Exercise raster ties, repeated layers, the extrema of motion encoding,
// uncorrelated outliers and clipped windows on all four sides.
static bool agreement(State& s,Plans& p){
    unsigned seed=1;
    for(int trial=0;trial<32;trial++){
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            seed=seed*1664525+1013904223;
            Move v{int(seed%399)-199,int((seed>>9)%143)-71,x+nx*y};
            int g=trial<16?trial%4:4;
            if(g==4){
                // Frequent ties and winners that stop and resume across groups of four.
                int k=(seed>>8)%(trial-13);
                v={k%4,k/4,x+nx*y};
            }
            if(g==0)v={-199,71,x+nx*y};
            if(g==1 || (g==2 && (seed>>28)<12)){
                v.x=(x+y)%2 ? -199 : 199;
                v.y=(x+y)%2 ? -71 : 71;
            }
            if(g==3 && x%5!=y%5)v.x=v.y=0;
            s.fine[y][x]=v;
        }
        for(int y=0;y<ny;y++){
            int mode=trial%3==0 ? 27:trial%3==1 ? 29:31;
            p.collect(s.fine,y,mode);
            for(int x=0;x<nx;x++){
                auto r=choose(s.fine,x,y,mode),q=p.p[y][x];
                if(distance(r.main,q.main) || distance(r.second,q.second) ||
                   r.main.cost!=q.main.cost || r.second.cost!=q.second.cost ||
                   r.dual!=q.dual || r.layers!=q.layers)return false;
            }
        }
    }
    return true;
}
// Isolate the column scan from the ordinary four-row edge detector.
// Exercise both clipped band heights, both ends of the bit order, and
// every possible location of a single pixel that invalidates a match.
static bool rule_check(uint8_t* a,uint8_t* b){
    Job j{nullptr,a,b,nullptr,0,40,2,false};
    for(int rows:{16,24,32}){
        int y0=3,y1=y0+rows,x=W-32;
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(a+start,20,128);memset(b+start,220,128);
        }
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(a+start,120,128);memset(b+start,120,128);
            if(stationary_column(j,x,y0,y1)!=(y+1<y1))return false;
            for(int c=0;c<32;c++){
                int at=start+4*c+c%4;
                b[at]++;
                if(stationary_column(j,x,y0,y1))return false;
                b[at]--;
            }
            memset(a+start,20,128);memset(b+start,220,128);
        }
        // No change below a shared row, and no contrast on one side.
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(b+start,20,128);
        }
        if(stationary_column(j,x,y0,y1))return false;
        int tail=(y1-1)*pitch+4*(x+15);
        memset(b+tail,220,4);
        if(stationary_column(j,x,y0,y1))return false;
        memset(a+tail,120,4);
        if(!stationary_column(j,x,y0,y1))return false;
    }
    return true;
}
#ifdef __hexagon__
// Check every possible number of distinct motions on both sides of
// the four-candidate reduction boundary, including non-adjacent ties.
template<int N>
static bool choice_check(const Job& j){
    const Move moves[8]={{},{-199,71,1},{199,-71,2},{0,1,3},{-1,-1,4},
                         {31,-9,5},{0,-7,6},{8,0,7}};
    for(int n=1;n<=N;n++)for(int k=0;k<=N;k++){
        int x=k%3==0?-16:k%3==1?W-16:W/2;
        int y=n%3==0?-16:n%3==1?32*ny-16:H/2;
        Move seq[N];
        for(int i=0;i<N;i++){
            seq[i]=moves[((i+k)%n+(k%2))%8];
            seq[i].cost=900-i;
        }
        auto all=middle_best<N,false,true>(j,x,y,seq,{0,0,0x7fffffff});
        auto few=screen_choice(j,x,y,seq);
        if(all.cost!=few.cost || distance(all,few))return false;
    }
    return true;
}
// Compare pruning to the full vector search on the same input. Include
// clamped footprints, a duplicate, a forced tie, and an empty second pass.
static bool step_check(const Job& j){
    unsigned seed=123;
    auto next=[&](){return seed=1664525*seed+1013904223;};
    for(int i=0;i<64;i++){
        int x=i<4?(i&1)*(W-32):int(next()%nx)*32;
        int y=i<4?(i/2)*(ny-1)*32:int(next()%ny)*32;
        Move trial[8]={};
        for(int k=1;k<7;k++)trial[k]={int(next()%399)-199,int(next()%143)-71,0};
        trial[1]={-199,71,0};
        trial[2]={199,-71,0};
        trial[7]=trial[1];
        Move start{1,-2,0x7fffffff};
        auto full=[&](Move v){return middle_best<8,false,true>(j,x,y,trial,v);};
        int floor=full(start).cost;
        int bounds[]={0,floor/2,floor,floor+1,floor*2,0x7fffffff};
        for(int cost:bounds){
            start.cost=cost;
            auto a=full(start),b=screen_step(j,x,y,trial,start);
            if(a.cost!=b.cost || distance(a,b))return false;
        }
    }
    return true;
}
#endif

extern "C" int main(int argc,char** argv) {
    if(argc!=3)return 1;
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 2;
    alignas(128) uint8_t l[128],r[128],result[128];
    for(int mode=44;mode<=45;mode++){
        alignas(128) int base[32],rival[32],active[32],gate[32];
        for(int i=0;i<32;i++){
            base[i]=(i&1)?(1<<(i/4)):0;
            rival[i]=(i&2)?(1020-i):0;
            active[i]=(i&4)?0:-1;
        }
        V v=corner_gate(mode,*reinterpret_cast<V*>(base),*reinterpret_cast<V*>(rival));
        *reinterpret_cast<V*>(gate)=Q6_V_vand_VV(*reinterpret_cast<V*>(active),v);
        for(int i=0;i<32;i++){
            bool use=active[i] && (base[i] || (mode>=45 && !rival[i]));
            if((gate[i]>0)!=use)return 9;
        }
    }
    for(int i=0;i<65536;i+=128){
        for(int x=0;x<128;x++){l[x]=(i+x)>>8;r[x]=(i+x)&255;}
        // Every channel combination, every weight, both
        // values of the exact-match gate. Signed data would fail
        // this test at either byte endpoint.
        V a=load(l),b=load(r);
        for(int weight=0;weight<=64;weight++){
            V weights=Q6_V_vsplat_R(weight*0x01010101);
            for(int cost=0;cost<=1;cost++){
                *reinterpret_cast<V*>(result)=mix_corner(a,b,weights,Q6_V_vsplat_R(cost));
                for(int x=0;x<128;x++){
                    int expected=cost?((64-weight)*l[x]+weight*r[x]+32)/64:l[x];
                    if(result[x]!=expected)return 6;
                }
            }
        }
        for(int part=4;part<=5;part++){
            *reinterpret_cast<V*>(result)=lerp(load(l),load(r),part);
            for(int x=0;x<128;x++)if(result[x]!=(l[x]*(6-part)+r[x]*(part-3)+1)/3){
                printf("third %d mismatch %d %d got %d\n",part,l[x],r[x],result[x]);
                return 4;
            }
        }
    }
#endif
    auto s=static_cast<State*>(allocate(sizeof(State)));
    auto e=static_cast<Eighth*>(allocate(2*sizeof(Eighth)));
    auto a=static_cast<uint8_t*>(allocate(5*bytes));
    if(!a || !rule_check(a,a+4*bytes))return 7;
    FILE* f=fopen(argv[1],"rb");
    FILE* out=fopen(argv[2],"wb");
    if(!s || !e || !a || !f || !out || fread(a,1,5*bytes,f)!=5*bytes)return 3;
    memset(s,0,sizeof(State));
    Job job{s,a,a+4*bytes,a+bytes,0,10,2,false};
#ifdef __hexagon__
    if(!choice_check<5>(job) || !choice_check<8>(job)){
        printf("masked choice mismatch\n");return 10;
    }
    if(!step_check(job)){printf("masked step mismatch\n");return 8;}
#endif
    Work w{job,e,3};
    Plans* plans=new Plans;
    if(!agreement(*s,*plans)){printf("motion vote mismatch\n");return 5;}
    w.plans=plans;
    for(int j=0;j<eh;j++)w.prepare_row(j);
    for(int j=0;j<ny;j++)w.search_row(j);
    fprintf(out,"%08x %08x %08x\n",hash(s->g,sizeof(s->g)),hash(e,sizeof(Eighth)*2),
            hash(s->coarse,sizeof(Field)));
    for(int mode=10;mode<=latest_mode;mode++){
        job.mode=mode;
        w.prepared();
        if(w.kind==Pair::Maybe)for(int j=0;j<eh;j++)w.compare(j);
        w.checked();
        if(mode==19 || mode>=27){
            if(w.moving())for(int j=0;j<ny;j++)w.search_row(j);
            fprintf(out,"wide %08x\n",hash(s->coarse,sizeof(Field)));
        }
        w.count=mode==10||mode==13?1:3;
        if(mode==15 || mode==19 || mode==22 || mode==25)w.count=2;
        if(mode==26 || mode==29)w.count=1;
        if(mode==30)w.count=2;
        if(mode==33)w.count=1;
        if(mode==34)w.count=2;
        w.searched();
        w.separate_serial();
        if(w.moving())for(int j=0;j<ny;j++)w.refine(j);
        w.refined();
        if(w.needs_plans()){
#ifdef __hexagon__
            // Compare the worker's two barriers in reverse task order
            // against the host's serial motion, vote and corner passes.
            if(retained_mode(mode)){
                VoteBatch votes{w,0,ny,0};
                for(int i=ny+ny*split;i-->0;)VoteBatch::task<true>(&votes,i,0);
                for(int i=ny+(ny+1)*split;i-->0;)VoteBatch::task<false>(&votes,i,0);
            }else
#endif
            w.plan_all();
        }
        if(mode>=43)
            fprintf(out,"planes %d %d %d %d %d %d\n",int(w.sheets.active),w.sheets.front.x,
                    w.sheets.front.y,w.sheets.back.x,w.sheets.back.y,int(job.cut));
        fprintf(out,"%d %08x",mode,hash(s->fine,sizeof(Field)));
        if(w.needs_plans() && recenter(mode))
            fprintf(out," %08x",hash(plans->middle.adjusted,sizeof(Field)));
        if(w.needs_plans() && staggered(mode))
            fprintf(out," %08x",hash(plans->middle.corner,sizeof(plans->middle.corner)));
        for(int j=0;j<draw_tasks;j++)w.render(j);
        for(int k=0;k<w.count;k++)fprintf(out," %08x",hash(job.dest+k*bytes,bytes));
        fprintf(out,"\n");
    }
    fclose(out);
    fclose(f);
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    delete plans;
    free(s);free(a);free(e);
    return 0;
}
