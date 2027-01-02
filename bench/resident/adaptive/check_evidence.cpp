// Host and HVX probes for the independent displacement vote. Use only
// the upper rows and leave the full camera displacement inside them.
#include <cstdio>
#include <initializer_list>
#include <cstring>
#include "bands.h"
#ifdef __hexagon__
#include "qurt.h"
#endif

using namespace zr;
using namespace zr::adaptive;
namespace {
constexpr int rows=192;
alignas(128) uint8_t a[pitch*rows], b[pitch*rows];
State state{};
Foreground f{};
Job j{&state,a,b,nullptr,0,70,2,false};

// Remove up to four of the eight nominating anchors, or occlude
// other samples with a stationary graphic known to the detector.
bool shift(int dx,int dy,int light,bool ambiguous,bool sparse,int lost=0,int occluded=0){
    static fixed::Overlay overlay{};
    if(occluded)std::memset(static_cast<void*>(&overlay),0,sizeof(overlay));
    Foreground::Sway fit{&f,j};
    fit.pt_n[1]=64;
    fit.area[1]=256;
    fit.speed[1]=32*64;
    fit.vx[1]=16;
    fit.vy[1]=-16;
    fit.confirmed[1]=true;
    if(occluded)fit.overlay=&overlay;
    auto move=[](int x,int y){return 4*x+pitch*y;};
    auto set=[&](int k,bool write){
        int x=50+64*(k%16), y=26+44*(k/16);
        fit.pt_u[1][k]=uint16_t(x/4);
        fit.pt_v[1][k]=uint16_t(y/4);
        bool omitted=!(k%8) && k/8<lost;
        bool hidden=k%8 && k-k/8<=occluded;
        if(hidden){
            int column=x/(32*fixed::Overlay::width);
            auto& bits=overlay.part[y/32][column].value[(x/16)%(2*fixed::Overlay::width)];
            bits|=1u<<((y&28)+((x>>2)&3));
        }
        for(int c=0;c<3;c++){
            int p=move(x,y)+c,q=move(dx,dy);
            auto paint=[&](int d){
                b[p+d]=write?uint8_t(a[p]+light):0;
                a[p-d]=write?uint8_t(b[p]-light):0;
            };
            a[p]=write?uint8_t(160+(13*k+c*7)%64):0;
            b[p]=write?uint8_t(48+(3*k+c*13)%64):0;
            if(!omitted && !hidden && (!sparse || !(k%8)))paint(q);
            if(ambiguous)paint(-q);
        }
    };
    for(int k=0;k<64;k++)set(k,true);
    fit.search_rigid(1);
    fit.follow_rigid(1);
    for(int k=0;k<64;k++)set(k,false);
    bool accepted=!ambiguous && !sparse && diff(light,0)<=8 && lost<=3 && occluded<=32;
    if(!fit.confirmed[1] || fit.precise[1]!=accepted)return false;
    if(!accepted)return fit.vx[1]==16 && fit.vy[1]==-16;
    return fit.vx[1]==16*dx && fit.vy[1]==16*dy && fit.brightness[1]==light;
}

// Exercise the paired cutoff separately from the directional score.
// An alternate shift just one shared anchor behind must veto the
// winner. Two behind is allowed, even when the alpha bytes disagree.
bool rigid_runner(int seen,int gap){
    Foreground::Sway fit{&f,j};
    fit.pt_n[1]=8*seen;
    fit.area[1]=160;
    fit.speed[1]=32*8*seen;
    const int strong=(5*seen+7)/8;
    auto set=[&](int k,bool write){
        int x=18+k*64,y=34+k*12,at=x*4+y*pitch;
        fit.pt_u[1][k*8]=uint16_t(x/4);
        fit.pt_v[1][k*8]=uint16_t(y/4);
        for(int ch=0;ch<4;ch++){
            int i=at+ch;
            a[i]=write?uint8_t(86+7*k+ch):0;
            b[i]=write?uint8_t(173+9*k+ch):0;
            auto put=[&](int off,int light){
                b[i+off]=write?uint8_t(ch==3?255:a[i]+light):0;
                a[i-off]=write?uint8_t(ch==3?0:b[i]-light):0;
            };
            if(k<strong)put(4*(-16)+16*pitch,8);
            if(k<strong-gap)put(4*15-5*pitch,-8);
        }
    };
    for(int k=0;k<seen;k++)set(k,true);
    fit.search_rigid(1);
    for(int k=0;k<seen;k++)set(k,false);
    if(gap==1)return fit.retry_x==0 && fit.retry_y==0;
    return fit.retry_x==-16 && fit.retry_y==16;
}

// Compare the minimum common RGB contrast against an independent
// scalar loop. Include the first and last pixel of the full stride.
bool strokes(){
    for(int y=0;y<3;y++)for(int x=0;x<W;x++)for(int c=0;c<4;c++){
        int p=y*pitch+x*4+c;
        a[p]=uint8_t((x*29+y*73+c*37)%256);
        b[p]=uint8_t((x*31+y*71+c*13)%256);
    }
    for(int bottom : {0,1})for(int y=bottom;y<bottom+2;y++)for(int x=0;x<W;x+=32){
        Job source=j;
        source.first_row=bottom?H-3:0;
        int row=y+source.first_row;
#ifdef __hexagon__
        int p=y*pitch+4*x;
        V edge=Foreground::edge_strength(source,x,row,load(a+p),load(b+p));
        alignas(128) int score[32];
        memcpy(score,&edge,sizeof(score));
#endif
        for(int i=0;i<32;i++){
            int u=x+i,p=y*pitch+4*u,peak=0;
            for(int step : {4,-4,pitch,-pitch}){
                if((!u && step==-4) || (u==W-1 && step==4) || (!row && step==-pitch) || (row==H-1 && step==pitch))continue;
                int cost=255;
                for(int c=0;c<3;c++){
                    int da=a[p+c]-a[p+c+step],db=b[p+c]-b[p+c+step];
                    if(da*db<=0)cost=0;
                    else cost=low(cost,low(diff(da,0),diff(db,0)));
                }
                peak=high(peak,cost);
            }
#ifdef __hexagon__
            if(peak!=score[i])return false;
#else
            if(peak!=Foreground::edge_strength(source,u,row))return false;
#endif
        }
    }
    return true;
}

// A rolling work window repeats the final scanline in its padding.
// This padding is safe to load, but cannot prove that a moving stripe
// is absent. Exercise interior vectors, both edges and the final row.
bool clipped_rows(){
    constexpr int visible=64;
    alignas(128) static uint8_t target[visible*pitch];
    Job test=j;
    test.dest=target;
    test.first_row=H-visible;
    Sheets sheet{};
    sheet.active=sheet.bands=true;
    sheet.front={0,9,0};
    sheet.back={6,-9,0};
    std::memset(a,43,sizeof(a));
    std::memset(b,84,sizeof(b));
    // A moves to B by +9 rows, beyond the pictures' bottom.
    std::memset(a+57*pitch,19,4*pitch);
    sheet.window.color=Coats::word(a+57*pitch);
    // At a third of the displacement the four rows are still visible.
    for(int x=0;x<W;x+=32)
        sheet.paint(test,x,32,visible,0,phase(2,0));
    for(int y=58;y<visible;y++)for(int x=0;x<W;x++){
        auto word=Coats::word(target+y*pitch+4*x);
        if((word==sheet.window.color)!=(y>=60))return false;
    }
    return true;
}

// Both warped background donors are obscured at the middle. At
// distance one a different side is visible in each source. Verify
// the rounded color, fixed lettering and the two-donor requirement.
bool hidden_band(bool rows){
    constexpr int begin=32,end=64,center=48;
    alignas(128) static uint8_t target[end*pitch];
    Job test=j;
    test.dest=target;
    test.first_row=H-end-24;
    Sheets sheet{};
    sheet.active=sheet.bands=sheet.exact_back=true;
    sheet.front=rows?Move{0,8,0}:Move{8,0,0};
    sheet.back=rows?Move{0,-8,0}:Move{-8,0,0};
    std::memset(a,43,sizeof(a));
    std::memset(b,84,sizeof(b));
    auto point=[&](int u,int v){return rows?u*pitch+4*v:v*pitch+4*u;};
    auto ink=[&](int row){
        for(int v=begin;v<end;v++){
            std::memset(a+point(row,v),19,4);
            std::memset(b+point(row+8,v),19,4);
        }
    };
    for(int line:{36,37,51,52})ink(line);
    sheet.window.color=Coats::word(a+point(36,center));
    for(int v=begin;v<end;v++){
        std::memset(a+point(53,v),81,4);
        std::memset(b+point(43,v),142,4);
    }
    std::memset(a+point(center,43),72,4);
    std::memset(b+point(center,43),72,4);
    Sheets::Membership observed{};
    auto render=[&](bool exact,bool fractional){
        std::memset(target,0,sizeof(target));
        // The source window starts well below row zero. Index the
        // retained mask with global coordinates even for the tail.
        observed={};
        for(int line=begin;line<end;line++){
            int i=rows?test.first_row+line:line;
            for(int side=0;side<2;side++)
                if(Coats::word((side?b:a)+point(line,center))==sheet.window.color)
                    observed.image[side].word[i>>5]|=1u<<(i&31);
        }
        sheet.membership=exact?&observed:nullptr;
        sheet.exact_back=exact;
        sheet.paint(test,begin,begin,end,0,fractional?phase(2,0):phase(1,0));
        return target[point(center,center)];
    };
    int original=render(false,false);
    if(original==112 || render(true,false)!=112)return false;
    for(int v=begin;v<end;v++)for(int c=0;c<4;c++)
        if(target[point(center,v)+c]!=(v==43?72:112))return false;
    if(render(false,true)!=render(true,true))return false;
    for(int d=1;d<=4;d++){
        ink(52-d);
        ink(36-d);
    }
    return render(false,false)==render(true,false);
}

// A stationary row or column of thin graphics must have repeated
// contrast at the same locations and independent RGB agreement.
bool stationary(bool vertical){
    Foreground::Sway fit{&f,j};
    fit.pt_n[1]=12;
    auto set=[&](bool edge_ok,bool color_ok){
        std::memset(state.g,0,sizeof(state.g));
        for(int i=0;i<12;i++){
            int x=24+(vertical?0:2*i),y=12+(vertical?2*i:0);
            fit.pt_u[1][i]=uint16_t(x);
            fit.pt_v[1][i]=uint16_t(y);
            state.g[0].y[y][edge+x]=96;
            state.g[1].y[y][edge+x]=edge_ok?96:0;
            for(int v=0;v<4;v++)for(int u=0;u<4;u++){
                int at=(4*y+v)*pitch+4*(4*x+u);
                for(int c=0;c<3;c++){
                    a[at+c]=uint8_t(24+2*i);
                    b[at+c]=uint8_t(a[at+c]+(color_ok?2:16));
                }
            }
        }
    };
    set(true,true);
    if(fit.still_strip(1)!=1)return false;
    fit.vy[1]=-1;
    if(fit.still_strip(1))return false;
    fit.vy[1]=0;
    fit.pt_n[1]=7;
    if(fit.still_strip(1))return false;
    fit.pt_n[1]=12;
    set(false,true);
    if(fit.still_strip(1))return false;
    set(true,false);
    if(fit.still_strip(1))return false;
    set(true,true);
    // Compact support is insufficient even with matching colors.
    for(int i=0;i<12;i++){
        fit.pt_u[1][i]=uint16_t(24+2*(i%4));
        fit.pt_v[1][i]=uint16_t(12+2*(i/4));
    }
    return !fit.still_strip(1);
}

// A nearby repeated luma edge alone must not redirect a full tile.
bool held_colors(){
    static View camera{};
    camera.model={};
    Project project{camera};
    constexpr int x=128,y=64;
    // A shift of three quarters of a real pixel relative to a
    // translating camera has the same rounded addresses. A ramp
    // identifies the correct subpixel step on either axis.
    for(int shift:{0,8})for(int axis:{0,1})for(int sign:{-1,1}){
        for(int r=0;r<rows;r++)for(int c=0;c<W;c++){
            int k=pitch*r+4*c;
            for(int l=0;l<3;l++){
                a[k+l]=uint8_t(8*(axis?r:c));
                b[k+l]=uint8_t(a[k+l]-sign*(8*shift+6));
            }
        }
        camera.model={};
        camera.model.p[axis]=float(sign*shift);
        auto conflict=[&](float d){
            float t=sign*(shift*.125f+d);
            return project.color_conflict(j,x,y,axis?0:t,axis?t:0);
        };
        if(conflict(3.f/32) || !conflict(-3.f/32) || !conflict(0))return false;
    }
    camera.model={};
    // A complete tie with no texture stays ambiguous. Withhold
    // exactly half the votes, then one additional staggered tap.
    std::memset(a,0,sizeof(a));
    std::memset(b,0,sizeof(b));
    if(!project.color_conflict(j,x,y,.1f,0))return false;
    for(int r=y;r<y+16;r++)for(int c=x;c<x+32;c++){
        int k=pitch*r+4*c;
        for(int l=0;l<3;l++){
            a[k+l]=uint8_t(8*c);
            b[k+l]=uint8_t(a[k+l]-6);
        }
    }
    if(project.color_conflict(j,x,y,3.f/32,0))return false;
    int at=pitch*(y+2)+4*(x+1);
    std::memset(a+at,0,12);
    std::memset(b+at,0,12);
    if(!project.color_conflict(j,x,y,3.f/32,0))return false;
    // A softer edge can cast a small but strictly positive vote.
    // Mix one-channel ramps with strong and weak gradients. A
    // perfectly flat sample contributes to neither count.
    auto blocked=[&](int clear,int total){
        int n=0;
        for(int row=0;row<8;row++)for(int col=0;col<8;col++){
            if(!(row&1) && (col&1))continue;
            int at=pitch*(y+4*row+2)+4*(x+4*col+2);
            int slope=n<clear?8:n<total?3:0;
            for(int d=-1;d<=1;d++){
                int k=at+4*d;
                a[k]=uint8_t(96+d*slope);
                b[k]=uint8_t(a[k]-(n<clear?6:n<total?2:0));
                a[k+1]=b[k+1]=a[k+2]=b[k+2]=0;
            }
            n++;
        }
        return project.color_conflict(j,x,y,3.f/32,0);
    };
    if(!blocked(15,48) || !blocked(16,31) || blocked(16,32) || blocked(24,24))return false;
    // tx=1 on the half-motion quarter grid means +8 real pixels.
    auto set=[&](int shift){
        for(int r=0;r<rows;r++)for(int c=0;c<W;c++){
            int k=pitch*r+4*c;
            a[k]=uint8_t(c*11);b[k]=uint8_t((c-shift)*11);
            a[k+1]=b[k+1]=a[k+2]=b[k+2]=0;
            a[k+3]=255;b[k+3]=0;
        }
    };
    set(0);
    if(!project.color_conflict(j,x,y,1,0))return false;
    // Partial support, clipped rows and rebased buffers cannot veto.
    if(project.color_conflict(j,0,y,.1f,0))return false;
    if(project.color_conflict(j,0,y,1,0))return false;
    if(project.color_conflict(j,x,H-16,1,0))return false;
    Job window=j;
    window.first_row=32;
    if(project.color_conflict(window,x,y,1,0))return false;
    // All 16 luma taps vote for +8. A shallow ramp just clears
    // acceptance. A steeper one has enough margin to stand alone.
    auto vote=[&](int mode,int slope){
        for(int r=0;r<rows/4;r++)for(int c=0;c<qw;c++){
            state.g[0].y[r][edge+c]=uint8_t(c*slope);
            state.g[1].y[r][edge+c]=uint8_t((c-2)*slope);
        }
        for(auto& row:state.coarse)for(auto& site:row)site={8,0,0};
        Job test=j;
        test.mode=mode;
        float dx,dy;
        return project.secondary(test,x,y,dx,dy) && dx==8 && dy==0;
    };
    if(!vote(69,1) || vote(70,1) || !vote(70,4))return false;
    set(8);
    return !project.color_conflict(j,x,y,1,0) && vote(70,1);
}

// With a spatially varying camera, the tile origin can suggest the
// wrong surface. Only alter paint, never the donor or component masks.
bool fragment(){
    Foreground::Sway fit{&f,j};
    constexpr int u=14,v=10,r=v/4,c=u/4;
    for(int y=0;y<rows/4;y++)for(int x=0;x<qw;x++){
        state.g[0].y[y][edge+x]=uint8_t(11*x);
        state.g[1].y[y][edge+x]=uint8_t(11*(x-2));
    }
    fit.projected=true;
    fit.vx[1]=-4*16;
    // Zero at the tile origin, eight real pixels at the cell.
    for(int y=r;y<=r+1;y++)for(int x=c;x<=c+1;x++){
        f.fwd_y[y][x]=f.bwd_y[y][x]=0;
        f.fwd_x[y][x]=32*(x-c);
        f.bwd_x[y][x]=-32*(x-c);
    }
    auto veto=[&]{return fit.local_camera_wins(u,v,fit.visibility(u,v,1),1);};
    if(fit.camera_wins(u,v,fit.visibility(u,v,1)) || !veto())return false;
    fit.projected=false;
    if(veto())return false;
    fit.projected=true;
    fit.vx[1]=0;
    if(veto())return false;
    fit.vx[1]=16;
    if(veto())return false;
    fit.vx[1]=-4*16;
    fit.area[1]=Foreground::Sway::max_pts+1;
    if(veto())return false;
    fit.area[1]=Foreground::Sway::max_pts;
    if(!veto())return false;
    fit.vx[1]=8*16;
    if(veto())return false;
    fit.vx[1]=-4*16;
    static fixed::Overlay overlay{};
    auto& bits=overlay.part[r][c/fixed::Overlay::width].value[(u/2)%(2*fixed::Overlay::width)];
    bits=1u<<((v*8&28)+((u*2)&3));
    fit.overlay=&overlay;
    if(veto())return false;
    fit.overlay=nullptr;
    f.comp[v][u]=1;
    f.mask[v][u]=3;
    Foreground::Sway::tiles(&fit,r,0);
    if(f.u.s.b[v][u] || f.mask[v][u]!=3 || f.comp[v][u]!=1)return false;
    fit.confirmed[1]=true;
    Foreground::Sway::tiles(&fit,r,0);
    return f.tile_fg[r][c]==1 && f.mask[v][u]==3 && f.u.s.a[v][u]==255;
}

// The local median joins two unrelated trajectories. A supported
// corner motion has to explain the tile as well as its own neighbors.
bool corners(){
    static Plans plans{};
    constexpr int i=5,r=2;
    for(int y=0;y<rows;y++)for(int x=0;x<W;x++){
        int k=pitch*y+4*x;
        for(int c=0;c<3;c++){
            a[k+c]=uint8_t(x*29+y*37+c*11);
            b[k+c]=uint8_t((x+20)*29+(y-2)*37+c*11);
        }
        a[k+3]=b[k+3]=255;
    }
    auto& p=plans.p[r][i];
    p={{-4,1,0},{14,1,0},false,false,false};
    auto& m=plans.middle;
    m.corner[r][i]={-22,1,0};
    m.corner[r][i+1]={-19,2,0};
    m.corner[r+1][i]={-22,3,0};
    m.corner[r+1][i+1]={-19,2,0};
    Move pick{};
    auto use=[&]{return supported_corners(j,plans,i,r,pick);};
    if(!use() || pick.x!=-20 || pick.y!=2)return false;
    Job window=j;
    window.first_row=32;window.a+=32*pitch;window.b+=32*pitch;
    if(!supported_corners(window,plans,i,r,pick))return false;
    plans.p[r][0]=p;
    for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++)
        m.corner[r+dy][dx]=m.corner[r+dy][i+dx];
    if(supported_corners(j,plans,0,r,pick))return false;
    m.screened[r][i]=true;if(use())return false;
    m.screened[r][i]=false;
    p.dual=true;if(use())return false;
    p.dual=false;
    p.layers=true;if(use())return false;
    p.layers=false;
    p.bracket=true;if(use())return false;
    p.bracket=false;
    p.main.cost=1;if(use())return false;
    p.main.cost=0;
    p.second=pick;if(use())return false;
    p.second={14,1,0};
    m.corner[r][i].x=-32;if(use())return false;
    m.corner[r][i].x=-22;
    std::memcpy(b,a,sizeof(b));
    return !use();
}

