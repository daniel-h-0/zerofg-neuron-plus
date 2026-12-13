// Translate a whole pair through one 32-pixel motion period. Score the
// same content at every step. The estimator never sees the withheld image.
#include "../bench/resident/adaptive/pipeline.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using namespace zr;
using Image = std::vector<uint8_t>;
constexpr int period = 32, inset = 2*period;
constexpr int area = (W-2*inset)*(H-2*inset);

// Three speeds and a stationary window. Coordinates are integer pixels.
// The window spacings deliberately have no shared factor with the grid.
Image city(int t) {
    Image image(bytes,255);
    const int roof=H/5, road=H*4/5;
    for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
        auto* p=image.data()+y*pitch+4*x;
        auto paint=[&](int r,int g,int b){p[0]=r; p[1]=g; p[2]=b;};
        paint(204,128,115);
        int far=x+3*t;
        if (y>roof-95+41*((far/97)%5)) {
            paint(68,63,91);
            if (far%17<7 && y%23<9) paint(226,193,121);
        }
        int near=x+11*t, bay=near/139;
        if (y>roof+43*((bay*5)%7) && near%139<121) {
            paint(29,40,63);
            if (near%139<5) paint(13,27,45);
            if (near%139>10 && near%139<115 && (near%139-11)%27<16 && y%35<19) {
                if ((bay+y/35)%4) paint(237,190,107);
                else paint(94,126,139);
            }
        }
        if (y>=road) paint(90,96,105);
        int rail=x+27*t;
        if (rail%151<18 || (rail+y)%151<12 || (y>=road-18 && y<road)) paint(14,21,35);
        if (x%421<7) paint(50,67,73);
    }
    return image;
}

Image read_rgba(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    Image result(bytes);
    if (!stream.read(reinterpret_cast<char*>(result.data()), bytes) || stream.peek()!=EOF)
        throw std::runtime_error("expected exactly one packed RGBA8 frame per file");
    for (int k=3; k<bytes; k+=4)
        if (result[k]!=255) throw std::runtime_error("alpha must be 255");
    return result;
}

void translate(const Image& src, Image& dst, int dx, int dy) {
    for (int y=0; y<H; ++y) {
        auto* from = src.data()+std::max(0,y-dy)*pitch;
        auto* row = dst.data()+y*pitch;
        for (int x=0; x<dx; ++x) std::memcpy(row+4*x,from,4);
        std::memcpy(row+4*dx,from,pitch-4*dx);
    }
}

struct Pair {
    Image a=Image(bytes), b=Image(bytes), out=Image(bytes);
    std::unique_ptr<State> state=std::make_unique<State>();
    std::unique_ptr<adaptive::Eighth[]> levels=std::make_unique<adaptive::Eighth[]>(2);

    void generate(int mode) {
        if (!mode) {
            for (int i=0; i<bytes; ++i) out[i]=(a[i]+b[i]+1)/2;
            return;
        }
        Job job{state.get(),a.data(),b.data(),out.data(),0,mode,2,false};
        adaptive::Work work{job,levels.get(),1};
        work.run();
    }
};

struct Bin {
    double squared=0, absolute=0;
    int n=0;
    void push(double v) {
        squared+=v*v;
        absolute+=std::abs(v);
        ++n;
    }
};

struct Summary {
    Bin steps[period]{};
    double mae=0,severe=0;

    void print(int mode) const {
        int n=0;
        double sum=0;
        for (auto& q:steps) {
            n+=q.n;
            sum+=q.squared;
        }
        std::fprintf(stderr,"%dp mode %d  MAE %.4f  severe %.3f%%  mean squared jump %.3f",
                     H,mode,mae/(2*period),severe/(2*period),sum/n);
        for (int k:{0,period/2}) {
            auto& q=steps[k];
            std::fprintf(stderr,"  phase %d ",k);
            if (sum<=q.squared) std::fprintf(stderr,"n/a");
            else std::fprintf(stderr,"%.3fx",(q.squared/q.n)/((sum-q.squared)/(n-q.n)));
        }
        std::fputc('\n',stderr);
    }
};

