// Host-only synthetic source. All trees receive the same RGBA8 endpoints.
// Region labels are independent of the estimator and used only by score.cpp.
#include <cassert>
#include <string>
#include "../check_lattice.h"
#define main ignored_foreground_checks
#include "check_foreground.cpp"
#undef main

using Frame=std::vector<uint8_t>;
static void turn(Frame& image,Frame& ids,float t,int dx,int dy,const std::string& kind){
    const bool reverse=kind=="reverse";
    const bool camo=kind=="camo",panel=kind=="panel" || reverse;
    const int x0=W*(reverse?42:camo?27:65)/100,x1=W*(reverse?51:camo?34:70)/100;
    const int y0=H/(reverse?5:10),y1=H*(reverse?89:95)/100;
    const float a=(reverse?26.f:-28.f)*W/1920.f,b=(reverse?31.f:-36.f)*W/1920.f;
    int light=int(std::round(2*t-1));
    render_scene(image.data(),t,a,b,true,x0,x1,y0,y1,float(dx),float(dy),light);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u=x-t*dx,v=y-t*dy;
        int index=y*W+x;
        ids[index]=1;
        if(u>=x0 && u<x1 && v>=y0 && v<y1){
            ids[index]=5;
            if(camo || reverse)for(int c=0;c<3;c++){
                auto& p=image[4*index+c];
                int textured=bound(bg_color(int(u)+36,int(v)+21,c)+light*2,255);
                p=uint8_t(reverse?(2*textured+p)/3:textured);
            }
        }
        // Cross the moving object with a stationary control containing
        // repeated ink, high-contrast lettering and a translucent border.
        int row=H/(reverse?2:3);
        if(panel && x>=x0-69 && x<x1+52 && y>=row+9 && y<row+87){
            bool stroke=reverse?((x+2*y)%13<5):(x/4+y/5)%2==1;
            bool clear=x<x0-65 || x>=x1+48 || y<row+13 || y>=row+83;
            ids[index]=6;
            for(int c=0;c<3;c++){
                auto& p=image[4*index+c];
                int color=stroke?242-73*c:24+61*c;
                p=uint8_t(clear?(3*color+p+2)/4:color);
            }
        }
    }
}
// A second silhouette, with independently curved edges. Linear,
// early and late paths have identical real observations.
static void glide(Frame& image,Frame& ids,float t,int dx,int dy,const std::string& kind){
    float s=kind=="late"?t*t:kind=="early"?t*(2.f-t):t;
    int left=W*56/100,right=W*66/100,top=H*27/100,end=H*83/100;
    float scale=W/1920.f;
    render_scene(image.data(),t,29.f*scale,19.f*scale,false,0,0,0,0,0.f,0.f,0);
    int light=int(std::round(6*t))-3;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int idx=y*W+x;
        float u=x-s*dx,v=y-s*dy;
        ids[idx]=1;
        if(v>=top && v<end){
            int pad=(int(v)-top)/24;
            int bend=(pad*5+(pad%5)*8)%23;
            if(u>=left+bend && u<right-bend){
                ids[idx]=5;
                for(int c=0;c<3;c++){
                    int p=bg_color(int(u)*1.3f+18,int(v)*1.6f+37,(c+1)%3);
                    image[4*idx+c]=uint8_t(bound(18+4*p/5+light,255));
                }
            }
        }
        int strip=H*54/100;
        if(y>=strip && y<strip+53 && x>=left-79 && x<right+67){
            int px=x-left+79,py=y-strip;
            bool ink=(px/5%3==1 && py/8%4<=2) || py<5 || py>=48;
            int alpha=ink?8:5;
            ids[idx]=6;
            for(int c=0;c<3;c++){
                int p=image[4*idx+c],color=ink?30+47*c:224-29*c;
                image[4*idx+c]=uint8_t((alpha*color+(8-alpha)*p+4)/8);
            }
        }
    }
}
int main(int argc,char** argv){
    if(argc!=7)return 2;
    const std::string kind=argv[1];
    int gap=std::atoi(argv[2]),dx=std::atoi(argv[3]),dy=std::atoi(argv[4]);
    assert(gap>=2 && gap<=4);
    auto file=std::fopen(argv[5],"wb"),labels=std::fopen(argv[6],"wb");
    assert(file && labels);
    Frame image(bytes),ids(W*H);
    for(int k=0;k<=gap;k++){
        if(kind=="glide" || kind=="late" || kind=="early")glide(image,ids,float(k)/gap,dx,dy,kind);
        else if(kind=="yaw" || kind=="panel" || kind=="camo" || kind=="reverse")
            turn(image,ids,float(k)/gap,dx,dy,kind);
        else if(kind=="stripes" || kind=="stripe_edit")
            witness::rail(image.data(),W,H,k,dx,kind=="stripe_edit" && 2*k>=gap,ids.data());
        else{
            assert(kind=="lattice" || kind=="edit");
            witness::lattice(image.data(),W,H,k,dx,kind=="edit" && 2*k>=gap);
            for(int i=0;i<W*H;i++)ids[i]=image[4*i]==13?3:1;
        }
        assert(std::fwrite(image.data(),1,image.size(),file)==image.size());
        assert(std::fwrite(ids.data(),1,ids.size(),labels)==ids.size());
    }
    assert(!std::fclose(file) && !std::fclose(labels));
}