// A repeated fence can keep a thin edge in nearly the same place at
// both endpoints. Changing the next parallel rail is evidence against
// the optional stationary stroke. An unchanged pair is ambiguous.
bool repeated_edges(){
    using Fit=Foreground::Sway;
    using Overlay=fixed::Overlay;
    static Overlay overlay{};
    std::memset(static_cast<void*>(&f),0,sizeof(f));
    Fit s{&f,j};
    s.overlay=&overlay;
    s.confirmed[1]=true;
    const int u=8,v=12;
    auto trial=[&](int axis,int polarity,int distance,int shift,int strength,
                   int mask,bool held,bool reverse,bool broken){
        std::memset(state.g,120,sizeof(state.g));
        auto rail=[&](int offset,int line,int first,int second){
            int x=2*u+(axis?line:offset),y=2*v+(axis?offset:line);
            state.g[0].y[y][edge+x]=uint8_t(120+first);
            state.g[1].y[y][edge+x]=uint8_t(120+second);
        };
        for(int line:{0,1,2,3}){
            rail(0,line,polarity*strength,polarity*strength);
            if(distance && (!broken || line<2)){
                int sign=reverse?-polarity:polarity;
                rail(distance,line,sign*32,sign*(32+shift));
            }
        }
        f.mask[v][u]=uint8_t(mask);
        f.comp[v][u]=mask==1?0:1;
        int x=u*8,y=v*8;
        auto& word=overlay.part[y/32][x/(32*Overlay::width)].value[(x/16)%(2*Overlay::width)];
        word=held?1u<<((y&28)+((x>>2)&3)):0;
        Fit::tiles(&s,v/4,0);
        const bool repeated=distance && diff(0,distance)<=4 && shift>12 && !reverse && !broken;
        if(repeated!=s.repeated_ridge(u,v))return false;
        int cue=strength>=56?Foreground::stroke|Foreground::strong:Foreground::stroke;
        if(repeated && !held && mask==1 && strength<56)cue=0;
        return f.tile_fg[v/4][u/4]==Foreground::screened && f.u.s.b[v][u]==(mask|cue);
    };
    for(int axis:{0,1})for(int sign:{-1,1})for(int d:{-4,-3,-2,2,3,4}){
        for(int shift:{0,12,13})for(int mask:{1,2,3})
            if(!trial(axis,sign,d,shift,40,mask,false,false,false))return false;
        if(!trial(axis,sign,d,16,56,1,false,false,false) ||
           !trial(axis,sign,d,16,40,1,true,false,false) ||
           !trial(axis,sign,d,16,40,1,false,true,false) ||
           !trial(axis,sign,d,16,40,1,false,false,true))return false;
    }
    if(!trial(0,1,0,16,40,1,false,false,false) ||
       !trial(1,-1,5,16,40,2,false,false,false))return false;
    std::memset(state.g,120,sizeof(state.g));
    for(int x:{0,ew-1})for(int y:{0,eh-1})if(s.repeated_ridge(x,y))return false;
    return true;
}

// Adjacent cells share neither coverage nor guard flags. Exercise
// a full tile and the short final tile in a rebased window, with
// different destinations for every requested phase.
bool cell_masks(){
    alignas(128) static uint8_t out[3][32*pitch];
    std::memset(a,80,sizeof(a));
    std::memset(b,84,sizeof(b));
    Job window{&state,a,b,out[0],0,70,2,false};
    window.later[0]=out[1];window.later[1]=out[2];
    const uint8_t kinds[]={0,1,2,3,Foreground::recovered,
        1|Foreground::guard,2|Foreground::guard|Foreground::strong,0};
    for(int row:{0,ny-1})for(int count:{1,2,3})for(bool screen:{false,true}){
        std::memset(static_cast<void*>(&f),0,sizeof(f));
        std::memset(out,33,sizeof(out));
        window.first_row=row*32;
        int lines=low(32,H-window.first_row);
        f.active=true;
        f.tile_fg[row][0]=screen?Foreground::screened:1;
        auto& coverage=screen?f.u.s.b:f.mask;
        for(int r=0;r<lines/8;r++)for(int c=0;c<4;c++)
            coverage[row*4+r][c]=kinds[(c+3*r+count)&7];
        f.paint<Project::Offset>(window,nullptr,count,row*(nx/group));
        for(int k=0;k<3;k++)for(int y=0;y<32;y++)for(int x=0;x<32;x++){
            int code=(x/8+3*(y/8)+count)&7;
            int want=k<count && y<lines && code>=1 && code<=3?
                80+(4*(k+1)+(count+1)/2)/(count+1):33;
            for(int i=0;i<4;i++)if(out[k][pitch*y+4*x+i]!=want)return false;
        }
    }
    return true;
}

// On an apparent stationary rim or border, require paired camera motion,
// a changing central ridge and both extra ridges in just one view.
bool gratings(){
    using Fit=Foreground::Sway;
    using Overlay=fixed::Overlay;
    static Overlay overlay{};
    std::memset(static_cast<void*>(&f),0,sizeof(f));
    std::memset(state.g,120,sizeof(state.g));
    Fit s{&f,j};
    s.overlay=&overlay;
    s.confirmed[1]=true;
    const int u=8,v=12,tx=u/4,ty=v/4;
    const int x=u*8,y=v*8;
    auto& word=overlay.part[y/32][x/(32*Overlay::width)].value[(x/16)%(2*Overlay::width)];
    for(int axis:{0,1})for(int dir:{-1,1})for(int d:{-2,2})for(int polarity:{-1,1}){
        auto trial=[&](int speed,int reverse,int change,int broken,int mask,bool held,int strength){
            for(int row=y-16;row<y+24;row++){
                std::memset(a+pitch*row+4*(x-16),48,160);
                std::memset(b+pitch*row+4*(x-16),144,160);
            }
            for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++){
                f.fwd_x[ty+dy][tx+dx]=axis?0:dir*speed;
                f.fwd_y[ty+dy][tx+dx]=axis?dir*speed:0;
                f.bwd_x[ty+dy][tx+dx]=axis?0:-dir*reverse;
                f.bwd_y[ty+dy][tx+dx]=axis?-dir*reverse:0;
            }
            for(int row=0;row<8;row++){
                int off=(y+row)*pitch+x*4;
                int shift=16*dir*(axis?pitch:4);
                std::memset(b+off+shift,48,32);
                std::memset(a+off-shift,144,32);
            }
            for(int k=0;k<2;k++)for(int line=0;line<4;line++){
                auto rail=[&](int shift,int delta){
                    int col=2*u+(axis?line:shift),row=2*v+(axis?shift:line);
                    state.g[k].y[row][edge+col]=uint8_t(120+polarity*delta);
                };
                rail(0,strength+(k?change:0));
                if(broken==1 && line==2)rail(0,0);
                bool visible=k==(dir>0);
                rail(d,visible || (broken==2 && line==0)?24:0);
                rail(2*d,visible && !(broken==3 && line==3)?24:0);
            }
            f.mask[v][u]=uint8_t(mask);
            f.comp[v][u]=mask==1?0:1;
            word=held?1u<<((y&28)+((x>>2)&3)):0;
            Fit::tiles(&s,ty,0);
            bool match=speed>=32 && reverse>=32 && change>=8 && !broken;
            if(match!=s.grating(u,v))return false;
            int cue=Foreground::stroke|(strength>=56?Foreground::strong:0);
            if(match && !held && mask<=2 && strength>=56)cue=0;
            if(f.tile_fg[ty][tx]!=Foreground::screened || f.u.s.b[v][u]!=(mask|cue))return false;
            if(!cue){
                for(int row=0;row<8;row++)std::memset(b+(y+row)*pitch+x*4,48,32);
                Fit::tiles(&s,ty,0);
                if(f.u.s.b[v][u]!=(mask|Foreground::stroke|Foreground::strong))return false;
            }
            return true;
        };
        if(!trial(32,32,8,0,2,false,56) || !trial(32,32,8,0,2,true,56))return false;
        if(!trial(31,32,8,0,2,false,56) || !trial(32,31,8,0,2,false,56))return false;
        if(!trial(32,-32,8,0,2,false,56) || !trial(32,32,8,0,2,false,32))return false;
        for(int change:{0,7})if(!trial(32,32,change,0,2,false,56))return false;
        for(int mask:{1,3})if(!trial(32,32,8,0,mask,false,56))return false;
        for(int broken:{1,2,3})if(!trial(32,32,8,broken,2,false,56))return false;
        for(auto& g:state.g)for(int i=-4;i<5;i++)
            std::memset(&g.y[2*v+i][edge+2*u-4],120,9);
    }
    return true;
}

// The central source samples can end on the last scanline of a
// mapped window. Both displaced neighborhoods fit one row above.
bool edge_donors(){
    constexpr int u=12,v=rows/8-1,x=8*u,y=8*v;
    for(int i=0;i<=ny;i++)for(int k=0;k<=nx;k++){
        f.fwd_x[i][k]=32;f.bwd_x[i][k]=-32;
        f.fwd_y[i][k]=f.bwd_y[i][k]=-16;
    }
    auto verified=[&](int n){
        std::memset(a,48,sizeof(a));std::memset(b,144,sizeof(b));
        for(int i=0;i<n;i++){
            int at=(y-8+2*(i/4)+1)*pitch+4*(x+2*(i%4)+1);
            std::memset(a+at-64,144,3);
            std::memset(b+at+64,48,3);
        }
        Foreground::Sway s{&f,j};
        return s.moving_grating(u,v);
    };
    if(verified(8) || !verified(9))return false;
    Foreground::Sway s{&f,j};
    if(s.moving_grating(0,v) || s.moving_grating(ew-1,v) || s.moving_grating(u,0))return false;
    Job window=j;window.first_row=32;
    Foreground::Sway local{&f,window};
    return !local.moving_grating(u,v);
}

// An object whose endpoints agree can lie more than 32 levels
// from each competing midpoint donor. The two donors also have
// to disagree with the object in opposite directions.
bool crossed_donors(){
    using Fit=Foreground::Sway;
    std::memset(static_cast<void*>(&f),0,sizeof(f));
    Fit s{&f,j};s.projected=true;
    constexpr int u=12,v=10,x=2*u,y=2*v;
    for(int i=0;i<2;i++)for(int k=0;k<2;k++){
        f.fwd_x[v/4+i][u/4+k]=32;
        f.bwd_x[v/4+i][u/4+k]=-32;
    }
    s.vx[1]=64;
    auto trial=[&](int a0,int b0,int early,int late,int a1,int b1){
        uint8_t* aa=state.g[0].y[y]+edge+x;uint8_t* bb=state.g[1].y[y]+edge+x;
        for(int col=-6;col<=6;col++){
            aa[col]=0;bb[col]=200;
            state.g[0].y[y+1][edge+x+col]=0;
            state.g[1].y[y+1][edge+x+col]=200;
        }
        aa[0]=a0;bb[0]=b0;aa[-2]=early;bb[2]=late;
        aa[-1]=a1;bb[1]=b1;
        for(int i=0;i<2;i++)for(int k=0;k<2;k++){
            auto& a=state.g[0].y[y+i];auto& b=state.g[1].y[y+i];
            b[edge+x+k+4]=a[edge+x+k];a[edge+x+k-4]=b[edge+x+k];
        }
        int cost=s.visibility(u,v,1);
        return s.local_camera_wins(u,v,cost,1);
    };
    return !trial(100,100,68,132,100,100) && !trial(100,100,132,68,100,100) &&
        trial(100,100,69,132,100,100) && trial(100,100,68,131,100,100) &&
        trial(100,100,135,230,100,100) && trial(100,113,50,170,113,100) &&
        trial(100,100,68,132,113,100) && trial(100,100,68,132,100,113);
}

