// Exercise empty, sparse, saturated and moving candidate sets on both ISAs.
#define main baseline_main
#include "../../bench.cpp"
#undef main
#include "select.h"
#ifdef __hexagon__
#include "tf_common.h"
#include "tf_pool.h"
#endif
struct Task {
    sparse::Storage* state;
    zr::Grid* g;
    uint8_t *a,*b,*m;
    bool chain;
    static void work(void* raw,int i,int){
        auto& t=*static_cast<Task*>(raw);
        sparse::zone(*t.state,t.g,i,t.chain,t.a,t.b,t.m);
    }
};
extern "C" int main(int argc,char** argv){
    if(argc!=2)return 2;
    FILE* f=fopen(argv[1],"wb");
    if(!f)return 3;
    auto* s=new(reserve(sizeof(sparse::Storage))) sparse::Storage{};
    auto* g=new(reserve(2*sizeof(zr::Grid))) zr::Grid[2]{};
    auto* a=(uint8_t*)reserve(bytes);
    auto* b=(uint8_t*)reserve(bytes);
    auto* m=(uint8_t*)reserve(bytes);
#if defined(ZFG_DETAIL) || defined(ZFG_POOL_MATCHED)
    // Full-height positive control. Column 1 of each 512 px group has
    // constant ink and should stay unpainted with the detail check.
    for(int y=0;y<3;y++)for(int x=0;x<width;x++){
        int i=4*(y*width+x);
        int offset=x%128-60;
        bool mark=offset>=0 && offset%8==0 && offset/8<2+y%3;
        for(int c=0;c<3;c++){
            a[i+c]=mark?255:0;
            b[i+c]=mark?(x/128%4==1 || offset>=8?255:249):0;
            if(y==1 && a[i+c]!=b[i+c]){
                a[i+c]=249;
                b[i+c]=255;
            }
            m[i+c]=0;
        }
        a[i+3]=b[i+3]=m[i+3]=255;
    }
    uint8_t* planes[]={a,b,m};
    for(int y=3;y<height;y+=3)for(auto* p:planes)
        memcpy(p+4*width*y,p,4*width*3);
#ifdef ZFG_DETAIL
    int test[sparse::rows]={130,130,131,131,132,132};
    if(!sparse::plausible(test,3) || sparse::plausible(test,1) ||
       sparse::plausible(test,5))return 10;
    int drift[sparse::rows]={258,258,387,387,516,516};
    if(sparse::plausible(drift,9))return 14;
    const int invalid[]={16,128,128*129};
    for(int reject:invalid){
        test[15]=reject;
        if(sparse::plausible(test,3))return 11;
    }
#endif
    constexpr int passes=18;
#else
    auto* state=new(reserve(sizeof(State))) State;
    fill(a,b,m,*state);free(state);
    constexpr int passes=12;
    // Fixed white columns across block edges, and a dark stripe in every row.
    for(int y=0;y<height;y++)for(int x=0;x<width;x+=128){
        for(int k=0;k<7;k++){
            int px=(x+k-3+width)%width;
            a[4*(y*width+px)+1]=b[4*(y*width+px)+1]=k==3?255:0;
            m[4*(y*width+px)+1]=k==3?0:255;
        }
    }
#endif
#ifdef __hexagon__
    tf_pool pool{};
    if(tf_pool_init(&pool,4,0,0))return 4;
#endif
    for(int i=0;i<passes;i++){
        if(i==1 || i==5 || i==9 || i==10 || i==12){
            for(int j=0;j<2;j++)for(int y=0;y<zr::qh;y++){
                auto* row=g[j].y[y]+zr::edge;
                for(int x=0;x<zr::qw;x++){
                    unsigned seed=unsigned(x*827+y*211)*2654435761u;
                    row[x]=i==9?uint8_t((seed>>24)+(j?(seed>>17)%31:0)):128;
                    if(i==1 && (x==32 || x==98 || x==403) && (y==8 || y==266))row[x]=200;
                    if(i==5 && (x%128==3 || x%128==71) && y%32==2)row[x]=220;
                    if(i==10 && (x%128==71 || x%128==49) && y%32==2)row[x]=210;
#if defined(ZFG_DETAIL) || defined(ZFG_POOL_MATCHED)
                    if(i!=9 && row[x]!=128)row[x]=240;
                    if(i==12 && y%32==10 && y<224 && x==3)row[x]=236;
                    if(i==12 && y%32==10 && y<224 && x==71)row[x]=188;
#endif
                }
                memset(row-zr::edge,row[0],zr::edge);
                memset(row+zr::qw,row[zr::qw-1],zr::stride-zr::edge-zr::qw);
            }
        }
        Task task{s,g,a,b,m,i>0};
        auto start=ticks();
#ifdef __hexagon__
        if(tf_pool_run(&pool,Task::work,&task,sparse::tasks))return 5;
#else
        for(int j=sparse::tasks-1;j>=0;j--) Task::work(&task,j,0);
#endif
        auto elapsed=ticks()-start;
        int count=0;
        for(auto& q:s->zones)for(int tag:q.tag)count+=tag>=0;
        if((i==0 && count) || (i==4 && count!=6) || (i==8 && count!=72))return 9;
#if defined(ZFG_DETAIL) || defined(ZFG_POOL_MATCHED)
#ifdef ZFG_DETAIL
        constexpr bool skipConstant=true;
#else
        constexpr bool skipConstant=false;
#endif
        if(m[4*(20*width+188)+1]!=(!skipConstant && i>=4?255:0) ||
           m[4*(20*width+444)+1]!=(i>=4?252:0) ||
           m[4*(4*width+60)+1]!=(i>=8?252:0))return 12;
        if(i>=12 && (count!=14 || m[4*(36*width+60)+1]!=(i>=15?252:0)))return 13;
#endif
#ifdef __hexagon__
        printf("sparse pass=%d tiles=%d cycles=%llu\n",i,count,elapsed);
#else
        printf("scalar pass=%d tiles=%d ns=%llu\n",i,count,elapsed);
#endif
        if(i==0 || i==4 || i==8 || i==11 || i==17){
#ifdef __hexagon__
            if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 6;
#endif
            if(!signature(f,m,bytes) || !signature(f,s->zones,sizeof(s->zones)))return 7;
#ifdef __hexagon__
            qurt_hvx_unlock();
#endif
        }
    }
#ifdef __hexagon__
    tf_pool_destroy(&pool);
#endif
    free(a);free(b);free(m);free(s);free(g);
    return fclose(f);
}
