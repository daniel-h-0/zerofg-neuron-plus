// Spatial error by distance to the display boundary. Include losses in the
// small corner blocks even when the complete frame is better.
#include <algorithm>
#include <cstdint>
#include <cstdlib>

extern "C" void regions(int w, int h, const uint8_t* control, const uint8_t* trial,
                        const uint8_t* truth, uint64_t* out) {
    for (int y0=0; y0<h; y0+=32) for (int x0=0; x0<w; x0+=32) {
        int rgb[2]{};
        for (int y=y0; y<std::min(y0+32,h); ++y) for (int x=x0; x<std::min(x0+32,w); ++x) {
            int dx=std::min(x,w-x-1), dy=std::min(y,h-y-1);
            int edges=(dx<w/8)+(dy<h/8);
            int zone=edges ? 1+edges : dx>=w/4 && dy>=h/4 ? 0 : 1;
            auto* row = out + zone*11;
            row[0]++;
            int i=(x+w*y)*4, peak[2]{};
            for(int k=0;k<2;++k){
                auto* src = k ? trial : control;
                for(int j=i;j<i+3;++j){
                    int e=src[j]-truth[j];
                    int left=x ? j-4 : j, up=y ? j-w*4 : j;
                    row[1+k]+=std::abs(e);
                    rgb[k]+=std::abs(e);
                    peak[k]=std::max(peak[k],std::abs(e));
                    row[3+k]+=std::abs(e-(src[left]-truth[left]))+std::abs(e-(src[up]-truth[up]));
                }
                row[5+k]+=peak[k]>=64;
            }
            row[7]+=peak[0]>=64 && peak[1]<64;
            row[8]+=peak[0]<64 && peak[1]>=64;
        }
        int x=std::min(x0+16,w-1), y=std::min(y0+16,h-1);
        int dx=std::min(x,w-x-1), dy=std::min(y,h-y-1);
        int edges=(dx<w/8)+(dy<h/8);
        int zone=edges ? 1+edges : dx>=w/4 && dy>=h/4 ? 0 : 1;
        out[zone*11+9]+=rgb[0]<rgb[1];
        out[zone*11+10]+=rgb[0]>rgb[1];
    }
}