// Compare packed runs with a direct 8-connected, one-cell-at-a-time
// reference. Include seed-only cells, diagonal and word continuity,
// completely full label rows, overflow and a late join after overflow.
bool neighbors(){
    static Foreground ref{};
    unsigned z=4132459;
    auto byte=[&](){z=z*1664525u+1013904223u;return z>>24;};
    for(unsigned density:{0u,1u,32u,128u,224u,256u,257u,258u,259u}){
        std::memset(static_cast<void*>(&f),0,sizeof(f));
        std::memset(static_cast<void*>(&ref),0,sizeof(ref));
        std::memset(f.u.labels,0xff,sizeof(f.u.labels));
        uint16_t next=1;
        for(int v=0;v<eh;v++)for(int u=0;u<ew;u++){
            bool occupied = density==257 ? !((u|v)&1) :
                            density==258 ? (v==eh-4 || !((u|v)&1)) :
                            density==259 ? ((u+v)%11<3) : byte()<density;
            int seed=byte()&1;
            f.mask[v][u]=uint8_t(occupied+2*seed);
            if(!occupied)continue;
            uint16_t root=0;
            auto use=[&](int y,int x){
                if(y<0 || x<0 || x>=ew)return;
                uint16_t label=ref.u.labels[y][x];
                if(!label)return;
                if(root)ref.uf_union(root,label);
                root=ref.uf_find(label);
            };
            use(v-1,u-1);use(v-1,u);use(v-1,u+1);use(v,u-1);
            if(!root){
                if(next<Foreground::max_labels){
                    root=next++;
                    ref.uf_parent[root]=root;
                }else root=Foreground::max_labels-1;
            }
            ref.u.labels[v][u]=root;
            ref.uf_size[root]++;ref.uf_seeds[root]+=seed;
        }
        if(f.label_runs()!=next)return false;
        for(uint16_t i=1;i<next;i++){
            int r=f.uf_find(i);
            if(r!=ref.uf_find(i) || f.uf_size[r]!=ref.uf_size[r] ||
               f.uf_seeds[r]!=ref.uf_seeds[r])return false;
        }
        for(int v=0;v<eh;v++){
            bool ok=true;
            int p=0;
            f.each_run(v,[&](int x,int end,uint16_t label){
                if(x<p || x>=end || end>ew || !label || label>=next){ok=false;return;}
                for(;p<x;p++)if(ref.u.labels[v][p])ok=false;
                for(;p<end;p++)if(f.uf_find(label)!=ref.uf_find(ref.u.labels[v][p]))ok=false;
            });
            for(;p<ew;p++)if(ref.u.labels[v][p])ok=false;
            if(!ok)return false;
        }
    }
    return true;
}

bool interior_samples(){
    using S=Foreground::Sway;
    auto& grid=state.g[0];
    for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)
        grid.y[y][edge+x]=uint8_t((x+113)*(y+17)+y*19);
    for(int x:{2,qw/2,qw-3})for(int y:{2,qh/2,qh-3})
        for(int u=-8;u<=8;u++)for(int v=-8;v<=8;v++){
            int ref=Foreground::samp_q(grid,16*x+2*u,16*y+2*v);
            if(S::Shift(u,v).read(grid,x,y)!=ref)return false;
        }
    for(int x:{0,qw/2,qw-2})for(int y:{0,qh/2,qh-2})
        for(int u=0;u<16;u++)for(int v=0;v<16;v++){
            int i=16*x+u,j=16*y+v;
            if(S::interior(grid,i,j)!=Foreground::samp_q(grid,i,j))return false;
        }
    return true;
}

// A slow reference scans to the first endpoint before checking
// intermediate residuals. A noisy endpoint itself stays eligible.
bool bridge_rays(){
    static Eighth e{};
    static uint8_t expected[eh][ew];
    unsigned z=3569;
    auto byte=[&](){z=z*1664525u+1013904223u;return z>>24;};
    for(int trial=0;trial<8;trial++){
        std::memset(expected,0,sizeof(expected));std::memset(f.comp,0,sizeof(f.comp));
        for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
            f.mask[y][x]=byte()<32;
            f.u.s.b[y][x]=uint8_t((trial&1)?6:(byte()&135));
            e.y[y][128+x]=uint8_t(byte()&63);
        }
        for(int i=0;i<64;i++)for(bool down:{true,false}){
            int u=1+int(byte())%(ew-2),v=1+int(byte())%(eh-2);
            f.mask[v][u]=1;f.mask[v+int(down)][u+int(!down)]=0;
            if(down)Foreground::bridge<true>(f,f.comp,e,v,u);
            else Foreground::bridge<false>(f,f.comp,e,v,u);
            for(int sl=-3;sl<=3;sl++){
                auto col=[&](int k){return u+(down?Foreground::drift(sl,k):k);};
                auto row=[&](int k){return v+(down?k:Foreground::drift(sl,k));};
                for(int d=2;d<=(down?16:8);d++){
                    int x=col(d),y=row(d);
                    if(x<=0 || x>=ew-1 || y<=0 || y>=eh-1)break;
                    if(!f.mask[y][x])continue;
                    bool valid=true;
                    int ref=(e.row(v)[u]+e.row(y)[x]+1)>>1;
                    for(int k=1;k<d;k++){
                        if((f.u.s.b[row(k)][col(k)]&127)>6 || diff(e.row(row(k))[col(k)],ref)>26)
                            valid=false;
                    }
                    if(valid)for(int k=1;k<d;k++)expected[row(k)][col(k)]=1;
                    break;
                }
            }
        }
        if(std::memcmp(expected,f.comp,sizeof(expected)))return false;
    }
    return true;
}

// The first coarse pass uses the same screen edges as the final
// dense fit. Compare all four normal equations before solving.
bool early_stencil(){
    static Eighth levels[2];
    alignas(128) static uint8_t bits[ny*Bank::Stencil::line];
    unsigned z=12345;
    auto byte=[&](){z=z*1664525u+1013904223u;return uint8_t(z>>24);};
    for(int y=0;y<qh;y++)for(int x=0;x<qw;x++){
        auto p=byte();
        state.g[0].y[y][x+edge]=p;
        state.g[1].y[y][x+edge]=(x/16)%3?p:byte();
    }
    for(auto& e:levels)for(auto& r:e.y)for(auto& val:r)val=byte();
    Bank::Stencil mask{state,bits};
    for(int k=0;k<ny;k++)Bank::Stencil::build(&mask,k,0);
    for(int iteration:{1,4,6,9}){
        Bank motion{-12,16,1,1.75f};
        Bank::Fit plain{j,motion,levels};plain.iteration=iteration;
        Bank::Fit fast=plain;fast.fixed=bits;
        auto fn=iteration<Bank::early?Bank::update<true,true>:Bank::update<false,true>;
        for(int k=0;k<Bank::jobs;k++){
            fn(&plain,k,0);fn(&fast,k,0);
            if(std::memcmp(&plain.part[k],&fast.part[k],sizeof(Bank::Eq)))return false;
        }
    }
    return true;
}
// Compare the early rejection to the original eight probes, including
// clipped tiles, unobservable local motion, flat ties and twists.
bool clipped_votes(){
    static State local{};
    Job job{&local,a,b,nullptr,0,70,2,false};
    View view{};
    Project proj{view};
    unsigned z=0x2075ad;
    auto byte=[&](){z=z*1664525u+1013904223u;return int(z>>24);};
    for(int y=0;y<qh;y++)for(int x=0;x<qw;x++){
        local.g[0].y[y][edge+x]=uint8_t(byte());
        local.g[1].y[y][edge+x]=uint8_t(byte());
    }
    int wins=0;
    auto test=[&](int x,int y,int dx,int dy){
        Plan plan{};
        plan.main.x=dx;plan.main.y=dy;
        auto& l=local.g[job.src&1];
        auto& r=local.g[(job.src+1)&1];
        int tested=0;
        float cost=0,fit=0,still=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            float m,n;
            View::symmetric(view.model,Project::coord(4*u+2-W/2),Project::coord(4*v+2-H/2),m,n);
            if(!View::inside(u,v,m*.125f,n*.125f))continue;
            cost+=View::cap(View::error(l,r,u,v,m*.125f,n*.125f));
            fit+=View::cap(View::error(l,r,u,v,dx*.125f,dy*.125f));
            still+=View::cap(float(diff(l.row(v)[u],r.row(v)[u])));
            ++tested;
        }
        bool allowed=tested>=3 && cost<.55f*fit && cost<.45f*still;
        wins+=allowed;
        return proj.use(job,plan,x,y)==allowed;
    };
    for(int i=0;i<1024;i++){
        job.src=i&1;view.model.twist=i&2;
        for(int j=0;j<6;j++)view.model.p[j]=float(byte()-128)*(j<2?1.5f:.5f);
        int x=(i&4)?32*(byte()%nx):i&8?W-32:0;
        int y=(i&16)?32*(byte()%ny):i&32?(ny-1)*32:0;
        if(!test(x,y,byte()-128,byte()-128))return false;
    }
    // Cover the generic vote after both specialized families. Include
    // clipped windows, oblique axes and extra curvature coefficients.
    for(int i=0;i<512;i++){
        job.src=i&1;
        view.model={};
        auto& m=view.model;
        for(int j=0;j<8;j++)m.p[j]=float(byte()-128)*(j<2?1.25f:j<4?.125f:.5f);
        m.shape=static_cast<View::Model::Shape>((i/2)%6);
        m.oblique=(i&16)!=0;m.twist=(i&32)!=0;m.rim=(i&64)!=0;
        if(m.twist && (i&128)){
            m.p[3]*=.03125f;m.p[4]*=.25f;m.p[5]*=.25f;
        }
        m.calibrate();
        int x=(i&4)?32*(byte()%nx):i&8?W-32:0;
        int y=(i&256)?32*(byte()%ny):i&2?(ny-1)*32:0;
        int dx=byte()-128,dy=byte()-128;
        if(!test(x,y,dx,dy))return false;
    }
    view.model={};
    view.model.p[0]=8;
    for(int y=0;y<qh;y++)for(int x=2;x<qw;x++)
        local.g[1].y[y][edge+x]=local.g[0].y[y][edge+x-2];
    job.src=0;
    for(int i=0;i<64;i++)if(!test(64,64,i-32,(i&7)-4))return false;
    std::memset(local.g,32,sizeof(local.g));
    return wins>0 && !proj.use(job,Plan{},32,32) && test(0,0,17,-33);
}

// Drive the collector with stored rows, then independently count
// interior support and visit every retained cell in raster order.
// Two labels can refer to one component. One is always discarded.
bool ordered_runs(){
    using F=Foreground;
    F::BandCtx ctx{&f,nullptr,nullptr,{}};
    static uint8_t ids[eh][ew];
    for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)
        state.g[0].y[y][edge+x]=uint8_t((x*43+y*73+x*y)%256);
    for(int y=0;y<=ny;y++)for(int x=0;x<=nx;x++){
        f.fwd_x[y][x]=x-41;f.fwd_y[y][x]=15-y;
    }
    for(int id=1;id<=10;id++)f.uf_keep[id]=uint8_t(id==10?0:id==9?1:id);
    for(int layout : {0,1,2}){
        std::memset(ids,0,sizeof(ids));
        std::memset(f.u.labels,0,sizeof(f.u.labels));
        int total=0,area[9]{},solid[9]{},ordinal[9]{},points[9]{},speed[9]{};
        for(int y=0;y<eh;y++){
            int at=0;
            auto add=[&](int x,int end,int label){
                f.u.labels[y][at++]=uint16_t(x+(end<<8));
                f.u.labels[y][at++]=uint16_t(label);
                int c=f.uf_keep[label];
                if(!c)return;
                for(int i=x;i<end;i++){
                    ids[y][i]=uint8_t(c);total++;
                    area[c]+=i>0 && y>0 && i+1<ew && y+1<eh;
                }
            };
            if(!layout)add(0,ew,1);
            else if(layout==1){
                add(0,1,1);add(5,8,2);add(13,ew-5,(y%10)+1);add(ew-1,ew,2);
            }else{
                for(int x=0;x<ew;x+=2)add(x,x+1,1+((x/2+y)%10));
            }
        }
        Foreground::Sway fit{&f,j};
        if(fit.assign()!=total || std::memcmp(ids,f.comp,sizeof(ids)))return false;
        for(int k=F::jobs;k-->0;)F::classify_band(&ctx,k,0);
        fit.collect(F::max_comps);
        for(int y=1;y<eh-1;y++)for(int x=1;x<ew-1;x++){
            int c=ids[y][x];
            if(!c)continue;
            solid[c]+=f.mask[y][x]==3;
            if(ordinal[c]++%high(1,area[c]/64) || points[c]==64)continue;
            int u=0,v=0,best=-1,index=points[c]++;
            for(int py=2*y;py<2*y+2;py++)for(int px=2*x;px<2*x+2;px++){
                const auto& g=state.g[0];
                int d=diff(g.row(py)[px+1],g.row(py)[px-1])+diff(g.row(py+1)[px],g.row(py-1)[px]);
                if(d>best){best=d;u=px;v=py;}
            }
            if(fit.pt_u[c][index]!=u || fit.pt_v[c][index]!=v)return false;
            speed[c]+=(diff(x/4,41)+diff(y/4,15))/2;
        }
        for(int c=1;c<=8;c++)if(fit.pt_n[c]!=points[c] || fit.area[c]!=area[c] ||
                                 fit.core[c]!=solid[c] || fit.speed[c]!=speed[c])return false;
    }
    return true;
}

