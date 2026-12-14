// Host-side diagnostic for profile.sh. Keep strict equality, but show
// the scale and position of any simulated worker differences.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int h=RESIDENT_HEIGHT,w=h*16/9;
static_assert(h==720 || h==1080);
struct Errors {
    int changed=0,large=0,alpha=0,peak=0,x=-1,y=-1;
    long long sum=0;
    void add(int col,int row,const unsigned char* a,const unsigned char* b){
        int e=0;
        for(int c=0;c<3;c++){
            int d=std::abs(a[c]-b[c]);
            sum+=d;
            e=std::max(e,d);
        }
        changed+=e!=0;
        large+=e>=16;
        alpha+=a[3]!=b[3];
        if(e>peak){peak=e;x=col;y=row;}
    }
};

bool header(std::FILE* f,const char* mode,char (&line)[512]){
    if(!std::fgets(line,sizeof(line),f))return false;
    auto n=std::strlen(line),k=std::strlen(mode);
    if(n<=k+1 || line[n-1]!='\n' || line[k]!=' ' || std::strncmp(mode,line,k))return false;
    line[n-1]='\0';
    return true;
}

int compare(std::FILE* a,std::FILE* b,int gap,int count,char** modes){
    bool mismatch=false;
    for(int i=0;i<count;i++){
        char left[512],right[512];
        const char* mode=modes[i];
        if(!header(a,mode,left) || !header(b,mode,right))return 3;
        std::printf("scalar %s\nworker %s\n",left,right);
        mismatch|=std::strcmp(left,right)!=0;
        for(int slot=1;slot<gap;slot++){
            Errors e;
            for(int y=0;y<h;y++){
                std::array<unsigned char,w*4> x,z;
                if(std::fread(x.data(),1,x.size(),a)!=x.size() ||
                   std::fread(z.data(),1,z.size(),b)!=z.size())return 3;
                for(int k=0;k<w;k++)e.add(k,y,x.data()+4*k,z.data()+4*k);
            }
            std::printf("pixels mode=%s phase=%d/%d rgb_changed=%d rgb_peak=%d x=%d y=%d "
                        "rgb_mean=%.9f rgb_ge16=%d alpha_changed=%d\n",
                        mode,slot,gap,e.changed,e.peak,e.x,e.y,e.sum/(3.*w*h),e.large,e.alpha);
            mismatch|=e.changed!=0 || e.alpha!=0;
        }
    }
    if(std::fgetc(a)!=EOF || std::fgetc(b)!=EOF || std::ferror(a) || std::ferror(b))return 3;
    return mismatch?1:0;
}
}
int main(int argc,char** argv){
    if(argc<5 || std::strlen(argv[3])!=1 || argv[3][0]<'2' || argv[3][0]>'4')return 2;
    auto a=std::fopen(argv[1],"rb");
    auto b=std::fopen(argv[2],"rb");
    int rc=a && b?compare(a,b,argv[3][0]-'0',argc-4,argv+4):3;
    if(a && std::fclose(a))rc=3;
    if(b && std::fclose(b))rc=3;
    if(rc==3)std::fprintf(stderr,"missing or malformed comparison data\n");
    if(rc==1)std::fprintf(stderr,"worker state or pixels differ from scalar\n");
    if(!rc)std::puts("Worker and scalar state signatures and pixels match");
    return std::fflush(stdout) || std::ferror(stdout)?3:rc;
}
