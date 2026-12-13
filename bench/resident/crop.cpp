// Recreate the scalar reference for a rectangular crop. Host-only, untimed.
#include "engine.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace zr;

int main(int argc,char** argv){
    if(argc!=7 && argc!=8) return 1;
    int x=atoi(argv[3]), y=atoi(argv[4]), w=atoi(argv[5]), h=atoi(argv[6]);
    if(w<1 || w>W || h<1 || h>H || x<0 || x>W-w || y<0 || y>H-h) return 2;
    FILE* f=fopen(argv[1],"rb");
    FILE* out=fopen(argv[2],"wb");
    FILE* plan=argc==8?fopen(argv[7],"w"):nullptr;
    if(!f || !out || (argc==8 && !plan)) return 3;
    if(plan) fputs("slot,x,y,dx,dy,cut\n",plan);
    State state{};
    std::vector<uint8_t> a(bytes),b(bytes),dst(bytes);
    if(fread(a.data(),1,bytes,f)!=bytes) return 4;
    for(int slot=0;slot<16;slot++){
        if(fseek(f,bytes,SEEK_CUR) || fread(b.data(),1,bytes,f)!=bytes) return 5;
        Job job{&state,a.data(),b.data(),dst.data(),slot,5,2,false};
        for(int i=0;i<qh;i++) prepare(job,i);
        for(int i=0;i<ny;i++) search(job,i);
        job.cut=is_cut(job);
        if(!job.cut) for(int i=0;i<ny;i++) refine(job,i);
        if(plan) for(int j=0;j<ny;j++) for(int i=0;i<nx;i++){
            Move m=job.cut?Move{}:state.fine[j][i];
            if(fprintf(plan,"%d,%d,%d,%d,%d,%d\n",slot,i,j,m.x,m.y,job.cut)<0) return 7;
        }
        for(int mode:{5,7}){
            job.mode=mode;
            for(int i=y/8;i<=(y+h-1)/8;i++) paint(job,i);
            for(int i=y;i<y+h;i++)
                if(fwrite(dst.data()+i*pitch+x*4,4,w,out)!=size_t(w)) return 6;
        }
        a.swap(b);
    }
    fclose(f);
    int rc=fclose(out);
    if(plan)rc|=fclose(plan);
    return rc!=0;
}