bool direct_turn(){
    View seed;
    seed.valid=seed.continuity=true;
    seed.ratio=.50f;seed.relative=.65f;
    auto& p=seed.model.p;
    p[0]=-W*.02f;p[3]=W*.002f;p[4]=-W*.02f;
    if(!Work::centered(seed) || seed.model.shape!=View::Model::General ||
       p[3]!=W*.002f)return false;
    View alias=seed;
    if(!Work::same_center(alias,p))return false;
    alias.model.p[7]=.25f;
    if(!Work::centered(alias) || Work::same_center(alias,p))return false;
    alias=seed;
    alias.model.oblique=true;
    if(Work::same_center(alias,p))return false;
    alias=seed;
    alias.model.p[1]=-.25f;
    alias.model.p[2]=1.f;
    alias.model.p[7]=.75f;
    if(!Work::centered(alias))return false;
    alias.model.p[7]=1.f;
    if(Work::centered(alias))return false;
    alias=seed;
    alias.model.p[4]=-p[4];
    if(Work::centered(alias))return false;
    alias=seed;
    alias.model.p[6]=p[4];
    if(Work::centered(alias))return false;
    alias=seed;
    alias.model.p[3]=W*.01f;
    if(Work::centered(alias))return false;
    for(int i=0;i<6;i++)for(int sign:{-1,1}){
        View edge=seed;
        float limit=i<2?float(W/12):i==2?W*.02f:i==3?W*.0125f:W*.08f;
        edge.model.p[i]=(limit+1)*sign;
        if(Work::centered(edge))return false;
    }
    for(int i=0;i<5;i++){
        View v=seed;
        if(i==0)v.translation=true;
        if(i==1)v.paired=true;
        if(i==2)v.partial=true;
        if(i==3)v.model.twist=true;
        if(i==4)v.continuity=false;
        if(Work::centered(v))return false;
    }
    View trial=seed;
    trial.model.twist=true;trial.ratio=.40f;trial.relative=.60f;
    if(!Work::resolved_turn(seed,trial))return false;
    trial.relative=.65f;
    if(Work::resolved_turn(seed,trial))return false;
    trial.ratio=.45f;trial.relative=.60f;
    if(Work::resolved_turn(seed,trial))return false;
    if(!Work::matching_turn(seed,trial))return false;
    trial.model.p[0]+=3;
    if(Work::matching_turn(seed,trial))return false;
    trial.model=seed.model;
    trial.model.twist=true;trial.model.p[3]+=6;
    if(Work::matching_turn(seed,trial))return false;
    trial.model=seed.model;
    trial.model.twist=true;
    trial.ratio=.48f;
    if(Work::matching_turn(seed,trial))return false;
    trial.ratio=.43f;
    if(Work::matching_turn(seed,trial))return false;
    trial.ratio=.45f;trial.partial=true;
    if(Work::matching_turn(seed,trial))return false;
    trial.partial=false;
    trial.ratio=.20f;trial.relative=.35f;
    if(Work::resolved_turn(seed,trial))return false;
    seed.ratio=.40f;seed.relative=.60f;
    return Work::resolved_turn(seed,trial);
}

// Score every reachable half-pixel offset against the original
// bilinear samples, including both lane tails and the far edges.
bool packed_shifts(){
    Job job{&state,a,b,nullptr,0,70,2,false};
    Foreground::Sway fit{&f,job};
    auto& ga=state.g[0];
    auto& gb=state.g[1];
    uint8_t from[Foreground::Sway::max_pts];
    unsigned z=0x3c68591;
    auto next=[&](){z=z*1664525u+1013904223u;return z>>8;};
    for(int k=0;k<Foreground::Sway::max_pts;k++){
        int x=k<4?(k&1?qw-3:2):2+next()%(qw-4);
        int y=k<4?(k&2?qh-3:2):2+next()%(qh-4);
        fit.pt_u[1][k]=uint16_t(x);
        fit.pt_v[1][k]=uint16_t(y);
        ga.y[y][edge+x]=uint8_t(next());
        for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++)
            gb.y[y+j][edge+x+i]=uint8_t(k<2?255:next());
    }
    for(int k=0;k<Foreground::Sway::max_pts;k++)
        from[k]=ga.row(fit.pt_v[1][k])[fit.pt_u[1][k]];
    for(int n:{64,4,31,32,33,63}){
#ifdef __hexagon__
        Foreground::Sway::Neighborhood patch;
        patch.prepare(fit,1,from,n);
#endif
        for(int dx=-8;dx<=8;dx++)for(int dy=-8;dy<=8;dy++){
            Foreground::Sway::Shift ref(dx,dy);
            int expected=0;
            for(int k=0;k<n;k++){
                int x=fit.pt_u[1][k],y=fit.pt_v[1][k];
                int value=ref.read(gb,x,y);
                int u=diff(dx,0),v=diff(dy,0),x1=x+(dx<0?-1:1),y1=y+(dy<0?-1:1);
                auto row=[&](int j){return (8-u)*gb.row(j)[x]+u*gb.row(j)[x1];};
                if(value!=((8-v)*row(y)+v*row(y1)+32)/64)return false;
                expected+=diff(value,from[k]);
            }
#ifdef __hexagon__
            if(patch.cost(dx,dy,n)!=expected)return false;
#else
            if(expected<0 || expected>255*n)return false;
#endif
        }
    }
    return true;
}


// A moving background translates 256 pixels. Its midpoint proves
// the same endpoint match even though a few luma probes are obscured.
bool distant_votes(){
    constexpr int x=320,y=64;
    View view{};
    view.valid=view.guide=true;
    view.model.p[0]=256;
    Project project{view};
    Plan plan{};
    memset(f.mask,0,sizeof(f.mask));
    f.active=false;
    auto fill=[](int u){return (u/256)&1?14:0;};
    for(int v=0;v<rows;v++)for(int u=0;u<W;u++)for(int c=0;c<3;c++){
        int i=v*pitch+4*u+c;
        a[i]=uint8_t(fill(u));
        b[i]=uint8_t(14-fill(u));
    }
    for(int v=0;v<rows/4;v++)for(int u=0;u<qw;u++){
        state.g[0].y[v][edge+u]=uint8_t(fill(4*u));
        state.g[1].y[v][edge+u]=uint8_t(14-fill(4*u));
    }
    Job job{&state,a,b,nullptr,0,70,2,false};
    auto vote=[&](int col){return project.confirm_edge(job,plan,f,col,y);};
    if(vote(x))return false;
    for(int v=y/4+2;v<y/4+8;v+=4)for(int u=x/4+1;u<x/4+4;u+=2){
        state.g[0].y[v][edge+u-32]=14;
        f.mask[v>>1][(u-32)>>1]=2;
    }
    if(project.use(job,plan,x,y) || !vote(x))return false;
    auto& corner=f.mask[y/8+1][(x/4+1-32)/2];
    corner=0;
    if(vote(x))return false;
    corner=2;
    f.mask[y/8][x/8]=2;
    if(vote(x))return false;
    f.mask[y/8][x/8]=0;
    for(bool* flag:{&plan.dual,&plan.layers,&plan.bracket,&view.translation}){
        *flag=true;
        if(vote(x))return false;
        *flag=false;
    }
    // An independent object can corrupt the central footprint.
    for(int v=y;v<y+32;v++)for(int u=x+128;u<x+160;u++)
        for(int c=0;c<3;c++)b[v*pitch+4*u+c]=14;
    if(vote(x))return false;

    // At the corner the two paths have no shared observations.
    // A stationary alternative only costs 42 summed RGB levels.
    memset(f.mask,2,sizeof(f.mask));
    plan.main.x=-40;
    if(vote(0))return false;
    // Now both disjoint paths individually beat the stationary fit.
    for(int v=y;v<y+32;v++)for(int u=0;u<32;u++){
        memset(b+v*pitch+4*u,22,4);
        memset(a+v*pitch+4*(u+40),14,4);
    }
    if(!vote(0))return false;
    static fixed::Overlay graphic{};
    project.overlay=&graphic;
    auto& mark=graphic.part[y/32][0].value[1];
    mark=1;
    if(vote(0))return false;
    mark=0;
    if(!vote(0))return false;
    project.overlay=nullptr;
    for(int v=y;v<y+32;v++)for(int u=0;u<32;u++){
        memset(b+v*pitch+4*u,14,4);
        memset(a+v*pitch+4*(u+40),0,4);
    }
    // A mark on the center without a corresponding landing is weak.
    memset(f.mask,0,sizeof(f.mask));
    f.mask[y/8][0]=2;
    if(vote(0))return false;
    memset(f.mask,2,sizeof(f.mask));
    plan.main.x=-72;
    if(vote(0))return false;
    plan.main.x=40;
    if(vote(0))return false;
    plan.main.x=-96;
    if(vote(0))return false;
    view.model.p[0]=192;
    plan.main.x=-40;
    return !vote(0);
}

// Only half a tile lies beyond the picture. The camera beats one
// short, poor local plan by more than one eighth of its RGB error.
bool clipped_choice(){
    constexpr int x=96,y=64;
    View view{};
    view.valid=view.guide=true;
    view.model.p[0]=128;
    Project project{view};
    Plan plan{};
    plan.main.x=32;
    memset(f.mask,2,sizeof(f.mask));
    memset(a,0,sizeof(a));
    memset(b,32,sizeof(b));
    f.active=false;
    auto fill=[](int u,int color){
        for(int v=y;v<y+32;v++)memset(b+v*pitch+4*u,color,32*4);
    };
    Job job{&state,a,b,nullptr,0,70,2,false};
    auto vote=[&](){return project.confirm_edge(job,plan,f,x,y);};
    if(vote())return false;
    fill(x+128,28);
    if(vote())return false;
    fill(x+128,26);
    if(!vote())return false;
    for(bool* flag:{&plan.dual,&plan.layers,&plan.bracket,&view.translation}){
        *flag=true;
        if(vote())return false;
        *flag=false;
    }
    fill(x+32,30);
    fill(x-32,30);
    if(vote())return false;
    fill(x+32,32);
    fill(x-32,32);
    fill(x,0);
    if(vote())return false;
    fill(x,32);
    memset(f.mask,0,sizeof(f.mask));
    return !vote();
}

// The local plan and camera both see only the right-hand donor
// across the tile at halfway. Check dense evidence independently.
bool visible_choice(){
    constexpr int y=64;
    View view{};
    view.valid=view.guide=true;
    view.model.p[0]=72;
    Project project{view};
    Plan plan{};
    plan.main.x=68;
    memset(f.mask,2,sizeof(f.mask));
    f.active=false;
    auto fill=[](bool dense){
        for(int v=y;v<y+32;v++)for(int u=0;u<36;u++){
            int value=(u&4)?160:32;
            int base=v*pitch+4*u;
            memset(a+base,value,4);
            memset(b+base,value+16,4);
            if(dense && !(v&4))value=192-value;
            memset(b+base+68*4,value+20,4);
        }
    };
    Job job{&state,a,b,nullptr,0,70,2,false};
    auto uses_local=[&](int row){
        bool visible=true;
        return !project.confirm_edge(job,plan,f,0,row,View::Rays(view.model),&visible) && visible;
    };
    fill(false);
    if(!uses_local(y))return false;
    // At the top left a second clipped axis vetoes the same vote.
    for(int row=0;row<y+40;row++)if(row!=y){
        memcpy(a+row*pitch,a+y*pitch,pitch);
        memcpy(b+row*pitch,b+y*pitch,pitch);
    }
    view.model.p[1]=8;
    plan.main.y=8;
    if(!uses_local(y) || uses_local(0))return false;
    view.model.p[1]=0;
    plan.main.y=0;
    plan.main.x=67;
    if(uses_local(y))return false;
    plan.main.x=68;
    for(bool* flag:{&plan.dual,&plan.bracket,&plan.layers,&view.translation}){
        *flag=true;
        if(uses_local(y))return false;
        *flag=false;
    }
    fill(true);
    if(uses_local(y))return false;
    fill(false);
    memset(f.mask,0,sizeof(f.mask));
    return !uses_local(y);
}

// Vote with foreground and a local integer hypothesis. Use the
// original floating-point path as a reference through clipping,
// hidden probes, a rounded final scanline and all eighth offsets.
bool foreground_votes(){
    View view{};
    Project project{view,nullptr,nullptr,&f};
    Job job{&state,a,b,nullptr,0,70,2,false};
    unsigned z=0x22e341;
    auto byte=[&](){z=z*1664525u+1013904223u;return int(z>>24);};
    for(auto& grid:state.g)for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)
        grid.y[y][edge+x]=uint8_t(byte());
    f.active=true;
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)f.mask[y][x]=byte()<47;
    auto& l=state.g[0];
    auto& r=state.g[1];
    for(int u:{1,qw-2})for(int v:{1,qh-2}){
        for(int dx=-8;dx<=8;dx++)for(int dy=-8;dy<=8;dy++){
            Project::Shift move{dx,dy};
            bool inside=View::inside(u,v,dx*.125f,dy*.125f);
            if(move.inside(8*u,8*v)!=inside)return false;
            if(!inside)continue;
            auto ref=View::cap(View::error(l,r,u,v,dx*.125f,dy*.125f));
            if(move.error(l,r,8*u,8*v)!=64*ref)return false;
        }
        for(float dx:{-.99999994f,.99999994f})for(float dy:{-.99999994f,.99999994f}){
            if(!View::inside(u,v,dx,dy))return false;
            if(Project::observed(l,r,u,v,dx,dy)!=View::error(l,r,u,v,dx,dy))return false;
        }
    }
    int accepted=0,clipped=0;
    for(int k=0;k<512;k++){
        job.src=k&1;
        view.model.twist=k&2;
        for(int i=0;i<6;i++)view.model.p[i]=(byte()-128)*(i<2?1.5f:.5f);
        View::Rays rays(view.model);
        f.paint_only=(k&4)!=0;
        int x=(k&8)?32*(byte()%nx):k&16?W-32:0;
        int y=(k&32)?32*(byte()%ny):k&64?(ny-1)*32:0;
        bool touched=byte()<128;
        f.tile_fg[y/32][x/32]=touched;
        f.tile_halo[y/32][x/32]=!touched;
        Plan plan{};
        plan.main.x=byte()-128;plan.main.y=byte()-128;
        auto& left=state.g[job.src&1];
        auto& right=state.g[(job.src+1)&1];
        for(bool proposal:{false,true}){
            bool direct=byte()<128;
            auto occupied=[&](int u,int v){
                if(proposal)return unsigned(u)<qw && unsigned(v)<qh && f.mask[v>>1][u>>1]!=0;
                return f.at_quarter(u,v)!=0;
            };
            float cost=0,local=0,still=0;
            int tested=0;
            for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
                if(occupied(u,v))continue;
                float dx,dy;
                View::symmetric(view.model,Project::coord(u*4+2-W/2),Project::coord(v*4+2-H/2),dx,dy);
                dx*=.125f;dy*=.125f;
                if(!View::inside(u,v,dx,dy))continue;
                int du=View::nearest(dx),dv=View::nearest(dy);
                if(occupied(u-du,v-dv) || occupied(u+du,v+dv))continue;
                ++tested;
                cost+=View::cap(View::error(left,right,u,v,dx,dy));
                local+=View::cap(View::error(left,right,u,v,plan.main.x*.125f,plan.main.y*.125f));
                still+=View::cap(float(diff(left.row(v)[u],right.row(v)[u])));
            }
            bool allow=tested<2?(proposal?direct:touched):
                       cost<=1.20f*local+2.5f*tested && cost<.85f*still+2.0f*tested;
            clipped+=tested<2;
            accepted+=allow && tested>=2;
            bool actual=proposal?project.use<true>(job,plan,x,y,rays,direct):
                                 project.use(job,plan,x,y,rays);
            if(actual!=allow)return false;
        }
    }
    return accepted!=0 && clipped!=0;
}

// A fitted model may change between batches. Rebuild the
// normalized axes for each model and require identical rays.
bool same_rays(){
    View::Model m{};
    unsigned z=2537;
    auto byte=[&](){z=z*1664525u+1013904223u;return int(z>>24);};
    for(int k=0;k<96;k++){
        m.twist=k%3!=0;
        m.rim=(k&2)!=0;
        for(float& p:m.p)p=(byte()-128)*(k&8?2.f:.125f);
        View::Rays rays(m);
        for(int i=0;i<16;i++){
            float x=(byte()-128)*(1.f/128),y=(byte()-128)*(1.f/256);
            float u,v,a,b;
            View::symmetric(m,x,y,u,v);rays.at(x,y,a,b);
            if(a!=u || b!=v)return false;
        }
    }
    return true;
}

