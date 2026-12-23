// Isolate QuRT pool teardown from both the renderer and stroke pass.
#include "tf_common.h"
#include "tf_pool.h"
#include <cstdio>
void run(void* p,int i,int){static_cast<int*>(p)[i]=42+i;}
extern "C" int main(int,char**){
    tf_pool pool{};
    if(tf_pool_init(&pool,4,0,0))return 2;
    printf("control semaphores %p, %p\n",(void*)&pool.go[0],(void*)&pool.done);
    int values[4]={};
    for(int n=0;n<5;n++){
        int rc=tf_pool_run(&pool,run,values,4);
        if(rc)return 3;
        for(int i=0;i<4;i++)if(values[i]!=42+i)return 4;
    }
    tf_pool_destroy(&pool);
    puts("control pool destroyed");
    return 0;
}
