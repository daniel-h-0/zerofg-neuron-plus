// Extra motion and visibility controls with stored holdout truth. No estimator headers.
// Coordinates are in quarter pixels. Keep inputs independent of the worker build.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>

namespace {
constexpr int h=RESIDENT_HEIGHT,w=h*16/9;
static_assert(h==720 || h==1080);
using RGB=std::array<int,3>;
unsigned hash(int x,int y) {
    unsigned z=0x6d2b79f5u+unsigned(x)*0x4b1b8aa3u+unsigned(y)*0x9358cc19u;
    z=(z^(z>>16))*0x7feb352du;
    z=(z^(z>>15))*0x846ca68bu;
    return z^(z>>16);
}
RGB pigment(int x,int y,int spread) {
    unsigned z=hash(x,y);
    RGB r;
    for(int i=0;i<3;i++)r[i]=128+((int((z>>(8*i))&255)-128)*spread)/128;
    return r;
}
RGB blend(RGB a,RGB b,int t,int n) {
    RGB r;
    for(int i=0;i<3;i++)r[i]=(a[i]*(n-t)+b[i]*t+n/2)/n;
    return r;
}
RGB wall(int x,int y,int spread) {
    x+=8192;y+=8192;
    int u=x>>6,v=y>>6;
    auto row=[&](int j){return blend(pigment(u,j,spread),pigment(u+1,j,spread),x&63,64);};
    RGB base=blend(row(v),row(v+1),y&63,64);
    RGB grain=pigment(x/9,y/12,spread);
    return blend(base,grain,(x%112<5 || y%80<5)?6:1,8);
}
enum class Test { Slats,Glass,Faint,Cross,Parallax,Blind };
struct Scene {
    Test kind;
    int drift,lift,pan,tilt,start,finish,ink;
    bool alternate;
    RGB sample(int x,int y,int t,int& label) const {
        int dx=x-2*w,dy=y-2*h;
        int a=drift*t,b=lift*t;
        int f=x-start-a,g=y-h/2-b;
        bool large=kind==Test::Cross,rail=kind==Test::Slats || kind==Test::Blind;
        int rx=pan*t+tilt*t*dx/w*dx/w/4,ry=tilt*t*dx/w*dy/w/4;
        if(kind==Test::Parallax || kind==Test::Blind) {
            int layer=(x+2*y)/w;
            rx+=layer%2?19*t:-8*t;
            ry+=layer%3?0:7*t;
        }
        RGB color=wall(x-rx+(alternate?425:0),y-ry+(alternate?773:0),kind==Test::Faint?28:116);
        label=1;
        int bend=large?((g+4096)/89)%5*13:0;
        if(f>=bend && f<finish-start-bend && g>=0 && g<3*h) {
            int m=f+g/(alternate?19:29);
            int period=alternate?52:72;
            bool covered=!rail || (m%period<(kind==Test::Blind?13:23)) ||
                         g%604<31 || (m+g)%941<16;
            if(covered) {
                RGB p=wall(f+731,g+389,kind==Test::Faint?17:99);
                if(rail) {
                    p=(m%period>=10)?blend(p,{31,48,64},5,8):blend(p,{232,203,168},6,8);
                    label=3;
                } else {
                    if(kind==Test::Faint)for(int& c:p)c+=6;
                    else p=blend(p,{197,123,38},2,8);
                    label=5;
                }
                color=blend(color,p,kind==Test::Glass?15:kind==Test::Faint?13:16,16);
            }else label=7;
        }
        // Both sharp and translucent stationary detail. Blind also
        // introduces an edit in the middle of the held-out interval.
        bool on=kind!=Test::Blind || t<6;
        int px=x-(ink-420),py=y-(2*h-131);
        if(on && px>=0 && px<840 && py>=0 && py<262) {
            bool rim=px<14 || py<14 || px>=826 || py>=248;
            bool bit=(px/21%3==1 && py/27%4<=2) || (px+3*py)%217<11;
            RGB text=bit?RGB{239,229,197}:RGB{39,66,89};
            color=blend(color,text,rim?6:bit?8:4,8);
            label=6;
        }
        return color;
    }
};
}
int main(int argc,char** argv) {
    if(argc!=6)return 2;
    std::string test=argv[1];
    const std::array<std::string,6> names={"slats","glass","faint","cross","parallax","blind"};
    auto it=std::find(names.begin(),names.end(),test);
    if(it==names.end())return 2;
    Test kind=Test(it-names.begin());
    std::string number=argv[2];
    if(number.size()!=1 || number[0]<'0' || number[0]>'7' || std::string(argv[3])!="12")return 2;
    constexpr int steps=12;
    int variant=number[0]-'0';
    int sign=(variant&1)?1:-1;
    bool cross=kind==Test::Cross;
    bool alternate=variant>=4;
    // The second set changes the trajectories, wall texture and
    // screen pattern together. It uses the same 13-frame schedule.
    int drift=(cross?85:(variant&2)?21:12)*sign, lift=(variant&2)?11:-4;
    int pan=sign*((variant&2)?-42:-27),tilt=sign*-18;
    if(alternate){
        drift=(cross?93:(variant&2)?17:9)*sign;
        lift=(variant&2)?-7:5;
        pan=sign*((variant&2)?-37:-24);
        tilt=sign*21;
    }
    int width=(cross?w*8/5:w)*2/3;
    int mid=w*2-6*drift+((variant&3)-1)*59;
    Scene scene{kind,drift,lift,pan,tilt,mid-width/2,mid+width/2,
                2*w+width/2+(alternate?-291:-113),alternate};
    FILE* raw=std::fopen(argv[4],"wbx");
    if(!raw)return 3;
    FILE* map=std::fopen(argv[5],"wbx");
    if(!map){std::fclose(raw);return 3;}
    std::vector<uint8_t> rgba(4*w*h),ids(w*h);
    for(int t=0;t<=steps;t++) {
        for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
            int i=y*w+x,label=0;
            int sum[3]={};
            for(int k=0;k<4;k++) {
                auto p=scene.sample(4*x+1+(k&1)*2,4*y+1+(k>>1)*2,t,label);
                for(int j=0;j<3;j++)sum[j]+=p[j];
            }
            for(int j=0;j<3;j++)rgba[4*i+j]=uint8_t((sum[j]+2)/4);
            // Keep the bottom-right subpixel label on mixed pixels.
            rgba[4*i+3]=255;
            ids[i]=uint8_t(label);
        }
        if(std::fwrite(rgba.data(),1,rgba.size(),raw)!=rgba.size() ||
           std::fwrite(ids.data(),1,ids.size(),map)!=ids.size())return 4;
    }
    int failure=std::fclose(raw);
    return std::fclose(map) || failure;
}
