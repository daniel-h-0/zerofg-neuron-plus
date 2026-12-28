#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <stdexcept>
#include <vector>
#include <zlib.h>
namespace witness {
using Frame=std::vector<uint8_t>;
static void must(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
struct Frames{
    int h,w,bytes,x0,x1,y0,y1;
    Frame a,b,truth;
    explicit Frames(int height):h(height),w(height*16/9),bytes(4*w*h),
        x0(w*65/100),x1(w*70/100),y0(h/10),y1(h*95/100),a(bytes),b(bytes),truth(bytes){}
    void quadrants(){
        uint32_t seed=247;
        for(int k=0;k<bytes;k+=4){
            for(int i=0;i<3;i++){seed=seed*1664525+1013904223;a[k+i]=seed>>24;}
            a[k+3]=255;
        }
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int dx=x<w/3?-14:25,dy=y<h/2?-30:62;
            auto at=std::clamp(x+dx,0,w-1)+w*std::clamp(y+dy,0,h-1);
            std::memcpy(b.data()+4*(y*w+x),a.data()+4*at,4);
        }
    }
    void scroll(Frame& dst,int phase,bool fixed){
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            unsigned u=x+4*phase,v=y;
            unsigned z=u*0x5050d5u+v*0xa7c15u+0x165667b1u;
            z=(z^(z>>13))*0x85ebca6bu;
            unsigned color=0xff000000u|(z&0xffffffu);
            std::memcpy(dst.data()+4*(y*w+x),&color,4);
        }
        for(int y=94;y<222;y++)for(int x=940;x<1148;x++){
            uint32_t color=((x/4+y/4)&1)?0xff0aee2cu:0xffa10bffu;
            std::memcpy(dst.data()+4*(y*w+x-(fixed?0:4*phase)),&color,4);
        }
    }
};
struct Input {
    gzFile f;
    explicit Input(const char* path):f(gzopen(path,"rb")){must(f,"open fixture");}
    Input(const Input&)=delete;
    ~Input(){if(f)gzclose(f);}
    void read(Frame& data){
        must(gzread(f,data.data(),data.size())==int(data.size()),"read fixture");
    }
    void finish(){
        uint8_t tail;
        bool eof=gzread(f,&tail,1)==0 && gzeof(f);
        int rc=gzclose(f);f=nullptr;
        must(eof && rc==Z_OK,"length or checksum of fixture");
    }
};
struct Yaw {
    Frame scene[3],patch[3];
    Yaw(const char* path,const Frames& t){
        Input in(path);
        for(int k=0;k<3;k++){
            scene[k].resize(t.bytes);in.read(scene[k]);
            patch[k].resize(4*(t.x1-t.x0)*(t.y1-t.y0));in.read(patch[k]);
        }
        in.finish();
    }
    void draw(Frames& t,int dx)const{
        Frame* target[]={&t.a,&t.truth,&t.b};
        for(int k=0;k<3;k++){
            auto& out=*target[k];out=scene[k];
            int n=4*(t.x1-t.x0);
            for(int y=t.y0;y<t.y1;y++)
                std::memcpy(out.data()+4*(y*t.w+t.x0+k*dx/2),patch[k].data()+(y-t.y0)*n,n);
        }
    }
};
struct Score {
    long long count=0,sum=0,changed=0,severe=0,alpha=0;
    int peak=0;
    void add(const uint8_t* actual,const uint8_t* ref){
        int large=0;
        for(int c=0;c<3;c++){
            int e=std::abs(actual[c]-ref[c]);
            sum+=e;large=std::max(large,e);
        }
        peak=std::max(peak,large);changed+=large!=0;severe+=large>=64;count++;
        alpha+=actual[3]!=ref[3];
    }
    void bytes(const uint8_t* a,const uint8_t* b,int n){
        for(int i=0;i<n;i+=4)add(a+i,b+i);
    }
    void box(const Frame& a,const Frame& b,int stride,int x0,int x1,int y0,int y1){
        for(int y=y0;y<y1;y++){
            int base=(y*stride+x0)*4;bytes(a.data()+base,b.data()+base,(x1-x0)*4);
        }
    }
    double mae()const{return count?sum/(3.*count):0;}
};
}
