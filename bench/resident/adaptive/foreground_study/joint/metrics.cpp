// Joint SR + FG scorer. Receives oracle images and labels only after both
// generators have completed. Each frame uses its own supersampled HUD mask.
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;

struct Reader {
    std::ifstream file;
    int size;
    Reader(std::string path, int n):file(path,std::ios::binary),size(n){
        if(!file)throw std::runtime_error("missing "+path);
    }
    void read(int index,Bytes& data){
        data.resize(size);
        if(index<0 || !file.seekg(int64_t(index)*size) ||
           !file.read(reinterpret_cast<char*>(data.data()),size))
            throw std::runtime_error("invalid frame index or truncated stream");
    }
};

struct Image { Bytes truth,id,hud; };
struct Oracle {
    Reader truth,id,hud;
    Oracle(const std::string& dir,int n):truth(dir+"/truth.rgba",4*n),
        id(dir+"/id.bin",n),hud(dir+"/coverage.r8",n){}
    void read(int index,Image& data){
        truth.read(index,data.truth);
        id.read(index,data.id);
        hud.read(index,data.hud);
    }
};
struct Worker {
    Reader real,generated;
    Bytes a,b,out;
    Worker(const char* endpoints,const char* phases,int n):
        real(endpoints,4*n),generated(phases,4*n){}
    void read(int pair,int phase,int gap,int reverse){
        real.read(pair,a);
        if(phase){
            real.read(pair+1,b);
            int index=pair*(gap-1)+phase-1;
            if(reverse)index=(reverse-1)*(gap-1)-1-index;
            generated.read(index,out);
        }else out=a;
    }
};

struct Error {
    int absolute=0,squared=0,severe=0,residual=0;
    Error(const Worker& w,const Image& target,const Image& a,const Image& b,
          int p,int phase,int gap){
        int peak=0;
        for(int i=4*p;i<4*p+3;i++){
            int e=int(w.out[i])-target.truth[i];
            peak=std::max(peak,std::abs(e));
            absolute+=std::abs(e);
            squared+=e*e;
            if(phase){
                int left=int(w.a[i])-a.truth[i],right=int(w.b[i])-b.truth[i];
                residual+=std::abs(gap*e-(gap-phase)*left-phase*right);
            }
        }
        severe=peak>=64;
    }
};
struct Score {
    int n=0,changed=0,bad=0,fixed=0,added=0;
    int64_t abs0=0,abs1=0,sq0=0,sq1=0,res0=0,res1=0;
    int tile_n=0,tile_delta=0,x=-1,y=-1;
    double best=0,worst=0;
    void add(const Error& a,const Error& b,bool different){
        n++;changed+=different;bad+=a.severe;
        fixed+=a.severe && !b.severe;
        added+=b.severe && !a.severe;
        abs0+=a.absolute;abs1+=b.absolute;
        sq0+=a.squared;sq1+=b.squared;
        res0+=a.residual;res1+=b.residual;
        tile_n++;tile_delta+=b.absolute-a.absolute;
    }
    void tile(int left,int top){
        if(tile_n>=64){
            double d=double(tile_delta)/(3*tile_n);
            best=std::min(best,d);
            if(d>worst){worst=d;x=left;y=top;}
        }
        tile_n=tile_delta=0;
    }
};
bool occluding(const Image& i,int p){
    return i.hud[p] || i.id[p]==4 || i.id[p]==5;
}

enum Zone { All, Hud, Halo, Held, Actor, Wire, Exposed, Foliage, HudBoth, HudOne, HudNone, Vacated, Count };
const char* names[Count]={"all","hud","halo","held","actor","wire","exposed","foliage",
                         "hud_both","hud_one","hud_none","vacated_hud"};
void compare(int width,int height,const Image& target,const Image& a,const Image& b,
             const Worker& before,const Worker& after,int gap,int pair,int phase){
    std::array<Score,Count> scores{};
    Bytes halo(width*height);
    for(int y=0;y<height;y++)for(int x=0;x<width;x++)if(target.hud[y*width+x]){
        for(int k=std::max(y-1,0);k<std::min(y+2,height);k++)
            for(int j=std::max(x-1,0);j<std::min(x+2,width);j++)halo[k*width+j]=1;
    }
    for(int top=0;top<height;top+=32)for(int left=0;left<width;left+=32){
        for(int y=top;y<std::min(top+32,height);y++)for(int x=left;x<std::min(left+32,width);x++){
            int p=y*width+x;
            Error e0(before,target,a,b,p,phase,gap),e1(after,target,a,b,p,phase,gap);
            bool changed=false;
            for(int c=0;c<3;c++)changed|=before.out[4*p+c]!=after.out[4*p+c];
            auto record=[&](Zone z){scores[z].add(e0,e1,changed);};
            record(All);
            // Use the two real coverage planes only for generated
            // phases. A newly visible graphic may have no donor here.
            int endpoints=phase ? int(a.hud[p]!=0)+int(b.hud[p]!=0) : 0;
            if(target.hud[p]){
                record(Hud);
                if(phase)record(endpoints==2?HudBoth:endpoints?HudOne:HudNone);
                continue;
            }
            if(endpoints)record(Vacated);
            if(halo[p])record(Halo);
            switch(target.id[p]){
                case 2: record(Foliage);break;
                case 3: record(Wire);break;
                case 4: record(Actor);break;
                case 5: record(Held);break;
            }
            // A screen-location proxy only. No depth, flow or visibility oracle.
            if(phase && !occluding(target,p) && (occluding(a,p) || occluding(b,p)))record(Exposed);
        }
        for(auto& row:scores)row.tile(left,top);
    }
    for(int z=0;z<Count;z++){
        auto& r=scores[z];
        if(!r.n)continue;
        std::cout<<gap<<','<<pair<<','<<phase<<','<<names[z]<<','<<r.n<<','<<r.changed
                 <<','<<r.abs0<<','<<r.abs1<<','<<r.sq0<<','<<r.sq1<<','<<r.bad<<','
                 <<(r.bad-r.fixed+r.added)<<','<<r.fixed<<','<<r.added<<','<<r.res0<<','
                 <<r.res1<<','<<r.best<<','<<r.worst<<','<<r.x<<','<<r.y<<'\n';
    }
}
} // namespace

int main(int argc,char** argv){
    if(argc!=9)return 2;
    int reverse=std::stoi(argv[8]);
    if(reverse<0 || reverse==1 || reverse>128)return 2;
    int h=std::stoi(argv[1]),gap=std::stoi(argv[2]);
    if((h!=720 && h!=1080) || gap<2 || gap>4)return 2;
    int w=h*16/9,n=w*h;
    Oracle oracle(argv[3],n);
    Worker before(argv[4],argv[5],n),after(argv[6],argv[7],n);
    Image target,a,b;
    std::cout.precision(12);
    int pair,phase,index,left,right;
    while(std::cin>>pair>>phase>>index>>left>>right){
        if(phase<0 || phase>=gap || pair<0 || pair>128)return 2;
        before.read(pair,phase,gap,reverse);
        after.read(pair,phase,gap,reverse);
        oracle.read(index,target);
        if(phase){oracle.read(left,a);oracle.read(right,b);}
        compare(w,h,target,a,b,before,after,gap,pair,phase);
    }
    return std::cin.eof() && std::cout.flush()?0:3;
}
