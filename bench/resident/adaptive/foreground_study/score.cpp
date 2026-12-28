// Compare two arbitrary resident snapshots at one height and cadence.
// A new process per clip prevents any history from crossing a boundary.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using Image=std::vector<uint8_t>;
constexpr int H=RESIDENT_HEIGHT,W=H*16/9,pixels=W*H,bytes=4*pixels;
constexpr int nx=W/32,ny=(H+31)/32;

extern "C" {
    using Run=int(const uint8_t*,const uint8_t*,int,int,int,uint8_t*,uint8_t*,const char*,FILE*,uint8_t**);
    Run before,after;
}
struct Error {
    long long absolute=0,square=0;
    int severe=0;
    void add(int sum,int sq,bool bad){absolute+=sum;square+=sq;severe+=bad;}
};
struct Score {
    int n=0,changed=0,fixed=0,added=0;
    Error a,b;
    struct Tile {int delta=0,changed=0,fixed=0,added=0;};
    std::array<Tile,nx*ny> tile{};
    void pixel(int k,const uint8_t* base,const uint8_t* alt,const uint8_t* truth){
        int e=0,f=0,se=0,sf=0;
        bool bad=false,now=false,different=false;
        for(int i=0;i<3;i++){
            const int u=std::abs(base[i]-truth[i]),v=std::abs(alt[i]-truth[i]);
            bad|=u>=64;now|=v>=64;different|=base[i]!=alt[i];
            e+=u;f+=v;se+=u*u;sf+=v*v;
        }
        n++;changed+=different;fixed+=bad&&!now;added+=now&&!bad;
        a.add(e,se,bad);b.add(f,sf,now);
        auto& t=tile[k];
        t.delta+=f-e;t.changed+=different;t.fixed+=bad&&!now;t.added+=now&&!bad;
    }
    void write(const char* clip,int gap,int start,int phase,int old_flags,int new_flags,
               const char* arm,int zone,FILE* tiles)const{
        double best=0,worst=0;int x=-1,y=-1;
        for(int r=0;r<ny;r++)for(int i=0;i<nx;i++){
            // Zone rows show contributions to a tile, with a common
            // denominator across zones. Clip the last row to its real height.
            const auto& t=tile[r*nx+i];
            int size=32*std::min(32,H-32*r);
            double d=t.delta/double(3*size);
            if(tiles && zone<0 && t.changed)
                std::fprintf(tiles,"%s,%d,%d,%d,%d,%s,%d,%d,%d,%d,%d,%d,%d\n",clip,H,gap,start,
                    phase,arm,i*32,r*32,size,t.changed,t.delta,t.fixed,t.added);
            best=std::min(best,d);
            if(d>worst){worst=d;x=i*32;y=r*32;}
        }
        std::printf("%s,%d,%d,%d,%d,%d,%d,%s,%d,%d,%d,%lld,%lld,%lld,%lld,%d,%d,%d,%d,%.6f,%.6f,%d,%d\n",
                    clip,H,gap,start,phase,old_flags,new_flags,arm,zone,n,changed,
                    a.absolute,b.absolute,a.square,b.square,a.severe,b.severe,
                    fixed,added,best,worst,x,y);
    }
};
static bool read(FILE* f,Image& data){return std::fread(data.data(),1,data.size(),f)==data.size();}

