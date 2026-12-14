// Turn or scroll across a single periodic texture. No engine pose
// or calibration is passed to the interpolation program. All lenses share
// the same pixels per radian on the surface. Display sampling varies.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <charconv>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
namespace {
constexpr double pi=3.14159265358979323846;
enum Lens { Perspective, Equidistant, Cylindrical, Pannini, Flat };
struct Scene {Lens lens;int horizontal;int ticks;bool vertical=false;bool layer=false;};
constexpr Scene scenes[]={
    {Perspective,28,6},{Perspective,68,10},{Perspective,93,8},{Perspective,124,11},
    {Perspective,151,14},{Perspective,166,-13},
    {Equidistant,120,10},{Equidistant,160,12},{Equidistant,180,-8},
    {Cylindrical,135,12},{Pannini,126,10},{Pannini,165,-10},
    {Perspective,112,-9,true},{Perspective,150,7,true},
    {Perspective,114,13,false,true},{Pannini,144,11,false,true},
    {Flat,0,9},{Flat,0,-7,false,true}
};
constexpr int suite=int(sizeof(scenes)/sizeof(scenes[0]));
constexpr int wrap=4096;
using Pixel=std::array<std::uint8_t,4>;
struct Ray { double x,y,z; };
Ray ray(Scene c,double x,double y){
    double half=c.horizontal*pi/360;
    if(c.lens==Perspective)return {x*std::tan(half),y*std::tan(half),1.};
    if(c.lens==Equidistant){
        double radius=std::sqrt(x*x+y*y);
        if(radius==0)return {0.,0.,1.};
        double k=std::sin(radius*half)/radius;
        return {k*x,k*y,std::cos(radius*half)};
    }
    // Conventional cylindrical projection or Pannini with distance one
    // and no vertical compression. The latter has u=2*tan(azimuth/2).
    double scale=c.lens==Cylindrical?half:2*std::tan(half*.5);
    double az=c.lens==Cylindrical?x*scale:2*std::atan(x*scale*.5);
    double k=c.lens==Cylindrical?1.:(1+std::cos(az))*.5;
    return {std::sin(az),y*scale*k,std::cos(az)};
}
struct Spherical { int longitude,latitude; };
Spherical spherical(Ray r){
    double h=std::hypot(r.x,r.z);
    return {int(std::round(std::atan2(r.x,r.z)*(wrap*256/(2*pi)))),
            int(std::round(std::atan2(r.y,h)*(wrap*256/(2*pi))))};
}
std::uint32_t noise(std::uint32_t u){
    u=(u^(u>>16))*0x7feb352du;
    u=(u^(u>>15))*0x846ca68bu;
    return u^(u>>16);
}
Pixel element(int u,int v){
    auto a=noise(u/103+512*(v/95)+821u);
    auto b=noise(u/37+1792*(v/39)+7128u);
    int r=42+int(a&63)+int(b&31);
    int g=73+int((a>>6)&63)+int((b>>5)&31);
    int l=76+int((a>>12)&63)+int((b>>10)&31);
    if(v%95<5||u%103<5){r=39;g=52;l=58;}
    if(11<u%103 && u%103<91 && v%95>11 && v%95<79){
        bool lit=(a&16) && ((v%95+u%103)/(13+(a%7)))%3!=1;
        int t=lit?29:0;
        r+=t;g+=t;l+=t;
        if((u%103-48)*(u%103-48)+(v%95-44)*(v%95-44)<144){
            r=(b&2)?215:77;g=163;l=86;
        }
    }
    return {std::uint8_t(r),std::uint8_t(g),std::uint8_t(l),255};
}
struct Chart {
    std::vector<Pixel> pixels;
    Chart():pixels((wrap/2+1)*(wrap+1)){
        for(int y=0;y<=wrap/2;y++)for(int x=0;x<=wrap;x++)
            pixels[y*(wrap+1)+x]=element(x%wrap,y);
    }
    Pixel at(Spherical pos)const{
        auto u=(pos.longitude+(wrap/2)*256)&(256*wrap-1);
        int v=std::clamp(pos.latitude+(wrap/4)*256,0,(wrap/2)*256-1);
        int a=u%256,b=v%256;
        auto p=pixels.data()+(v/256)*(wrap+1)+u/256;
        auto q=p+wrap+1;
        Pixel rgb{};
        for(int k=0;k<3;k++){
            int hi=(256-a)*p[0][k]+a*p[1][k],lo=(256-a)*q[0][k]+a*q[1][k];
            rgb[k]=std::uint8_t(((256-b)*hi+b*lo+32768)/65536);
        }
        rgb[3]=255;
        return rgb;
    }
};
bool generate(const Chart& chart,Scene view,int height,const std::string& path,bool verify){
    std::ifstream existing(path,std::ios::binary);
    if(bool(existing)!=verify)return false;
    const int width=16*height/9;
    std::ofstream output;
    if(!verify)output.open(path,std::ios::binary);
    static_assert(sizeof(Pixel)==4);
    std::vector<Spherical> field(width*height);
    std::vector<Pixel> row(width),check(width);
    for(int y=0;y<height;y++)for(int x=0;x<width;x++){
        if(view.lens==Flat){
            // Sample the same surface with one texel per screen pixel.
            field[y*width+x]={256*(x-width/2),256*(y-height/2)};
            continue;
        }
        auto r=ray(view,(2*x+1.-width)/width,(2*y+1.-height)/width);
        // Rotate the chart around its other screen axis for pitch controls.
        if(view.vertical)std::swap(r.x,r.y);
        field[y*width+x]=spherical(r);
    }
    for(int t=0;t<33;t++)for(int y=0;y<height;y++){
        for(int x=0;x<width;x++){
            auto p=field[y*width+x];
            int rate=view.ticks;
            if(view.lens==Flat && view.layer){
                if(y>=height*3/4)rate*=3;
                else if(y>=height/3)rate*=2;
            }
            p.longitude+=rate*256*(t-16);
            auto c=chart.at(p);
            if(view.layer){
                // An independent moving lattice and a fixed, thin meter.
                int v=x-(t-16)*7+width;
                if(y>=height/2 && v%182<37)c=element(v,y);
                if(41<y && y<62 && x>=47 && x<354)c={25,26,33,255};
                if(45<y && y<58 && x>=52 && x<339 && x%13<9)c={216,243,171,255};
            }
            row[x]=c;
        }
        if(verify){
            if(!existing.read(reinterpret_cast<char*>(check.data()),width*4) || row!=check)return false;
        }else if(!output.write(reinterpret_cast<const char*>(row.data()),width*4))return false;
    }
    if(verify){
        existing.get();
        return existing.eof() && !existing.bad();
    }
    output.close();
    return bool(output);
}
bool check(){
    for(auto view:scenes){
        if(view.lens==Flat)continue;
        auto r=ray(view,1.,0.);
        if(std::abs(std::atan2(r.x,r.z)-view.horizontal*pi/360)>1e-12)return false;
        auto o=spherical(ray(view,0,0));
        if(o.longitude||o.latitude)return false;
    }
    for(auto view:scenes){
        if(view.lens==Flat)continue;
        for(double x:{-.99,-.8,-.2,.3,.6,.9}){
            auto a=ray(view,x,.2),b=ray(view,-x,-.2);
            if(std::abs(a.x+b.x)+std::abs(a.y+b.y)+std::abs(a.z-b.z)>1e-11)return false;
        }
    }
    Chart chart;
    for(int u:{-3,0,255,32768}){
        if(chart.at({u,120})!=chart.at({u+256*wrap,120}))return false;
        if(chart.at({u,wrap*64})[3]!=255 || chart.at({u,-wrap*64})[3]!=255)return false;
    }
    return true;
}
int number(const char* s){
    int result=0;
    auto last=s+std::strlen(s);
    auto [end,error]=std::from_chars(s,last,result);
    return end==last && error==std::errc{}?result:-1;
}
}
int main(int argc,char** argv){
    if(!check())return 1;
    if(argc==2 && std::string(argv[1])=="--check")return 0;
    bool verify=argc>1 && std::string(argv[1])=="--verify";
    if(verify){argc--;argv++;}
    if(argc<4){std::fprintf(stderr,"usage: rotate [--verify] HEIGHT DIR CASE... (case 0..17)\n");return 2;}
    int h=number(argv[1]);
    if(h!=720 && h!=1080)return 3;
    Chart chart;
    for(int k=3;k<argc;k++){
        int i=number(argv[k]);
        if(i<0||i>=suite)return 4;
        auto name=std::string(argv[2])+"/s"+std::to_string((h==720?1400:1420)+i);
        if(!generate(chart,scenes[i],h,name,verify)){std::fprintf(stderr,"cannot generate or verify %s\n",name.c_str());return 5;}
        std::puts(name.c_str());
        std::fflush(stdout);
    }
}