bool complete_cells(){
    alignas(128) static uint8_t out[pitch*rows];
    Job r{&state,a,b,out,0,70,2,false};
    std::memset(static_cast<void*>(&f),0,sizeof(f));
    for(int tx:{0,nx-1})for(int y:{0,rows-8}){
        int row=y/32;
        f.tile_fg[row][tx]=1;
        int begin=y*pitch+128*tx;
        for(int i=0;i<8;i++){
            std::memset(a+begin+i*pitch,58,128);
            std::memset(b+begin+i*pitch,58,128);
        }
        auto* p=f.mask[y/8]+4*tx;
        std::memset(p,3,4);
        for(int k=0;k<32;k++){
            int at=begin+(k%8)*pitch+4*k+k/8;
            b[at]=58+36;
            if(!f.covered(r,tx,y) || out[at]!=76)return false;
            b[at]++;
            if(f.covered(r,tx,y))return false;
            b[at]=58;
        }
        for(uint8_t flag:{1,4,0,35,34}){
            p[3]=flag;
            if(f.covered(r,tx,y))return false;
        }
        p[3]=2;
        b[begin]=58+18;
        if(!f.covered(r,tx,y))return false;
        b[begin]++;
        if(f.covered(r,tx,y))return false;
        f.tile_fg[row][tx]=Foreground::screened;
        if(f.covered(r,tx,y))return false;
        std::memset(f.u.s.b[y/8]+4*tx,3,4);
        if(!f.covered(r,tx,y))return false;
        f.vx16[row][tx]=1;
        if(f.covered(r,tx,y))return false;
        f.vx16[row][tx]=0;
    }
    return true;
}

// Compare the short turn to the full inverse including points on
// either side of the coefficient limits, rim requests and near zeros.
bool short_turns(){
    unsigned z=4763;
    auto random=[&](){z=z*1664525u+1013904223u;return (int(z>>16)-32768)*(1.f/32768);};
    auto same=[](View::Twist q,float a,float b,bool rim){
        auto raw=q.at(a,b,rim);
        auto fast=q.small() && !rim?q.inner(a,b):q.at(a,b,rim);
        return !std::memcmp(&raw,&fast,sizeof(raw));
    };
    for(float sign:{1.f,-1.f})for(float m:{.9999999f,1.f,1.0000002f}){
        for(float k:{0.f,.0625f,.1f,.125f}){
            View::Twist q{.25f*sign,0,sign*m/512,m*k,0};
            for(float x:{-1.25f,-1.f,0.f,1.f,1.25f}){
                if(!same(q,x,sign,false) || !same(q,x,sign,true))return false;
            }
        }
    }
    // No movement, slow drift, a full tile per pair and a larger
    // spin, with explicit rim requests at each speed.
    for(float speed:{0.f,1.f,3.f,32.f,128.f,192.f})for(float k:{0.f,.5f,1.f,16.f}){
        for(float sign:{1.f,-1.f}){
            View::Twist q{sign*speed/W,-speed/(W*4),sign*speed/(W*16),
                          sign*k*speed/W,-k*speed/(W*4)};
            for(int x=-32;x<=32;x+=4)for(int y=-12;y<=12;y+=6){
                if(!same(q,x/32.f,y/24.f,false) || !same(q,x/32.f,y/24.f,true))return false;
            }
        }
    }
    for(int i=0;i<2048;i++){
        View::Twist q{random()*.25f,random()*.25f,random()/480,random()*.08f,random()*.08f};
        float a=random()*1.25f,b=random()*1.25f;
        if(!same(q,a,b,i%9==1))return false;
    }
    // A point outside frame support must keep the full inverse.
    View::Model m{};
    m.twist=true;
    m.p[0]=-.2f*W;m.p[3]=W/512.f;m.p[4]=W/16.f;
    for(bool rim:{false,true}){
        m.rim=rim;
        View::Rays rays(m);
        for(float x:{-5.f,-2.f,-1.25f,0.f,1.25f,2.f,5.f}){
            float u,v,a,b;
            View::symmetric(m,x,.75f,u,v);
            rays.at(x,.75f,a,b);
            if(a!=u || b!=v)return false;
        }
    }
    return true;
}

// A cheap stationary tile bypasses the guided search but still needs
// an unbounded proposal. In particular a displacement of 65..71 rows
// is legal for that proposal even though the hint must be zero.
bool shared_centers(){
    static Plans plans{};
    static Midpoints reference{};
    constexpr int row=2;
    Job input{&state,a,b,nullptr,0,70,2,false};
    Work w{input,nullptr,1,false,&plans};
    auto& camera=w.camera;
    if(w.centers(row))return false;
    camera.valid=true;
    if(w.centers(row))return false;
    camera.guide=true;camera.translation=true;
    if(w.centers(row))return false;
    camera.translation=false;input.mode=69;
    if(w.centers(row))return false;
    input.mode=70;
    if(w.centers(row)!=plans.middle.adjusted[row])return false;
    for(int sign:{-1,1})for(int x:{0,167,168,192,193})for(int y:{0,64,65,71,72}){
        camera.model.p[0]=sign*x;camera.model.p[1]=sign*y;
        View::Rays rays(camera.model);
        Move m=camera.rounded(rays,W/2,H/2);
        if(m.x!=sign*x || m.y!=sign*y || m.cost)return false;
        Move expected=x>192 || y>64?Move{}:m;
        if(distance(expected,View::bounded(m)) || distance(expected,camera.motion(W/2,H/2)))return false;
    }
    unsigned r=663;
    for(auto& v:a){r=r*1664525u+1013904223u;v=uint8_t(r>>24);}
    for(int dy:{-72,-71,-65,65,71,72}){
        camera.model.p[0]=0;camera.model.p[1]=dy;
        for(int y=0;y<rows;y++)std::memcpy(b+y*pitch,a+((y-dy+rows)%rows)*pitch,pitch);
        for(int y=row-1;y<=row+1;y++)for(int i=0;i<nx;i++){
            state.coarse[y][i]={};state.fine[y][i]={};
        }
        Work direct{input,nullptr,1};
        direct.camera=camera;
        if(direct.centers(row))return false;
        direct.refine(row);
        Move expected[nx];
        std::memcpy(expected,state.fine[row],sizeof(expected));
        if(expected[nx/2].y!=(diff(dy,0)<=71?dy:0))return false;
        for(auto& m:plans.middle.adjusted[row])m={-7,-2,900};
        Bands bands{w,nullptr,input};
        bands.base=row;
        for(int i=Bands::pieces;i-->0;)Bands::dispatch<Bands::Refine>(&bands,i,0);
        if(std::memcmp(expected,state.fine[row],sizeof(expected)))return false;
        for(int i=0;i<nx;i++){
            Move raw=plans.middle.adjusted[row][i];
            if(raw.x || raw.y!=dy || raw.cost)return false;
            if(i%2)state.fine[row][i].cost=8192;
        }
        for(int k=0;k<split;k++)reference.polish(input,row*split+k,camera);
        for(int k=split;k-->0;)w.polish(row*split+k);
        if(std::memcmp(reference.adjusted[row],plans.middle.adjusted[row],sizeof(expected)))return false;
    }
    return true;
}

// Include both ends of every vector and each worker's first row.
// Check every cell, even when the compact component filter would
// later discard the whole mask.
bool silhouette_rows(){
    using F=Foreground;
    using Plane=uint8_t[eh][ew];
    static Plane strong,loose,seed,grown,joined,spread;
    F::BandCtx ctx{&f,nullptr,nullptr,{}};
    auto count=[](const Plane& map,int y,int x){
        int n=0;
        for(int j=y-1;j<=y+1;j++)for(int i=x-1;i<=x+1;i++)
            n+=map[bound(j,eh-1)][bound(i,ew-1)];
        return n;
    };
    unsigned r=1361;
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        r=r*1664525u+1013904223u;
        bool seam=x<2 || x>=ew-2 || diff(x,127)<=1 || diff(x,ew-128)<=1;
        bool group=false;
        for(int k=0;k<F::jobs;k++)if(diff(y,k*eh/F::jobs)<=1)group=true;
        int match=seam || group?24:int(r>>27);
        int d=seam || group?3:int((r>>15)&15);
        bool moving=seam || group || (r&1);
        f.u.s.a[y][x]=uint8_t(match);
        f.u.s.b[y][x]=uint8_t(d+128*moving);
        strong[y][x]=moving && match>=9 && d<=10 && 2*d+5<match;
        loose[y][x]=moving && match>=6 && d<=6 && 2*d+3<match;
    }
    for(int k=F::jobs;k-->0;)F::seed_band(&ctx,k,0);
    for(int k=0;k<F::jobs;k++){
        int hits=0;
        for(int y=k*eh/F::jobs;y<(k+1)*eh/F::jobs;y++)for(int x=0;x<ew;x++){
            bool inner=y && x && y+1<eh && x+1<ew;
            seed[y][x]=inner && strong[y][x] && count(strong,y,x)>=3;
            hits+=seed[y][x];
        }
        if(hits!=ctx.counts[k])return false;
    }
#ifdef __hexagon__
    if(std::memcmp(seed,f.comp,sizeof(seed)))return false;
#else
    if(std::memcmp(seed,f.mask,sizeof(seed)))return false;
#endif
    for(int k=F::jobs;k-->0;)F::grow_band(&ctx,k,0);
#ifndef __hexagon__
    std::memcpy(f.mask,f.comp,sizeof(grown));
    std::memcpy(f.u.s.a,f.comp,sizeof(grown));
#endif
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        bool inner=y && x && y+1<eh && x+1<ew;
        grown[y][x]=seed[y][x] || (inner && loose[y][x] && count(seed,y,x));
        if(f.mask[y][x]!=grown[y][x] || f.u.s.a[y][x]!=grown[y][x])return false;
        if((x+7*y)%11==1)f.u.s.a[y][x]=1;
        if((x+11*y)%13==2)f.comp[y][x]=1;
        joined[y][x]=f.u.s.a[y][x]|f.comp[y][x];
    }
    auto run=[&](auto fn){for(int k=F::jobs;k-->0;)fn(&ctx,k,0);};
#ifdef __hexagon__
    run(F::close_band);
#else
    F::join_bridges(f);
    run(F::morph_band<true,false>);run(F::morph_band<false,false>);
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)
        f.mask[y][x]=f.u.s.a[y][x]|(f.mask[y][x]<<1);
#endif
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)spread[y][x]=count(joined,y,x)>0;
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)
        if(f.mask[y][x]!=2*grown[y][x]+(count(spread,y,x)==9))return false;
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)
        f.comp[y][x]=uint8_t(joined[y][x]*(1+((x+11*y)%F::max_comps)));
    std::memset(f.u.labels,0xa9,sizeof(f.u.labels));
    run(F::classify_band);
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        int want=(count(joined,y,x)==9)+joined[y][x]+spread[y][x];
        if(f.mask[y][x]!=want || f.u.labels[y][x]!=0xa9a9 ||
           f.comp[y][x]!=joined[y][x]*(1+((x+11*y)%F::max_comps)))return false;
    }
    return true;
}

// Compare the four probes and both endpoint masks against the
// scalar interpolator. Include the clipped fallback, integer shifts
// and the maximum accumulation of four white taps.
bool packed_cells(){
    using Fit=Foreground::Sway;
    Fit fit{&f,j};
    // Keep this reference independent of the worker. The standalone
    // and Android engines have a different scalar sampler interface.
    // Clamp in sixteenths, one step inside the last row or column.
    auto reference=[](const Grid& image,int x16,int y16){
        int x=x16<0 ? 0 : x16>=16*(qw-1) ? 16*(qw-1)-1 : x16;
        int y=y16<0 ? 0 : y16>=16*(qh-1) ? 16*(qh-1)-1 : y16;
        int dx=x%16,dy=y%16;
        auto top=image.row(y/16)+x/16;
        auto bottom=image.row(y/16+1)+x/16;
        int sum=top[0]*(16-dx)*(16-dy)+top[1]*dx*(16-dy)
               +bottom[0]*(16-dx)*dy+bottom[1]*dx*dy;
        return (sum+128)/256;
    };
    unsigned seed=0x17aed563;
    auto draw=[&]{
        seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
        return int(seed>>24);
    };
    for(auto& g:state.g)
        for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)g.y[y][edge+x]=uint8_t(draw());
    for(int test=0;test<1024;test++){
        int u=8,v=12,dx=test&15,dy=(test>>4)&15;
        if(test>=256){u=draw()%ew;v=draw()%eh;dx=draw()-128;dy=draw()-128;}
        if(test>=512 && test<768){u=(test&1)?ew-1:0;v=(test&2)?eh-1:0;}
        if(test>=768 && !(test%3))dx=dy=0;
        if(test==1023){u=ew-1;v=eh-1;dx=dy=0;}
        fit.vx[1]=int16_t(4*dx);fit.vy[1]=int16_t(4*dy);
        fit.confirmed[1]=(test%31)==30;
        auto probe=[&](int ax,int ay,int bx,int by,unsigned& mask){
            int cost=0;
            for(int i=0;i<4;i++){
                int x=u*2+(i&1),y=v*2+(i>>1);
                int l=fit.a->row(y)[x],r=fit.b->row(y)[x];
                // Visibility at zero motion uses raw samples even at
                // the last pixel. The shifted sampler clamps just inside.
                int before=diff(l,r),after=before;
                if(ax || ay || bx || by){
                    before=diff(l,reference(*fit.b,16*x+ax,16*y+ay));
                    after=diff(r,reference(*fit.a,16*x+bx,16*y+by));
                }
                if(before<=12)mask|=1u<<i;
                if(after<=12)mask|=16u<<i;
                cost+=before+after;
            }
            return cost;
        };
        unsigned mask=0;
        int expected=probe(dx,dy,-dx,-dy,mask);
        if(fit.confirmed[1]){mask=255;expected=0;}
        f.u.s.a[v][u]=uint8_t(~mask);
        if(fit.visibility(u,v,1)!=expected || f.u.s.a[v][u]!=mask)return false;
        int tx=u/4,ty=v/4;
        int ax=2*(f.fwd_x[ty][tx]=dx/2),ay=2*(f.fwd_y[ty][tx]=dy/2);
        int bx=2*(f.bwd_x[ty][tx]=(-dx/2+test%3-1)),by=2*(f.bwd_y[ty][tx]=(-dy/2+test%5-2));
        auto inside=[&](int x,int y){
            return unsigned(32*u+x)<(qw-2)*16 && unsigned(32*v+y)<(qh-2)*16;
        };
        bool ready=inside(ax,ay) && inside(bx,by);
        int twice=2*probe(ax,ay,bx,by,mask);
        for(int object : {63,64,expected,twice,twice+1,2040}){
            if(fit.camera_wins(u,v,object)!=(ready && object>=64 && twice<object))return false;
        }
    }
#ifdef __hexagon__
    auto& g=state.g[0];
    for(int y=0;y<3;y++)for(int x=0;x<3;x++)g.y[y][edge+x]=255;
    for(int y=0;y<16;y++)for(int x=0;x<16;x++)
        if(Fit::shifted_quad(g,x,y)!=0xffffffffu)return false;
#endif
    return true;
}