int main(int argc,char** argv){
    if(argc!=9 && argc!=10)return 2;
    bool old=argc==10 && !std::strcmp(argv[9],"reference");
    bool now=argc==10 && !std::strcmp(argv[9],"candidate");
    bool layers=argc==10 && !std::strcmp(argv[9],"layers");
    bool strokes=argc==10 && !std::strcmp(argv[9],"strokes");
    if(argc==10 && !old && !now && !layers && !strokes)return 2;
    const int frames=std::atoi(argv[2]),gap=std::atoi(argv[3]),mode=std::atoi(argv[4]);
    if(gap<2 || gap>4 || frames<=gap)return 2;
    FILE *in=std::fopen(argv[5],"rb"),*ids=nullptr;
    if(std::strcmp(argv[6],"-") && !(ids=std::fopen(argv[6],"rb")))return 3;
    FILE *trace=nullptr,*tiles=nullptr;
    if(std::strcmp(argv[7],"-") && !(trace=std::fopen(argv[7],"a")))return 3;
    if(std::strcmp(argv[8],"-") && !(tiles=std::fopen(argv[8],"a")))return 3;
    const int count=gap-1;
    Image a(bytes),b(bytes),target(count*bytes),stock(target.size()),proposal(target.size());
    Image off(target.size()),zone(pixels);
    Image variants[4];
    uint8_t* stages[4]{};
    if(old || now || layers || strokes){
        if(mode!=70)return 2;
        for(int i=0;i<4;i++){
            variants[i].resize(target.size());
            stages[i]=variants[i].data();
        }
    }
    if(!in || !read(in,a))return 3;
    for(int start=0;start+gap<frames;start+=gap){
        if(!read(in,target) || !read(in,b))return 3;
        int old_flags=before(a.data(),b.data(),start/gap,count,mode,stock.data(),off.data(),argv[1],trace,old?stages:nullptr);
        int new_flags=after(a.data(),b.data(),start/gap,count,mode,proposal.data(),nullptr,argv[1],trace,(now || layers || strokes)?stages:nullptr);
        if(old_flags<0 || new_flags<0)return 4;
        if(layers && (count==1?variants[2]!=stock:(proposal!=stock || (new_flags&768))))return 7;
        if(strokes && variants[0]!=stock)return 7;
        const auto& disabled=(old_flags&1)?off:stock;
        for(int step=1;step<gap;step++){
            if(ids && (std::fseek(ids,long(start+step)*pixels,SEEK_SET) || !read(ids,zone)))return 3;
            auto compare=[&](const char* arm,const Image& base,const Image& changed){
                Score scores[9]{};
                for(int k=0;k<pixels;k++){
                    const int loc=(step-1)*bytes+4*k;
                    const int tile=(k/W/32)*nx+k%W/32;
                    auto add=[&](int c){
                        scores[c].pixel(tile,base.data()+loc,changed.data()+loc,target.data()+loc);
                    };
                    add(0);
                    if(ids){
                        if(zone[k]>7)return false;
                        add(1+zone[k]);
                    }
                }
                for(int i=0;i<9;i++)if(scores[i].n)
                    scores[i].write(argv[1],gap,start,step,old_flags,new_flags,arm,i-1,tiles);
                return true;
            };
            if(!compare("candidate",stock,proposal))return 5;
            if(layers && count==1 &&
               (!compare("scroll_only",stock,variants[0]) || !compare("veto_only",stock,variants[1])))return 5;
            if((old && (old_flags&64)) || (now && (new_flags&64))){
                if(!compare(old?"reference_ordinary_vote":"candidate_ordinary_vote",
                            old?stock:proposal,variants[0]))return 5;
            }
            if((old && (old_flags&1)) || (now && (new_flags&1))){
                const auto& baseline=old?stock:proposal;
                if(((old?old_flags:new_flags)&128) &&
                   !compare(old?"reference_no_exposure":"candidate_no_exposure",baseline,variants[3]))return 5;
                if(!compare(old?"reference_no_repaint":"candidate_no_repaint",baseline,variants[0]) ||
                   !compare(old?"reference_no_projection_mask":"candidate_no_projection_mask",baseline,variants[1]) ||
                   !compare(old?"reference_stationary_repaint":"candidate_stationary_repaint",baseline,variants[2]))return 5;
            }
            if((old_flags|new_flags)&1){
                if(!compare("disabled",stock,disabled) || !compare("vs_disabled",disabled,proposal))return 5;
            }
        }
        a.swap(b);
    }
    std::fclose(in);
    if(ids)std::fclose(ids);
    if(trace && (std::ferror(trace) || std::fclose(trace)))return 6;
    if(tiles && (std::ferror(tiles) || std::fclose(tiles)))return 6;
    if(std::fflush(stdout) || std::ferror(stdout))return 6;
}
