// Nominate a translating two-color pattern with clipped row windows,
// subpixel phases and a fixed occluder. Compare every store to scalar.
#include <cstdio>
#include <cstring>
#include "pipeline.h"
#ifdef __hexagon__
#include "qurt.h"
#else
#include <vector>
#include <memory>
#endif
using namespace zr;
using namespace zr::adaptive;
namespace {
constexpr int rows=144, dx=7,dy=-3;
constexpr uint32_t first=0xff155da4u,next=0xffc94a14u;
alignas(128) uint32_t a[rows][W],b[rows][W],out[rows][W];
uint32_t color(int x,int y,int side){
    if(x>=270 && x<327 && y>=62 && y<79)return 0xff191924u;
    x-=side*dx;y-=side*dy;
    int k=(x+y/3+W)%21;
    if(x<172 || x>=397 || y<34 || y>=109 || k>=8)
        return 0xff001122u+uint32_t(89123*side+7*x+y);
    return k<4?first:next;
}
int test(int shift,int part){
    auto bytes=[](uint32_t p[rows][W]){return reinterpret_cast<uint8_t*>(p);};
    Job j{nullptr,bytes(a),bytes(b),bytes(out),0,70,2,false};
    j.first_row=shift;
    j.schedule.d=5;j.schedule.part[0]=part;
    for(int y=0;y<rows;y++)for(int x=0;x<W;x++){
        a[y][x]=color(x,y,0);
        b[y][x]=color(x,y,1);
        out[y][x]=0x11223344;
    }
    Sheets::Stencil st{};
    st.ink=first;st.mate=next;st.motion={dx,dy,0};
    st.left=177;st.right=399;st.top=shift+37;st.bottom=shift+106;st.active=true;
    for(int k=0;k<draw_tasks;k++)st.paint(j,1,k);
    auto s=location<true>(0,part,st.motion);
    auto valid=[](uint32_t v){return v==first || v==next;};
    bool allowed[5][nx]{};
    for(int r=1;r<=3;r++)for(int i=177/32;i<=398/32;i++){
        bool yes=true;
        for(int y=high(32*r,37)-16;y<low(32*r+32,106)+16;y+=4)
            for(int x=32*i-16;x<32*i+48;x++){
                auto left=a[y][x],right=b[y+dy][x+dx];
                if(left!=right && (valid(left)||valid(right)))yes=false;
            }
        allowed[r][i]=yes;
    }
    int changed=0;
    for(int y=0;y<rows;y++)for(int x=0;x<W;x++){
        uint32_t expected=0x11223344;
        if(allowed[y/32][x/32] && x>=177 && x<399 && y>=37 && y<106 && a[y][x]!=b[y][x] && (valid(a[y][x]) || valid(b[y][x]))){
            uint32_t v=a[y+s.ay][x+s.ax];
            bool good=valid(v);
            for(int n=0;n<=(s.fy!=0);n++)for(int m=0;m<=(s.fx!=0);m++){
                if(a[y+s.ay+n][x+s.ax+m]!=v || b[y+s.by+n][x+s.bx+m]!=v)good=false;
            }
            if(good){expected=v;changed++;}
        }
        if(out[y][x]!=expected){
            std::printf("mismatch at %d %d phase %d: %08x %08x\n",x,y,part,unsigned(out[y][x]),unsigned(expected));
            return 1;
        }
    }
    return changed<500?2:0;
}
#ifndef __hexagon__
// Two rigid objects reuse the same palette. The smaller one travels
// in the opposite direction, behind a fixed rectangle. A whole-image
// overlap test alone repaints part of the wrong object.
uint32_t scene(int x,int y,int t,int speed,int rise,bool clip){
    const int w=W/3,h=3*H/5,x0=clip?0:3*W/10,y0=H/7;
    const int ox=x-x0,oy=y-y0;
    if(ox>=w/5 && ox<w/5+143 && oy>=h/3 && oy<h/3+42)return 0xffdf3002;
    auto layer=[&](int u,int v,int width,int height,int direction){
        u-=phase_math::floor(direction*speed*t,12);
        v-=phase_math::floor(direction*rise*t,12);
        if(unsigned(u)>=unsigned(width) || unsigned(v)>=unsigned(height))return 0u;
        int stripe=(u+17*H+phase_math::floor(-v,8))%17;
        if(stripe>=6 && (v+7)%83>=6)return 0u;
        return stripe<3?0xff29384du:0xffd9a80fu;
    };
    if(auto c=layer(ox-w/3,oy-h/3,w/4,h/4,-1))return c;
    if(auto c=layer(ox,oy,w,h,1))return c;
    return 0xff002f77u+uint32_t(((x+37ll*t)*2986417+(y-13)*6119)%0xefffff);
}
int detect(){
    std::vector<uint32_t> early(W*H),late(W*H),dest(W*H);
    auto start=[](auto& frame){return reinterpret_cast<uint8_t*>(frame.data());};
    Job j{nullptr,start(early),start(late),start(dest),0,70,2,false};
    auto fit=[&](int mode,int speed,int rise,bool clipped,bool cut){
        j.mode=mode;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            early[y*W+x]=scene(x,y,0,speed,rise,clipped);
            late[y*W+x]=cut?0xff123456u:scene(x,y,12,speed,rise,clipped);
        }
        Sheets::Stencil found{};
        Coats::ColorCount pick{};
        Coats colors{};
        if(!colors.detect(j,&pick))found.detect(j,pick);
        return found;
    };
    if(fit(69,-4,-2,false,false).active || fit(70,0,0,false,false).active ||
       fit(70,-4,-2,true,false).active || fit(70,-4,-2,false,true).active ||
       fit(70,19,-2,false,false).active)return 3;
    auto moving=fit(70,-4,-2,false,false);
    if(!moving.active || moving.motion.x!=-4 || moving.motion.y!=-2 || moving.ink==moving.mate)return 4;
    // Exercise both paths through the actual gate. Alternate task order
    // and force a failure after partial work at every pool barrier.
    auto state=std::make_unique<State>();
    j.s=state.get();
    for(int cost:{0,400}){
        for(auto& row:state->coarse)for(auto& m:row)m.cost=cost;
        for(int stop=0;stop<=3;stop++){
            int barrier=0;
            auto run=[&](auto fn,void* context,int n){
                using Batch=Sheets::Stencil::Batch;
                bool batch=fn==Batch::scan || fn==Batch::edge || fn==Batch::verify;
                if(batch)barrier++;
                for(int k=0;k<n;k++){
                    fn(context,(k&1)?(n-1-k/2):k/2,0);
                    if(batch && barrier==stop)return 9;
                }
                return 0;
            };
            Sheets fit{};
            fit.stencil=moving;
            int rc=fit.find(j,1,run);
            auto& s=fit.stencil;
            if(stop){
                if(rc!=9 || barrier!=stop || s.active)return 7;
            }else if(rc || barrier!=3 || !s.active || s.motion.x!=moving.motion.x ||
                     s.motion.y!=moving.motion.y || s.ink!=moving.ink || s.mate!=moving.mate ||
                     s.left!=moving.left || s.right!=moving.right ||
                     s.top!=moving.top || s.bottom!=moving.bottom)return 8;
        }
    }
    for(int t:{3,4,6,9}){
        j.schedule.d=12;j.schedule.part[0]=Schedule::code(t,12);
        memset(dest.data(),0,bytes);
        for(int k=0;k<draw_tasks;k++)moving.paint(j,1,k);
        int changed=0;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            auto v=dest[y*W+x];
            if(!v)continue;
            if(v!=scene(x,y,t,-4,-2,false))return 5;
            changed++;
        }
        if(changed<W*H/128)return 6;
    }
    return 0;
}
#endif
int check(){
#ifndef __hexagon__
    if(int e=detect())return e;
#endif
    for(int p=1;p<=5;p++){
        if(int e=test(0,p))return e;
        if(int e=test(64,Schedule::code(p,7)))return e;
    }
    std::printf("verified stencil stores and phase footprints at %d\n",H);
    return 0;
}
}
int main(){
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 9;
#endif
    int rc=check();
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    return rc;
}