// Exercise all output slots, including a nonuniform schedule and
// noncontiguous output buffers. The source can address the full image
// while the destination addresses just one band.
bool tapered_border(){
    for(int count=1;count<=3;count++){
        const int x=count==1?32:count==2?W-32:0;
        const int y=count==1?32:count==2?0:(H/32)*32;
        const int height=low(32,H-y);
        Job window{&state,nullptr,nullptr,a+8*pitch,0,70,2,false};
        Job source{&state,nullptr,nullptr,b+8*pitch,0,70,2,false};
        window.first_row=y;
        window.later[0]=a+104*pitch;window.later[1]=a+56*pitch;
        source.later[0]=b+104*pitch;source.later[1]=b+56*pitch;
        Project::Times angles[outputs]{};
        if(count==3){
            window.schedule.d=7;
            for(int k=0;k<count;k++){
                int n=k==0?1:k==1?3:6;
                window.schedule.n[k]=n;
                window.schedule.part[k]=Schedule::code(n,7);
            }
        }
        // Compare against the explicit offsets so a mistaken fallback
        // to the contiguous layout cannot also move the reference.
        constexpr int offset[]={8,104,56};
        auto row=[&](int k,int v){return a+(offset[k]+v)*pitch+4*x;};
        for(int k=0;k<count;k++){
            for(int v=0;v<height;v++)memset(row(k,v),64+8*k,128);
            memset(row(k,-1),17,128);memset(row(k,height),29,128);
        }
        int next=0;
        bool ok=true;
        auto paint=[&](const Job& tile,const Job* full,int n,const Project::Times* time){
            int k=next++;
            if(k>=count || n!=1 || tile.output(0)!=a+offset[k]*pitch || tile.first_row!=y ||
               tile.schedule.time(1,0)!=window.schedule.time(count,k) ||
               phase(tile,1,0)!=phase(window,count,k) ||
               time!=(count==1?nullptr:angles+k) ||
               (count==2?full!=nullptr:(!full || full->first_row || full->output(0)!=b+offset[k]*pitch))){
                ok=false;
                return;
            }
            for(int v=0;v<height;v++)memset(row(k,v),128+8*k,128);
        };
        Project::feather_border(window,count==2?nullptr:&source,count,x,y,count==1?nullptr:angles,paint);
        if(!ok || next!=count)return false;
        for(int k=0;k<count;k++){
            for(int c=0;c<128;c++)if(row(k,-1)[c]!=17 || row(k,height)[c]!=29)return false;
            for(int v=0;v<height;v++)for(int u=0;u<32;u++){
                int d=4;
                if(x>0)d=low(d,u);
                if(x+32<W)d=low(d,31-u);
                if(y>0)d=low(d,v);
                if(y+height<H)d=low(d,31-v);
                for(int ch=0;ch<4;ch++){
                    int expected=128+8*k-(ch==3?0:8*(4-d));
                    if(row(k,v)[u*4+ch]!=expected)return false;
                }
            }
        }
    }
    return true;
}

// Compare the combined visibility lookup with four independent
// region probes, including clipped sides and a collapsed row.
bool corner_coverage(){
    constexpr int samples[][3]={{0,-2,2},{2,4,7},{3,0,0},{4,7,8},
        {7,5,9},{21,16,23},{W-4,H-1,H-1},{W-3,H-5,H-2},{W+3,H-5,H}};
    for(int state=0;state<3;state++){
        f.active=state!=0;f.paint_only=state==1;
        for(const auto& q:samples){
            int x=q[0],top=q[1],bottom=q[2];
            for(int i=0;i<256;i++){
                int rank=0;
                for(int y:{top,bottom})for(int u:{x-3,x+3}){
                    if(unsigned(u)<W && unsigned(y)<H){
                        f.mask[y>>3][u>>3]=uint8_t((i>>rank)&3);
                        f.u.s.a[y>>3][u>>3]=uint8_t(i*37+13*rank);
                    }
                    rank+=2;
                }
                for(bool later:{false,true}){
                    auto risk=fixed::Overlay::Empty;
                    for(int y:{top,bottom})for(int u:{x-3,x+3}){
                        auto sample=f.region(u,y,later);
                        if(sample>risk)risk=sample;
                    }
                    if(risk!=f.corners(x,top,bottom,later))return false;
                }
            }
        }
    }
    return true;
}

// Equal integer shifts can still carry different fractions. Probe
// horizontal and vertical weights independently in every group.
bool shared_rows(){
#ifdef __hexagon__
    using P=Project;
    for(unsigned i=0;i<8*pitch;i++){
        a[i]=uint8_t(i*3+(i>>5)*53+(i>>10));
        b[i]=uint8_t(i*13+(i>>3)*19+(i>>9));
    }
    for(int u=0;u<16;u++)for(int v=0;v<16;v++){
        const int x=u==0?0:u==15?W-33:64;
        P::Quarters q{{P::Offset(x,u,-16+v),P::Offset(x,15-u,-1-v),
                       P::Offset(x,v,16+u),P::Offset(x,15-v,31-u)}};
        if(!P::HalfQuarters::fits(q))return false;
        for(auto source:{a,b}){
            P::QuarterRows prior(source,2,q);
            P::HalfQuarters joined(source,2,q);
            if(std::memcmp(&prior.fy,&joined.fy,sizeof(prior.fy)))return false;
            for(int row=0;row<4;row++){
                auto l=prior.next(row*pitch),r=joined.next(row*pitch);
                if(std::memcmp(&l,&r,sizeof(l)))return false;
            }
        }
        for(auto& tap:q.tap){
            tap.y++;
            if(P::HalfQuarters::fits(q))return false;
            tap.y--;tap.x++;
            if(P::HalfQuarters::fits(q))return false;
            tap.x--;
        }
    }
#endif
    return true;
}

// Compare complete unguarded strips against independently evaluated
// integer thresholds and two rounded bilinear steps. A nonzero first
// row keeps source addressing distinct from absolute mask coordinates.
bool plain_strips(){
    alignas(128) static uint8_t out[3][64*pitch];
    Job window{&state,a,b,out[0],0,70,2,false};
    window.first_row=32;
    window.later[0]=out[1];window.later[1]=out[2];
    std::memset(static_cast<void*>(&f),0,sizeof(f));
    f.active=true;
    f.tile_fg[2][1]=1;
    for(int r=0;r<4;r++)for(int c=0;c<4;c++)f.mask[8+r][4+c]=(r+c)&3;
    for(int y=16;y<80;y++)for(int x=16;x<80;x++)for(int c=0;c<4;c++){
        int i=y*pitch+4*x+c;
        a[i]=80+((7*x+3*y+c)&15);
        b[i]=a[i]+((5*x+7*y+3*c)%25);
    }
    auto old=[](int k,int x,int y,int c){return 60+((5*x+9*y+17*k+7*c)&63);};
    auto tap=[](const uint8_t* source,const Project::Offset& p,int x,int y,int c){
        auto blend=[](int l,int r,int t){return ((16-t)*l+t*r+8)>>4;};
        auto h=[&](int r){
            auto src=source+(p.y+r)*pitch+4*(p.x+x-32)+c;
            return blend(src[0],src[4],p.fx);
        };
        return blend(h(y),h(y+1),p.fy);
    };
    for(int dx:{0,37,-24})for(int count:{1,2,3}){
        int dy=dx==0?0:dx>0?-29:21;
        f.vx16[2][1]=dx;f.vy16[2][1]=dy;
        for(int k=0;k<3;k++)for(int y=32;y<64;y++)for(int x=32;x<64;x++)
            for(int c=0;c<4;c++)out[k][y*pitch+4*x+c]=old(k,x,y,c);
        f.paint<Project::Offset>(window,nullptr,count,2*(nx/group));
        for(int k=0;k<3;k++){
            float t=float(k+1)/(count+1);
            int part=phase(count,k);
            Project::Offset l(32,Foreground::nearest(-t*dx),Foreground::nearest(-t*dy));
            Project::Offset r(32,Foreground::nearest((1.f-t)*dx),Foreground::nearest((1.f-t)*dy));
            for(int y=32;y<64;y++)for(int x=32;x<64;x++){
                int cost=0,gap=0,v[4];
                for(int c=0;c<4;c++){
                    int u=tap(a,l,x,y,c),w=tap(b,r,x,y,c);
                    int mid=avg(u,w);
                    v[c]=part==4?(2*u+w+1)/3:part==5?(u+2*w+1)/3:
                         part==2?mid:avg(mid,part==1?u:w);
                    cost+=diff(u,w);gap+=diff(v[c],old(k,x,y,c));
                }
                int m=k<count?((y/8+x/8)&3):0;
                bool closer=2*cost<=gap+12;
                bool full=m==3?(cost<=36 || (cost<=64 && closer)):
                          m==2?(cost<=36 && (cost<=18 || closer)):m==1 && cost<=24 && closer;
                bool soft=cost<=gap && ((m==3 && cost<=72) || (m==2 && cost<=52));
                for(int c=0;c<4;c++){
                    int bg=old(k,x,y,c);
                    int want=full?v[c]:soft?avg(bg,v[c]):bg;
                    if(out[k][y*pitch+4*x+c]!=want)return false;
                }
            }
        }
    }
    return true;
}

// All corners, one interior and a short final tile. Change every
// channel, including alpha, and check the old RGB contribution at
// every half-step of the four-pixel taper.
bool blended_bytes(){
    auto old=[](int r,int c){return (107*r+19*c+41)&255;};
    auto fresh=[](int r,int c){return (79*r+31*c+128)&255;};
    for(int count:{1,2,3})for(int x:{0,32,W-32})for(int y:{0,32,(H/32)*32}){
        const int h=low(32,H-y);
        Job window{&state,nullptr,nullptr,a+pitch,0,70,2,false};
        window.first_row=y;
        window.later[0]=a+65*pitch;window.later[1]=a+129*pitch;
        auto pixel=[&](int k,int r,int c)->uint8_t&{return window.dest[(k*64+r)*pitch+4*x+c];};
        for(int k=0;k<count;k++)for(int r=-1;r<=h;r++)for(int c=0;c<128;c++)pixel(k,r,c)=uint8_t(old(r,c));
        auto paint=[&](const Job& part,const Job*,int,const Project::Times*){
            for(int r=0;r<h;r++)for(int c=0;c<128;c++)
                part.dest[r*pitch+4*x+c]=uint8_t(fresh(r,c));
        };
        Project::feather_border(window,nullptr,count,x,y,nullptr,paint);
        for(int k=0;k<count;k++)for(int r=-1;r<=h;r++)for(int c=0;c<128;c++){
            int d=4;
            if(x)d=low(d,c/4);
            if(x+32<W)d=low(d,31-c/4);
            if(y)d=low(d,r);
            if(y+h<H)d=low(d,h-1-r);
            if(c%4==3)d=4;
            int expected=r<0 || r==h?old(r,c):((4-d)*old(r,c)+(4+d)*fresh(r,c)+4)/8;
            if(pixel(k,r,c)!=expected)return false;
        }
    }
    return true;
}

// The luma loader handles the final 384-pixel group at 1080. Check
// full RGBA retention, including that group and all alpha bytes. A
// continuation keeps the previous real outside this new local window
// until the ordinary copy stage runs.
bool first_copy(){
    static Eighth levels[2]{};
    alignas(128) static uint8_t local[Bands::plane+16*pitch];
    Job window{&state,a,b,nullptr,0,70,2,false};
    Work w{window,levels,1};
    Bands::Prefix p{w,local};
    if(p.allowed(true) || p.allowed(false)!=(H==1080))return false;
    p.buffer=nullptr;
    if(p.allowed(false))return false;
    p.buffer=local;
    w.local_levels=true;
    if(p.allowed(false))return false;
    w.local_levels=false;
    window.history=a;
    if(p.allowed(false))return false;
    window.history=nullptr;
    window.mode=69;
    if(p.allowed(false))return false;
    window.mode=70;
    if constexpr(H!=1080)return true;
    for(int i=0;i<16*pitch;i++){
        a[i]=uint8_t((i*13+i/131+17)&255);
        b[i]=uint8_t((i*71+i/97+231)&255);
    }
    for(int slot:{0,1,2}){
        window.src=slot;
        memset(local,41,16*pitch);
        memset(local+Bands::plane,93,16*pitch);
        for(int row:{1,0})Bands::Prefix::stage(&p,row,0);
        if(memcmp(local+Bands::plane,b,16*pitch))return false;
        if(slot){
            for(int i=0;i<16*pitch;i++)if(local[i]!=41)return false;
        }else if(memcmp(local,a,16*pitch))return false;
        Bands bands{w,local,window,true};
        bands.primed=true;
        for(int row:{1,0}){
            bands.fill(row+Bands::rows/8);
            bands.fill(row);
        }
        if(memcmp(local,a,16*pitch) || memcmp(local+Bands::plane,b,16*pitch))return false;
    }
    return true;
}

// A dense, shallow camera fit can use its fixed lattice and edge
// stencil. Compare every accumulated term before solving. A rounded
// output could otherwise conceal a mismatch.
bool dense_fit(){
    alignas(128) static uint8_t stencil[Bank::Stencil::line*((qh+7)/8)];
    Job job{&state,a,b,nullptr,0,70,2,false};
    Bank model{-W*.018f,.1f,W*.0011f,.91f};
    Bank::Fit t{job,model,nullptr};
    t.iteration=10;t.final=true;t.fixed=stencil;
    if(!Bank::close_fit(t))return false;
    for(int n=0;n<8;n++){
        Bank::Fit alt=t;
        Bank saved=model;
        if(n==0)alt.iteration=9;
        if(n==1)alt.iteration=22;
        if(n==2)alt.fixed=nullptr;
        if(n==3)alt.final=false;
        if(n==4)alt.ring=true;
        if(n==5)model.k=2.125f;
        if(n==6)model.r=W/512.f+1;
        if(n==7)job.mode=69;
        if(Bank::close_fit(alt))return false;
        model=saved;job.mode=70;
    }
    for(int y=0;y<qh;y++)for(int x=0;x<stride;x++){
        state.g[0].y[y][x]=uint8_t(13*x+69*y);
        state.g[1].y[y][x]=uint8_t(13*(x+5)+69*y);
    }
    for(unsigned i=0;i<sizeof(stencil);i++)stencil[i]=uint8_t(i*85+i/17);
    for(int slot:{0,1}){
        job.src=slot;
        if(slot)model={W/32.f,0,0,2};
        for(int it:{10,15,21}){
            t.iteration=it;
            if(!Bank::close_fit(t))return false;
            Bank::Fit base=t;
            for(int k=0;k<Bank::jobs;k++){
                Bank::update<false,true>(&base,k,0);
                Bank::update<false,true,true>(&t,k,0);
            }
            if(std::memcmp(base.part,t.part,sizeof(t.part)))return false;
        }
    }
    return true;
}

bool turning_fit(){
    alignas(128) static uint8_t stencil[Bank::Stencil::line*((qh+7)/8)];
    alignas(128) static Eighth levels[2];
    Job job{&state,a,b,nullptr,0,70,2,false};
    Bank model{W*.25f,0,W*.125f,2};
    Bank::Fit t{job,model,levels};
    t.fixed=stencil;
    if(!Bank::turning_fit(t))return false;
    for(int n=0;n<9;n++){
        auto alt=t;
        Bank saved=model;
        if(n==0)model.k=-1;
        if(n==1)model.k=2.0001f;
        if(n==2)alt.fixed=nullptr;
        if(n==3)model.r=W*.125f+1;
        if(n==4)model.y=-.125f;
        if(n==5)model={0,0,0,1};
        if(n==6)model={1,0,0,146};
        if(n==7)model.r=-W*.125f-1;
        if(n==8)job.mode=69;
        if(Bank::turning_fit(alt))return false;
        model=saved;job.mode=70;
    }
    for(int y=0;y<qh;y++)for(int x=0;x<stride;x++){
        state.g[0].y[y][x]=uint8_t(13*x+69*y);
        state.g[1].y[y][x]=uint8_t(13*(x+5)+69*y);
    }
    for(int k=0;k<2;k++)for(int y=0;y<eh;y++)levels[k].reduce(state.g[k],y);
    for(unsigned i=0;i<sizeof(stencil);i++)stencil[i]=uint8_t(i*85+i/17);
    const Bank examples[]={{W*.25f,0,W*.125f,2},{0,-W*.25f,-W*.125f,2},
                           {-.085f*W,.15f,.038f*W,3.43f},{.091f*W,-1,-.016f*W,.57f}};
    for(auto sample:examples)for(int side:{0,1})for(int it:{0,4,6,9,10,17}){
        model=sample;job.src=side;t.iteration=it;
        t.final=it>=10;t.ring=side && it<10;
        if(!Bank::turning_fit(t))return false;
        Bank::Fit base=t;
        for(int k=0;k<Bank::jobs;k++){
            if(it<Bank::early){
                Bank::update<true,true>(&base,k,0);
                Bank::update<true,true,false,true>(&t,k,0);
            }else{
                Bank::update<false,true>(&base,k,0);
                Bank::update<false,true,false,true>(&t,k,0);
            }
        }
        if(std::memcmp(base.part,t.part,sizeof(t.part)))return false;
    }
    return true;
}

