// Run a simulated worker pool and check hashes against the unbanded scalar.
// Hash the intermediate data too, so address, search and warp failures
// can be distinguished without exporting a recording from the simulator.
// ZR_COMPARE_PIXELS writes just the generated images to private scratch
// after the timed region for a strict, pixel-by-pixel host comparison.
#include <stdio.h>
#include <stdlib.h>
#ifdef __hexagon__
#include "qurt.h"
#include "tf_pool.h"
#endif
#include "bands.h"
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
    return aligned_alloc(128,(size+127)&~127);
#endif
}

static unsigned long long stamp(){
#ifdef __hexagon__
    return qurt_get_core_pcycles();
#else
    return 0;
#endif
}

template<void (Work::*Op)(int)> static void task(void* p,int i,int){
    (static_cast<Work*>(p)->*Op)(i);
}
using Clock=unsigned long long;
using Task=void (*)(void*,int,int);
struct Pool{
#ifdef __hexagon__
    tf_pool pool{};
    int open(int n){return tf_pool_init(&pool,n,0,0);}
    int call(Task fn,void* arg,int n){
        int rc=tf_pool_run(&pool,fn,arg,n);
        if(rc)return rc;
        int ran=0;
        for(int k=0;k<pool.n;k++)ran+=pool.tasks_done[k];
        return ran==n?0:99;
    }
    ~Pool(){if(pool.n)tf_pool_destroy(&pool);}
#else
    int open(int){return 0;}
    int call(Task fn,void* arg,int n){
        for(int i=0;i<n;i++)fn(arg,i,0);
        return 0;
    }
#endif
};
static int probe(Pool& pool,Work& w,uint8_t* cache,int layout,int workers,FILE* out){
    auto& j=w.job;
    Clock t[5]{},copy=0,plan=0,paint=0;
    auto run=[&](Task fn,void* arg,int count){return pool.call(fn,arg,count);};
    int rc;
    t[0]=stamp();
    if((rc=run(task<&Work::prepare_row>,&w,eh)))return rc;
    w.prepared();
    if(w.kind==Pair::Maybe && (rc=run(task<&Work::compare>,&w,eh)))return rc;
    w.checked();
    t[1]=stamp();
    if(w.moving()&&(rc=run(task<&Work::search_row>,&w,ny)))return rc;
    w.searched();
    t[2]=stamp();
    if((rc=w.separate(run)))return rc;
    t[3]=stamp();
    const bool buffered=cache && (w.needs_plans()||(w.fitted()&&!j.cut));
    if(buffered){
        Bands b{w,cache,j,layout==2};
        rc=b.execute([&](Bands::Stage stage,Task fn,void* arg,int count){
            Clock start=stamp();
            int code=run(fn,arg,count);
            Clock spent=stamp()-start;
            if(stage==Bands::Draw)paint+=spent;
            else if(stage==Bands::Copy || stage==Bands::Shift)copy+=spent;
            else plan+=spent;
            return code;
        });
        if(rc)return rc;
    }else{
        if(w.moving()&&!j.cut&&(rc=run(task<&Work::refine>,&w,ny)))return rc;
        if((rc=w.refined(run)))return rc;
        if(w.needs_plans()){
#ifdef __hexagon__
            VoteBatch votes{w,0,ny,0};
            if((rc=run(VoteBatch::task<true>,&votes,ny+ny*split)))return rc;
            if((rc=run(VoteBatch::task<false>,&votes,ny+(ny+1)*split)))return rc;
#else
            w.plan_all();
#endif
        }
        auto at=stamp();plan=at-t[3];
        if((rc=run(task<&Work::render>,&w,draw_tasks)))return rc;
        paint=stamp()-at;
    }
    t[4]=stamp();
#ifdef __hexagon__
    printf("profile %d %d %d %d %d %llu %llu %llu %llu %llu %llu %llu\n",
           H,w.count+1,j.mode,workers,buffered?layout:0,t[1]-t[0],t[2]-t[1],t[3]-t[2],
           copy,plan,paint,t[4]-t[0]);
#else
    (void)workers;(void)copy;(void)plan;(void)paint;
#endif
    fprintf(out,"%d %d %d %d %d %d",j.mode,int(j.cut),int(w.camera.translation),
         int(w.camera.guide),int(w.projected),int(w.scroll.active));
    if(w.needs_plans())fprintf(out," %08x %08x %08x",hash(j.s->fine,sizeof(Field)),
        hash(w.plans->middle.adjusted,sizeof(Field)),hash(w.plans->middle.corner,sizeof(w.plans->middle.corner)));
#ifdef ZR_COMPARE_PIXELS
    fprintf(out," %d",w.camera.valid?int(w.camera.model.shape):-1);
    if(w.camera.valid)for(float p:w.camera.model.p)fprintf(out," %d",View::nearest(p*128));
    fprintf(out,"\n");
    for(int k=0;k<w.count;k++)
        if(fwrite(j.output(k),1,bytes,out)!=size_t(bytes))return 1;
#else
    for(int k=0;k<w.count;k++)fprintf(out," %08x",hash(j.output(k),bytes));
    fprintf(out,"\n");
#endif
    return 0;
}
// The shell selects exactly two frames. The scalar reference always
// uses the entire input, independently of the worker window settings.
static int number(const char* str,int max){
    if(!*str)return -1;
    int n=0;
    for(;*str;str++){
        if(*str<'0'||*str>'9')return -1;
        n=n*10+(*str-'0');
        if(n>max)return -1;
    }
    return n;
}
extern "C" int main(int argc,char** argv){
    if(argc<7)return 1;
    int gap=number(argv[3],4),workers=number(argv[4],4),layout=number(argv[5],2);
    if(gap<2 || workers<1 || layout<0)return 1;
    for(int i=6;i<argc;i++)if(number(argv[i],latest_mode)<55)return 1;
    auto s=static_cast<State*>(allocate(sizeof(State)));
    auto e=static_cast<Eighth*>(allocate(2*sizeof(Eighth)));
    auto a=static_cast<uint8_t*>(allocate(5*bytes+256));
    uint8_t* cache=nullptr;
#ifdef __hexagon__
    if(layout){
        cache=static_cast<uint8_t*>(allocate(Bands::storage));
        if(!cache)return 2;
    }
#endif
    if(!s || !e || !a)return 2;
    auto input=a+128;
    FILE* f=fopen(argv[1],"rb");
    if(!f || fread(input,1,2*bytes,f)!=2*bytes || fgetc(f)!=EOF || ferror(f))return 3;
    fclose(f);
    FILE* out=fopen(argv[2],"wb");
    if(!out)return 3;
    unsigned original=hash(input,2*bytes);
    Pool pool;
    int rc=pool.open(workers);
    if(rc){printf("pool init %d\n",rc);return 4;}
    auto plans=new Plans;
    // Give the scalar and vector targets different untouched bytes so
    // matching hashes cannot hide a common skipped write.
#ifdef __hexagon__
    constexpr int poison=0x5a;
#else
    constexpr int poison=0xbd;
#endif
    for(int i=6;i<argc;i++){
        int mode=number(argv[i],latest_mode);
        Job job{s,input,input+bytes,input+2*bytes,0,mode,2,false};
        Work w{job,e,gap-1,false,plans};
        memset(s,0,sizeof(*s));
        memset(a,0x45,128);
        memset(job.dest,poison,3*bytes+128);
        if((rc=probe(pool,w,cache,layout,workers,out))){
            printf("pool run %d\n",rc);return 5;
        }
        for(int k=0;k<128;k++)if(a[k]!=0x45)return 6;
        for(int k=(gap-1)*bytes;k<3*bytes+128;k++)if(job.dest[k]!=poison)return 6;
        if(hash(input,2*bytes)!=original)return 6;
    }
    const bool failed=ferror(out)!=0;
    if(fclose(out)||failed)return 7;
    delete plans;
    free(cache);free(s);free(a);free(e);
    return 0;
}