void score(Summary& summary,int mode, bool vertical, int offset, const Image& prediction,
           const Image& reference, std::vector<double>& error) {
    int dx=vertical?0:offset, dy=vertical?offset:0;
    long long full=0, sum=0;
    int severe=0;
    for (int i=0; i<W*H; ++i) {
        auto diff=[&](int c){return prediction[4*i+c]-reference[4*i+c];};
        int r=diff(0), g=diff(1), b=diff(2);
        error[i]=0.2126*r+0.7152*g+0.0722*b;
        int total=std::abs(r)+std::abs(g)+std::abs(b);
        full+=total;
        int x=i%W-dx, y=i/W-dy;
        if (x>=inset && x<W-inset && y>=inset && y<H-inset) {
            sum+=total;
            severe+=std::max({std::abs(r),std::abs(g),std::abs(b)})>=64;
        }
    }
    Bin bins[period]{};
    double e=0, hf=0;
    for (int y=inset+dy; y<H-inset+dy; ++y) {
        for (int x=inset+dx; x<W-inset+dx; ++x) {
            int i=y*W+x;
            double v=error[i];
            // A boundary at x=32 lies between x=31 and x=32. Assign
            // the jump to its ending coordinate. Do likewise for rows.
            bins[(vertical?y:x)%period].push(v-error[i-(vertical?W:1)]);
            double h=v-0.25*(error[i-1]+error[i+1]+error[i-W]+error[i+W]);
            e+=v*v;
            hf+=h*h;
        }
    }
    summary.mae+=sum/(3.*area);
    summary.severe+=100.*severe/area;
    for (int i=0; i<period; ++i) {
        auto& q=bins[i];
        summary.steps[i].squared+=q.squared;
        summary.steps[i].n+=q.n;
        std::printf("%d,%d,%c,%d,%d,%d,%.12g,%.12g,%lld,%.9f,%.9f,%.9f\n",
                    H,mode,vertical?'y':'x',offset,i,q.n,q.squared,q.absolute,
                    full,sum/(3.*area),100.*severe/area,e>0?hf/e:0.);
    }
}
} // namespace

int main(int argc,char** argv) try {
    bool demo=argc>=2 && !std::strcmp(argv[1],"--city");
    int first=demo?2:4;
    if (argc<=first) throw std::runtime_error("usage: phase {--city | a.rgba b.rgba midpoint.rgba} MODE [MODE ...]");
    std::vector<int> modes;
    for (int i=first; i<argc; ++i) {
        const char* p=argv[i];
        int m=0;
        if (!*p) throw std::runtime_error("empty mode");
        for (; *p; ++p) {
            if (*p<'0' || *p>'9') throw std::runtime_error("integer mode required");
            m=m*10+(*p-'0');
            if (m>latest_mode) throw std::runtime_error("unknown mode");
        }
        if (m && m<24) throw std::runtime_error("use mode 0 or a supported adaptive mode");
        if (std::find(modes.begin(),modes.end(),m)!=modes.end())
            throw std::runtime_error("duplicate mode");
        modes.push_back(m);
    }
    auto a=demo?city(0):read_rgba(argv[1]);
    auto b=demo?city(2):read_rgba(argv[2]);
    auto truth=demo?city(1):read_rgba(argv[3]);
    std::vector<Summary> stats(latest_mode+1);
    auto pair=std::make_unique<Pair>();
    Image ref(bytes);
    std::vector<double> error(W*H);
    std::puts("height,mode,axis,offset,phase,n,squared,absolute,full_rgb_sum,mae,severe_pct,spk");
    for (int axis=0; axis<2; ++axis) {
        for (int k=0; k<period; ++k) {
            int dx=axis?0:k, dy=axis?k:0;
            translate(a,pair->a,dx,dy);
            translate(b,pair->b,dx,dy);
            translate(truth,ref,dx,dy);
            for (int m:modes) {
                pair->generate(m);
                score(stats[m],m,axis,k,pair->out,ref,error);
            }
        }
    }
    for (int m:modes) stats[m].print(m);
    return std::fflush(stdout) || std::ferror(stdout);
} catch (const std::exception& e) {
    std::fprintf(stderr,"phase: %s\n",e.what());
    return 1;
}