// The two halves keep independent offsets even when only one source
// is visible. Compare the optimized strip with its previous mode and
// the visible donor, including anchored and isolated equal pixels.
bool one_donor(){
    using Offset=Project::Offset;
    View view{};
    Project project{view};
    alignas(128) static uint8_t out[pitch*80];
    for(int y=0;y<96;y++)for(int x=0;x<192;x++)for(int c=0;c<4;c++){
        int at=y*pitch+x*4+c;
        a[at]=uint8_t(31*x+17*y+3*c);
        b[at]=((x>=96 && x<104) || x==112)?a[at]:uint8_t(a[at]+43);
    }
    for(int first:{0,32,H-128})for(bool later:{false,true})for(int i=0;i<16;i++){
        int y=first+32;
        Job window{&state,a,b,out,0,70,2,false};
        window.first_row=first;
        window.later[0]=out;window.later[1]=out;
        Offset left(19,i,16+i),right(127,15-i,-32+i);
        Offset hidden(-32,i,0),other(W,15-i,0);
        if(first==0 && (i&1))hidden=Offset(15,i,-40*16+i);
        if(first==H-128 && (i&1))other=Offset(23,i,96*16+i);
        auto run=[&](int mode){
            window.mode=mode;
            project.pair_lines(window,nullptr,96,y,y+8,i%3,1+i%5,true,
                later?hidden:left,later?left:hidden,later?other:right,later?right:other);
        };
        const uint8_t* src=later?b:a;
        auto point=[&](int row,int lane,int c){
            if(lane<8)return int(a[row*pitch+4*(96+lane)+c]);
            auto p=lane<16?left:right;
            auto blend=[](int l,int r,int t){return ((16-t)*l+t*r+8)>>4;};
            auto line=[&](int v){
                auto w=src+(row+p.y+v)*pitch+4*(lane+p.x)+c;
                return blend(*w,w[4],p.fx);
            };
            return blend(line(0),line(1),p.fy);
        };
        for(int mode:{69,70}){
            for(int r=32;r<40;r++)std::memset(out+r*pitch+4*95,197,34*4);
            run(mode);
            for(int r=32;r<40;r++)for(int lane=-1;lane<=32;lane++)for(int c=0;c<4;c++){
                int want=lane<0 || lane==32?197:point(r,lane,c);
                if(out[r*pitch+4*(lane+96)+c]!=want)return false;
            }
        }
    }
    return true;
}

// Three independent searches can nominate one failed seed. The last
// search must still run and may choose a different starting point.
bool duplicate_seed(){
    static Eighth levels[2]{};
    Turn turn(levels,0);
    View target{};
    Job job{&state,a,b,nullptr,0,70,2,false};
    const Bank seed{0,0,0,1};
    Bank near=seed;
    near.k+=0x1p-23f;
    Bank negative=seed;
    negative.x=-0.f;
    if(seed.matches(nullptr) || seed.matches(&near) || seed.matches(&negative) || !seed.matches(&seed))return false;
    int calls=0;
    bool different=false;
    auto run=[&](auto fn,void* ptr,int){
        if(fn==Bank::another)return 0;
        if(fn==Bank::Initial::inspect){
            static_cast<Bank::Initial*>(ptr)->patch[0].cost=0;
            return 0;
        }
        if(fn==Bank::Wide::grade){
            static_cast<Bank::Wide*>(ptr)->tests[0]={0,0,0,1,0};
            return 0;
        }
        if(fn==Bank::Wheel::grade){
            calls++;
            static_cast<Bank::Wheel*>(ptr)->best[0]={0,different?near.k:seed.k,0};
            return 0;
        }
        // Every call after the search is part of a fresh fit.
        return 9;
    };
    if(Bank::second(turn,job,target,run,nullptr,&seed) || calls!=1)return false;
    if(Bank::second(turn,job,target,run,nullptr,&near)!=9 || calls!=1)return false;
    different=true;
    if(Bank::second(turn,job,target,run,nullptr,&seed)!=9 || calls!=2)return false;
    if(Bank::third(turn,job,target,run,nullptr,&seed,&near) || calls!=3)return false;
    if(Bank::third(turn,job,target,run,nullptr,nullptr,&near) || calls!=4)return false;
    job.mode=69;
    if(Bank::third(turn,job,target,run,nullptr,&near,&seed)!=9 || calls!=5)return false;
    return !target.valid;
}

// With only a stationary display, compare the direct HUD lookups to
// the full silhouette path, including replacements and clipped rows.
bool display_bits(){
    using Mask=fixed::Overlay;
    using Offset=Project::Offset;
    View view{};
    static Mask panel{};
    Project project{view,&panel};
    if(project.extra || !project.has_mask())return false;
    unsigned random=917325;
    auto next=[&](){random=1664525u*random+1013904223u;return int(random>>9);};
    for(auto& row:panel.part)for(auto& block:row)for(auto& value:block.value)
        value=next()&1?0:unsigned(next())*733u;
    unsigned seen=0;
    for(int i=0;i<2048;i++){
        int x=next()%(W+64)-32,y=next()%(H-8),ox=(i&1)?8:24;
        Offset a{x,next()%769-384,next()%513-256};
        Offset b{x,next()%513-256,next()%1025-512};
        auto u=a,v=b;
        auto equal=[](Offset x,Offset y){
            return x.x==y.x && x.y==y.y && x.fx==y.fx && x.fy==y.fy;
        };
        int r=project.visible_pair(y,y+8,ox,a,b,true);
        int q=project.visible_pair<true>(y,y+8,ox,u,v,true);
        if(r!=q || !equal(a,u) || !equal(b,v))return false;
        seen|=1u<<q;
    }
    return seen==((1u<<0)|(1u<<Project::Replaced)|(1u<<Project::CheckA)|
                  (1u<<Project::CheckB)|(1u<<(Project::CheckA|Project::CheckB)));
}

// Compare the capped sum and the strict update rule, including ties,
// displaced borders, both camera directions and a zero incumbent.
template<int radius,int radius2>
bool measured_score(const Eighth& prev,const Eighth& next,const Bank& model){
    const auto axis=model.axes();
    int base=Bank::score<radius,radius2>(prev,next,axis);
    for(int best:{0,base/2,base,base+1,1<<28}){
        int old=Bank::challenger<radius,radius2>(prev,next,axis,best,false);
        int cost=Bank::challenger<radius,radius2>(prev,next,axis,best,true);
        if(old!=base || cost>base || low(best,cost)!=low(best,base))return false;
    }
    return true;
}
bool bounded_scores(){
    alignas(128) static Eighth levels[2];
    for(int j=0;j<eh;j++)for(int i=0;i<ew;i++){
        levels[0].y[j][i+128]=uint8_t(17*i+61*j+3);
        levels[1].y[j][i+128]=uint8_t(17*i+61*j+3+(i%5)*5);
    }
    const Bank samples[]={{0,0,0,0},{-.085f*W,1,.038f*W,3.43f},{.091f*W,-1,-.016f*W,.57f},
                          {W*.375f,0,W*.125f,.5f},{0,-W*.25f,-W*.125f,2}};
    for(auto model:samples)for(int k:{0,1}){
        if(!measured_score<4,20>(levels[k],levels[1-k],model))return false;
        if(!measured_score<3,13>(levels[k],levels[1-k],model))return false;
    }
    return measured_score<4,20>(levels[0],levels[0],samples[0]);
}
// Exercise both travel forms on a rebased window. The general
// dispatcher remains the control, including its rounding of each tap.
bool straight_strips(){
    constexpr int x=W/2,y=H/2,offset=64;
    alignas(128) static uint8_t out[pitch*(offset+8)];
    Job window{&state,a,b,out,0,70,2,false};
    window.first_row=y-offset;
    for(int row=offset-20;row<offset+28;row++)for(int i=x-W/8;i<x+W/8;i++)
        for(int k=0;k<4;k++){
            int at=row*pitch+4*i+k;
            a[at]=uint8_t(43*row+11*i+7*k);
            b[at]=uint8_t(29*row+31*i+3*k);
        }
    uint8_t expected[8][128];
    for(int sign:{-1,1})for(bool twist:{false,true}){
        View view{};
        Project project{view};
        auto& m=view.model;
        m.twist=twist;
        auto p=m.p;
        p[0]=sign*(W*.087f);p[1]=1.15625f;p[3]=sign*(W*.038f);
        p[4]=p[0]*3.43f;p[5]=p[1]*3.43f;
        if(twist)m.rotation.chord((p[0]*p[4]+p[1]*p[5]+p[3]*p[3])*(1.f/(W*W)));
        if(bool(m.rotation.bend)!=twist)return false;
        Project::Times times{m.rotation.at(-.5f),m.rotation.at(.5f)};
        auto angles=twist?&times:nullptr;
        for(int h:{4,8}){
            project.strip_pair(window,nullptr,1,x,y,y+h,h,true,false,false,angles);
            for(int k=0;k<h;k++){
                auto od=out+(offset+k)*pitch+x*4;
                std::memcpy(expected[k],od,128);
                std::memset(od,0xa9,128);
            }
            project.strip_pair<true>(window,nullptr,1,x,y,y+h,h,true,false,false,angles);
            for(int k=0;k<h;k++)
                if(std::memcmp(expected[k],out+(offset+k)*pitch+x*4,128))return false;
        }
    }
    return true;
}
// A cropped last row and a tile boundary between jobs must preserve
// the full guard. Each output is checked against individual cells.
bool open_tiles(){
    static fixed::Overlay panel{};
    std::memset(f.mask,0,sizeof(f.mask));
    f.rejected=true;
    View view{};
    view.guide=view.continuity=view.valid=true;
    view.ratio=.31f;view.relative=.40f;
    auto p=view.model.p;
    p[0]=p[4]=W/10;p[3]=W/48;
    Project paint{view,&panel};
    constexpr unsigned all=(1u<<group)-1;
    if(paint.background(70,&f,0,0)!=all || paint.background(69,&f,0,0) ||
       paint.background(70,nullptr,0,0))return false;
    view.continuity=false;
    if(paint.background(70,&f,0,0))return false;
    view.continuity=true;
    view.ratio=.40f;
    if(paint.background(70,&f,0,0))return false;
    view.ratio=.31f;
    f.mask[0][4*group]=1;
    if(paint.background(70,&f,0,0)!=(all^(3u<<(group-2))))return false;
    f.mask[0][4*group]=0;
    f.mask[eh-1][ew-1]=2;
    if(paint.background(70,&f,nx-group,ny-1))return false;
    if(Project::background(f,&panel,nx-group,ny-1)!=(all^(7u<<(group-3))))return false;
    {
        Plan local{};
        View::Model zero{};
        View::Rays rays(zero);
        if(Project::alternative(rays,0,0,local))return false;
        local.main.x=1;
        if(!Project::alternative(rays,0,0,local))return false;
    }
    unsigned state=4371;
    auto next=[&](){return state=1664525u*state+1013904223u;};
    for(auto& r:f.mask)for(auto& v:r)v=next()>>23?0:3;
    for(auto& r:panel.part)for(auto& g:r)for(auto& v:g.value)v=next()>>7&127?0:1;
    for(int y=0;y<ny;y++)for(int i=0;i<nx;i+=group){
        auto bits=paint.background(70,&f,i,y);
        for(int x=i;x<i+group;x++){
            bool free=(y+1)*32<=H;
            for(int v=high(0,4*y-8);v<low(eh,4*y+12);v++)
                for(int u=high(0,4*x-8);u<low(ew,4*x+12);u++)
                    if(f.mask[v][u] || panel.region(8*u+4,8*v+4))free=false;
            if(bool((bits>>(x-i))&1)!=free)return false;
        }
    }
    f.rejected=false;
    std::memset(f.mask,0,sizeof(f.mask));
    std::memset(static_cast<void*>(&panel),0,sizeof(panel));
    return paint.background(70,&f,0,0)==0;
}


// Check the optimized turn sweep against a direct evaluation on the
// original lattice. Exercise skipped taps and rows or columns whose
// initial position already exceeds one lattice step.
bool turn_lattice(){
    const auto& left=state.g[0];
    const auto& right=state.g[1];
    unsigned seed=3971;
    for(auto& plane:state.g)
        for(auto& row:plane.y)
            for(auto& v:row){
                seed=seed*1664525u+1013904223u;
                v=uint8_t(seed>>24);
            }
    View::Model m{};
    m.p[0]=W*.125f;m.p[1]=-H*.03125f;m.p[2]=17;m.p[3]=-42;
    m.p[4]=W*.25f;m.p[5]=-H*.0625f;m.p[6]=14;m.p[7]=-24;
    Job input{&state,nullptr,nullptr,nullptr,0,70,2,false};
    View::Batch batch{input,m};
    constexpr int step=View::step;
    int mixed=0;
    for(int k:{0,1,2,3,4,5,6,7}){
        batch.k=k;
        batch.coupled=(k&1)!=0;
        m.oblique=k>=3;
        bool measure=k==1 || k==2 || k==3 || k==5 || k==6;
        for(int slot=0;slot<View::jobs;slot++){
            if(measure)View::Batch::improve<true>(&batch,slot,0);
            else View::Batch::adjust(&batch,slot,0);
            View::Equations expected{};
            float extra=0;
            float scale=k==0?1.f/576:k==1?1.f/196:k==2?1.f/64:1.f/25;
            int used=0,clipped=0;
            for(int i=2+k*3%step+slot*step;i<qh-2;i+=step*View::jobs)
                for(int x=2+k*5%step;x<qw-2;x+=step){
                    int ox=k>=2?2*((x/step+i/step)&1):0;
                    int oy=k>=2?2*((x/step)&1):0;
                    float px=View::coord(x*4+2+ox-W/2),py=View::coord(i*4+2+oy-H/2);
                    float u,v;View::symmetric(m,px,py,u,v);
                    u*=.125f;v*=.125f;
                    float fx=x+.25f*ox,fy=i+.25f*oy;
                    if(!View::inside(fx,fy,u,v)){clipped++;continue;}
                    auto p=View::sample(left,fx-u,fy-v),q=View::sample(right,fx+u,fy+v);
                    float d=p.value-q.value;
                    if(measure)
                        extra+=View::cap(View::absf(d))-.9f*View::cap(View::absf(float(left.row(i)[x]-right.row(i)[x])))-.125f;
                    float gx=(p.dx+q.dx)*.125f,gy=(p.dy+q.dy)*.125f,w=1/(1+scale*d*d);
                    if(batch.coupled)expected.add<6>(gx,gy,px,py,d,w);
                    else expected.add(gx,gy,px,py,d,w);
                    used++;
                }
            const auto& t=batch.t[slot];
            if(std::memcmp(t.e.h,expected.h,sizeof(expected.h)))return false;
            if(measure && extra!=t.trial[k&1])return false;
            mixed+=used && clipped;
        }
    }
    return mixed>0;
}

// The neighboring source pair four pixels away decides only close
// projected colors. Cover all predicate combinations at both sides
// of the eight-level threshold, including isolated alpha changes.
bool stationary_words(){
#ifdef __hexagon__
    alignas(128) uint32_t left[32],right[32],p[32],q[32],bits[32];
    for(int channel=0;channel<4;channel++)for(int level:{0,7,8,255}){
        for(int x=0;x<32;x++){
            left[x]=0x9b3247abu;
            right[x]=left[x]^(((x&4)?(x&1):((x>>1)&1))<<3);
            p[x]=q[x]=0;
            (x&8?p[x]:q[x])=unsigned(level)<<(8*channel);
        }
        auto read=[](const uint32_t* a){return *reinterpret_cast<const V*>(a);};
        for(bool check:{false,true}){
            auto test=Project::stationary(check,read(left),read(right),read(p),read(q));
            *reinterpret_cast<V*>(bits)=Q6_V_vmux_QVV(test,Q6_V_vsplat_R(-1),Q6_V_vzero());
            for(int x=0;x<32;x++){
                bool keep=left[x]==right[x] && (!check || level>=8 || left[x^4]==right[x^4]);
                if(bits[x]!=(keep?~0u:0u))return false;
            }
        }
    }
#endif
    return true;
}

// A pair of half strips may be clear, covered or merely near a graphic.
// Check all 3^4 combinations against the old independent writes, including
// opposite donors, partial graphics, ties and the extended thresholds.
bool paired_masks(){
    static fixed::Overlay overlay{};
    alignas(128) static uint8_t out[pitch*64];
    uint8_t expected[5][136];
    for(int y=24;y<48;y++)for(int x=0;x<256;x++)for(int c=0;c<4;c++){
        int i=y*pitch+x*4+c;
        a[i]=uint8_t(11*x+39*y+43*c);
        bool same=(x>=96 && x<104) || (x==123);
        b[i]=same?a[i]:uint8_t(a[i]+((x+y)%7==0?97:((x+3*y)%11)));
    }
    for(int code=0;code<81;code++)for(bool extended:{false,true}){
        int first=extended?H-96:0,row=first+32;
        View view{};
        Project p{view,&overlay,nullptr,nullptr,extended};
        Job job{&state,a,b,out,0,70,2,false};
        job.later[0]=out;job.later[1]=out;job.first_row=first;
        using Offset=Project::Offset;
        Offset tap[]={{16,code&15,17},{64,15-(code&15),-25},
                      {128,(code*7)&15,21},{192,(code*3)&15,-15}};
        uint32_t* words[4];
        int selector=code;
        for(int k=0;k<4;k++,selector/=3){
            const auto q=tap[k];
            int x=q.x+(k<2?8:24)+(q.fx>=8),y=row+2+q.y+(q.fy>=8);
            constexpr int n=fixed::Overlay::width;
            words[k]=&overlay.part[y/32][x/(32*n)].value[(x/16)%(2*n)];
            int bit=(y&28)+((x>>2)&3);
            *words[k]=selector%3==0?0u:1u<<(bit^(selector%3==1));
            if(int(overlay.region(x,y,extended))!=selector%3)return false;
        }
        for(int mode:{69,70}){
            job.mode=mode;
            for(int v=0;v<5;v++)std::memset(out+(32+v)*pitch+4*95,mode,136);
            p.pair_lines(job,nullptr,96,row,row+5,code%3,1+code%5,true,tap[0],tap[1],tap[2],tap[3]);
            for(int v=0;v<5;v++){
                const auto r=out+(32+v)*pitch+4*95;
                for(int i=0;i<4;i++)if(r[i]!=mode || r[132+i]!=mode)return false;
                if(mode==69)std::memcpy(expected[v],r+4,128);
                else if(std::memcmp(expected[v],r+4,128))return false;
            }
        }
        for(auto ptr:words)*ptr=0;
    }
    return true;
}

// The pilot is only for large, nearly horizontal turns. In particular
// a later upgrade to a full-frame projection must decline the shortcut.
bool broad_turn(){
    Job input{&state,nullptr,nullptr,nullptr,0,70,2,false};
    static Eighth levels[2]{};
    Work w{input,levels,1};
    Work::BroadTurn turn;
    for(auto& row:state.coarse)for(int x=0;x<nx;x++)row[x]={x%3?48:96,0,13*64};
    bool direct=false;
    if(!Work::broad_motion(input,&direct) || !direct)return false;
    for(auto& row:state.coarse)for(int x=0;x<nx;x++)row[x]={x%4?48:96,0,13*64};
    if(!Work::broad_motion(input,&direct) || direct)return false;
    int calls=0;
    auto stop=[&](auto fn,void* ctx,int n){
        ++calls;
        if(fn==Work::Strip::probe && n==Turn::jobs){
            auto& t=static_cast<Work::Strip*>(ctx)->t;
            return t.beyond && t.wide_turn && !t.off_axis?42:1;
        }
        return 2;
    };
    if(!Work::broad_motion(input) || w.preview(turn,stop,nullptr)!=42 || calls!=1 ||
       turn.raw.valid || turn.complete || turn.accepted || w.camera.valid)return false;
    input.mode=69;
    if(w.preview(turn,stop,nullptr) || calls!=1)return false;
    input.mode=70;
    w.count=3;
    if(w.preview(turn,stop,nullptr) || calls!=1)return false;
    w.count=2;
    input.schedule.partial=true;
    if(w.preview(turn,stop,nullptr) || calls!=1)return false;
    input.schedule.partial=false;
    if(w.preview(turn,stop,nullptr)!=42 || calls!=2)return false;
    calls=1;
    for(int x : {0,95,96}){
        for(auto& row:state.coarse)for(auto& m:row)m={x,0,13*64};
        if(Work::broad_motion(input) || w.preview(turn,stop,nullptr) || calls!=1)return false;
    }
    for(auto& row:state.coarse)for(int x=0;x<nx;x++)row[x]={x%3?48:96,0,x%5?14*64:8*64};
    if(Work::broad_motion(input) || w.preview(turn,stop,nullptr) || calls!=1)return false;
    for(auto& row:state.coarse)for(int x=0;x<nx;x++)row[x]={x%3?48:96,0,12*64};
    if(Work::broad_motion(input) || w.preview(turn,stop,nullptr) || calls!=1)return false;
    for(auto& row:state.coarse)for(auto& m:row)m={};
    View seed;
    seed.valid=seed.continuity=true;
    seed.ratio=.31f;
    seed.relative=.39f;
    auto p=seed.model.p;
    p[0]=W*.1f;p[3]=W*.02f;p[4]=W*.14f;
    if(!Work::level_roll(seed))return false;
    for(int i=0;i<=15;i++){
        View v=seed;
        auto q=v.model.p;
        switch(i){
        case 0:v.valid=false;break;
        case 1:v.continuity=false;break;
        case 2:v.translation=true;break;
        case 3:v.partial=true;break;
        case 4:v.paired=true;break;
        case 5:v.model.rim=true;break;
        case 6:v.model.shape=View::Model::Pitch;break;
        case 7:v.ratio=.36f;break;
        case 8:v.relative=.45f;break;
        case 9:v.ratio=.26f;break;
        case 10:q[0]=W*.01f;break;
        case 11:q[1]=-W*.02f;break;
        case 12:q[3]=0;break;
        case 13:q[4]=-q[4];break;
        case 14:q[4]=W*.01f;break;
        case 15:q[5]=W*.02f;break;
        }
        if(Work::level_roll(v))return false;
    }
    p[0]=-p[0];p[4]=-p[4];
    seed.model.twist=true;
    return Work::level_roll(seed);
}

// A settled guide can only preserve an existing weak pose. Recheck
// the center and the outer rays at both ends of the permitted range.
bool steady_guides(){
    View v;
    v.valid=v.continuity=v.model.twist=true;
    v.ratio=.29f;v.relative=.34f;
    auto p=v.model.p;
    p[0]=.1f*W;p[3]=.04f*W;p[4]=.2f*W;
    View close=v;
    close.model.p[1]+=.125f;
    if(!Work::steady_guide(v,close) || !Work::steady_guide(close,v))return false;
    for(int k=0;k<=13;k++){
        View z=v;
        switch(k){
        case 0:z.valid=false;break;
        case 1:z.continuity=false;break;
        case 2:z.partial=true;break;
        case 3:z.paired=true;break;
        case 4:z.model.rim=true;break;
        case 5:z.model.twist=false;break;
        case 6:z.relative=.40f;break;
        case 7:z.ratio=.30f;break;
        case 8:z.ratio=.26f;break;
        case 9:z.model.p[0]+=4;break;
        case 10:z.model.p[3]+=4;break;
        case 11:z.model.p[4]+=4;break;
        case 12:z.translation=true;break;
        case 13:z.model.shape=View::Model::Pitch;break;
        }
        if(Work::steady_guide(z,v) || Work::steady_guide(v,z))return false;
    }
    return true;
}


// Narrow horizon checks can only skip the speculative pass. Bounds
// are strict, a failed readiness probe leaves the ordinary solve live.
bool swept_guides(){
    static Eighth levels[2]{};
    Turn turn(levels,0);
    Work::Strip strip{turn};
    turn.still=100;
    if(strip.credible(1))return false;
    const int distance=(W/24+7)/8;
    for(int sign:{-1,1}){
        for(int y:{-2,-1,0,1,2}){
            auto& row=turn.row[Turn::extra+y];
            row={sign*(distance-1),y,0};
            if(strip.credible(1))return false;
            row={sign*distance,y,50};
            if(strip.credible(1))return false;
            row={sign*distance,y,49};
            if(strip.credible(1)!=(diff(y,0)<=1))return false;
            row={};
        }
    }
    Job input{&state,nullptr,nullptr,nullptr,0,70,2,false};
    Work w{input,levels,1};
    for(auto& row:state.coarse)for(int x=0;x<nx;x++)row[x]={x%4?48:96,0,13*64};
    for(bool present:{false,true}){
        Work::BroadTurn pass;
        int calls=0;
        auto stop=[&](auto fn,void* ctx,int n){
            ++calls;
            if(n!=Turn::jobs)return 1;
            if(fn==Work::Strip::probe){
                auto& t=static_cast<Work::Strip*>(ctx)->t;
                t.still=100;
                if(present)t.row[Turn::extra-1]={distance,-1,49};
                return 0;
            }
            return fn==Turn::match?42:2;
        };
        if(w.preview(pass,stop,nullptr)!=(present?42:0) || calls!=1+int(present) ||
           pass.suppressed==present || pass.complete || pass.accepted || pass.raw.valid ||
           w.camera.valid)return false;
    }
    for(auto& row:state.coarse)for(auto& m:row)m={};
    View free;
    free.valid=free.continuity=true;
    free.ratio=.29f;free.relative=.39f;
    View fixed=free;
    fixed.model.twist=true;
    auto p=fixed.model.p;
    p[0]=.10f*W;p[3]=.04f*W;p[4]=.07f*W;
    if(!Work::free_sweep(free) || Work::free_sweep(fixed) ||
       Work::coupled_sweep(free) || !Work::coupled_sweep(fixed))return false;
    for(int k=0;k<9;k++){
        for(View v : {free,fixed}){
            switch(k){
            case 0:v.valid=false;break;
            case 1:v.continuity=false;break;
            case 2:v.partial=true;break;
            case 3:v.translation=true;break;
            case 4:v.paired=true;break;
            case 5:v.model.rim=true;break;
            case 6:v.model.shape=View::Model::Depth;break;
            case 7:v.ratio=v.model.twist?.30f:.32f;break;
            case 8:v.relative=v.model.twist?.40f:.45f;break;
            }
            if(Work::free_sweep(v) || Work::coupled_sweep(v))return false;
        }
    }
    free.ratio=.26f;
    if(Work::free_sweep(free) || !Project{free}.strong())return false;
    for(int k=0;k<6;k++){
        View v=fixed;
        auto q=v.model.p;
        switch(k){
        case 0:q[0]=W/32-1;break;
        case 1:q[1]=W/64;break;
        case 2:q[3]=W/80-1;break;
        case 3:q[4]*=-1;break;
        case 4:q[4]=W/64-1;break;
        case 5:q[4]=q[0];break;
        }
        if(Work::coupled_sweep(v))return false;
    }
    p[0]*=-1;p[4]*=-1;
    return Work::coupled_sweep(fixed);
}

int check(){
    for(auto& row:f.fwd_x)for(int& x:row)x=64;
    for(auto& row:f.bwd_x)for(int& x:row)x=-64;
    for(int x=-16;x<=16;x++){
        int y=x&1?16:-16;
        if(!shift(x,y,x%3*4,false,false))return 1;
    }
    if(!shift(-7,2,8,false,false) || !shift(12,-4,-8,false,false))return 2;
    if(!shift(11,4,9,false,false) || !shift(8,-5,-9,false,false))return 3;
    if(!shift(9,3,2,true,false) || !shift(-6,11,-3,false,true))return 4;
    if(!shift(-3,2,4,false,false))return 5;
    if(!shift(-12,7,6,false,false,3) || !shift(-12,7,6,false,false,4))return 6;
    if(!shift(7,5,-6,false,false,0,22) || !shift(7,5,-6,false,false,0,33))return 7;
    for(int seen=6;seen<=8;seen++)for(int gap : {1,2})
        if(!rigid_runner(seen,gap))return 33;
    if(!strokes())return 8;
    if(!clipped_rows())return 10;
    if(!hidden_band(true))return 11;
    if(!hidden_band(false))return 12;
    if(!stationary(false) || !stationary(true))return 13;
    if(!held_colors())return 14;
    if(!fragment())return 15;
    if(!corners())return 16;
    if(!repeated_edges())return 17;
    if(!cell_masks())return 18;
    if(!neighbors())return 19;
    if(!interior_samples())return 20;
    if(!gratings())return 21;
    if(!crossed_donors())return 23;
    if(!edge_donors())return 24;
    if(!bridge_rays() || !early_stencil())return 22;
    if(!clipped_votes())return 25;
    if(!same_rays())return 26;
    if(!complete_cells())return 27;
    if(!short_turns())return 28;
    if(!shared_centers())return 29;
    if(!silhouette_rows())return 30;
    if(!foreground_votes())return 31;
    if(!packed_shifts())return 32;
    if(!ordered_runs())return 34;
    if(!direct_turn())return 35;
    if(!packed_cells())return 36;
    if(!distant_votes())return 38;
    if(!clipped_choice())return 39;
    if(!visible_choice())return 40;
    if(!tapered_border())return 41;
    if(!corner_coverage())return 42;
    if(!shared_rows())return 43;
    if(!plain_strips())return 44;
    if(!blended_bytes())return 45;
    if(!dense_fit())return 47;
    if(!turning_fit())return 48;
    if(!one_donor())return 49;
    if(!duplicate_seed())return 50;
    if(!display_bits())return 51;
    if(!bounded_scores())return 52;
    if(!straight_strips())return 53;
    if(!open_tiles())return 54;
    if(!first_copy())return 46;
    if(!stationary_words())return 56;
    if(!paired_masks())return 57;
    if(!broad_turn())return 58;
    if(!steady_guides())return 59;
    if(!swept_guides())return 60;
    if(!turn_lattice())return 55;
    std::printf("verified foreground translations, competing evidence, paired runners, ordered runs, packed cells, constrained turns, matching turns, RGB edges, stationary strips, repeated rails, gratings, clipped donors, bridge rays, early stencil, cell masks, neighbors, interior samples, held colors, subpixel votes, clipped votes, repeated rays, complete cells, short turns, shared centers, silhouette rows, foreground votes, packed shifts, clipped views, visible side, border taper, corner coverage, shared rows, strip limits, dense fit, turning fit, single donor, duplicate starts, display bits, bounded scores, narrow strips, protected tiles, turn lattice, lens votes, paired masks, broad turns, steady guides, swept guides, stationary words, blended bytes, first copy, local camera and corners, clipped and hidden bands at %d\n",H);
    return 0;
}
}

int main(){
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 9;
#endif
    int result=check();
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    return result;
}
