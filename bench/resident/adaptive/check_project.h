// Exercise repeated colors, independent camera and scrolling behavior,
// and the last partial row of the overlay on scalar and vector builds.
#pragma once
#include "pipeline.h"

namespace zr::adaptive::fixture {
inline bool check_pins(State& s,uint8_t* data){
    auto a=data,b=data+bytes,out=data+2*bytes;
    constexpr int x=64;
    using O=Project::Offset;
    for(int y=0;y<3;y++){
        memset(a+pitch*y,100,pitch);
        memset(b+pitch*y,107+y,pitch);
        for(int i=0;i<32;i++){
            int pos=y*pitch+(x+i)*4;
            memset(a+pos,32,4);
            memset(b+pos,(i&7)<=4?32:80,4);
        }
    }
    Job j{&s,a,b,out,0,60,2,false};
    for(int pass=0;pass<3;pass++)for(int left=0;left>=-32;left-=16){
        j.mode=pass==2?59:60;
        for(int y=0;y<2;y++){
            auto test=[&](){
                for(int i=0;i<32;i++){
                    bool both=left+i>=0,same=(i&7)<=4;
                    // An isolated match needs a difference of at least
                    // eight between the two projected pixels.
                    bool held=pass?same && both:((i&3)==0 || (same && both && y==1));
                    int want=held?32:both?104:107+y;
                    for(int c=0;c<4;c++)
                        if(out[y*pitch+(x+i)*4+c]!=want)return false;
                }
                return true;
            };
            memset(out+y*pitch,0,pitch);
            O l(left,0,0),r(128,0,0);
            Project::write(j,x,y,y+1,0,phase(1,0),l,r,0,32,pass==1);
            if(!test())return false;
#ifdef __hexagon__
            if(pass!=1 && left==0){
                memset(out+y*pitch,0,pitch);
                Project::paired(j,x,y,y+1,0,phase(1,0),l,r,l,r);
                if(!test())return false;
            }
#endif
        }
    }
    return true;
}

// Keep the edge count independent of padding. The two end groups
// include the only unpaired column and the last partial row.
// Check every group against an independent 9x9 union, including
// cross-worker boundaries and the short bottom row.
inline bool check_expand(fixed::Overlay& mask){
    using O=fixed::Overlay;
    uint32_t code=19;
    for(int row=0;row<ny;row++)for(int c=0;c<O::groups;c++){
        mask.used[row][c]=uint8_t(1+(((row*17+c)%5)<2?O::anchored:0));
        auto& part=mask.part[row][c];
        for(int i=0;i<2*O::width;i++){
            code=1664525u*code+1013904223u;
            unsigned k=(code>>24)&31;
            part.value[i]=(code&3) && 8*row+int(k/4)<qh ? 1u<<k : 0;
        }
    }
    if(!mask.empty(1))return false;
    for(int row=0;row<ny;row++)for(int i0=0;i0<nx;i0+=group){
        fixed::Map<group> cells{};
        bool actual=mask.expand(cells,i0,row),active=false;
        for(int k=0;k<2*group;k++){
            uint32_t expected=0;
            for(int i=0;i<32;i++){
                int x=i0*8+4*k+i%4,y=8*row+i/4;
                if(y>=qh || mask.includes(4*x,4*y))continue;
                bool set=false;
                for(int r=y-4;r<=y+4 && !set;r++)for(int c=x-4;c<=x+4;c++){
                    if(mask.includes(4*c,4*r) && (mask.used[r/8][c/(8*O::width)]&O::anchored)){set=true;break;}
                }
                if(set)expected|=1u<<i;
            }
            if(cells.value[k]!=expected)return false;
            active|=expected!=0;
        }
        if(active!=actual)return false;
    }
    return true;
}
inline bool check_edges(State& s,fixed::Overlay& mask){
    if(!check_expand(mask))return false;
    using O=fixed::Overlay;
    for(int side=0;side<2;side++){
        int row=side?ny-1:0,col=side?O::groups-1:0;
        int x=col*O::width*8,y=row*8;
        for(int count=6;count<=7;count++){
            for(auto& g:s.g){
                for(int j=0;j<qh;j++){
                    auto p=g.y[j]+edge;
                    // An invalid edge adjacent to black padding
                    // must not count toward the required seven.
                    for(int i=0;i<qw;i++){
                        int d=side?qw-1-i:i;
                        p[i]=uint8_t(32+10*(j==y && d<count ? (count-d)&1 : 0));
                    }
                    memset(p-edge,0,edge);
                    memset(p+qw,0,stride-edge-qw);
                }
            }
            if(O::anchored_edges(s,x,y)!=(count==7))return false;
        }
    }
    // The left edge of every group contains a fixed pattern. A weak
    // gradient in the rest of the group moves together by 4 or 5
    // luma levels. A single additional level removes its support.
    for(int change=4;change<=5;change++){
        for(int j=0;j<qh;j++)for(int k=0;k<2;k++){
            auto p=s.g[k].y[j]+edge;
            for(int i=0;i<qw;i++){
                bool still=i%(O::width*8)<12;
                p[i]=uint8_t(24+(i&1)*12+(still?0:k*change));
            }
            memset(p-edge,p[0],edge);
            memset(p+qw,p[qw-1],stride-edge-qw);
        }
        for(int i=O::groups*ny;i-->0;)mask.fill(s,i,6,true);
        if(mask.empty(4))return false;
        for(int col=0;col<O::groups;col++)for(int y=0;y<qh;y++){
            int x=32*O::width*col;
            if(!mask.includes(x+16,4*y))return false;
            if(mask.includes(x+112,4*y)!=(change==4))return false;
        }
        for(int i=O::groups*ny;i-->0;)mask.fill(s,i,6);
        if(!mask.empty(1))return false;
    }
    return true;
}
inline bool check_overlay(State& s,fixed::Overlay& mask){
    constexpr int n=fixed::Overlay::contrast;
    for(int change=n-1;change<=n;change++){
        for(int y=0;y<qh;y++)for(int k=0;k<2;k++){
            auto p=s.g[k].y[y]+edge;
            for(int x=0;x<qw;x++)p[x]=uint8_t(16+80*((x^y)&1)+k*change);
            memset(p-edge,p[0],edge);
            memset(p+qw,p[qw-1],stride-edge-qw);
        }
        for(int i=ny*fixed::Overlay::groups;i-->0;)mask.fill(s,i,6);
        if(mask.empty(4)!=(change==n))return false;
        // At the bottom right only nine valid sites have both neighbors.
        // Their 18 gradients fall just short of the threshold.
        for(int y=0;y<qh;y++)for(int x=0;x<qw;x++){
            bool corner=(y==qh-1 && x==qw-1);
            if(mask.includes(4*x+3,4*y+3)!=(change<n && !corner))return false;
        }
        for(auto& part:mask.part[ny-1])
            for(int i=0;i<fixed::Overlay::width*2;i++){
                constexpr int used=qh-(ny-1)*8;
                static_assert(used==4 || used==6);
                if(part.value[i]>>(used*4))return false;
            }
    }
    return check_edges(s,mask);
}
inline bool check_stencil(State& s,Plans& p){
    // Include flat patches, opposite extremes and a stable edge
    // exactly one level above the threshold.
    uint32_t seed=17;
    for(int y=0;y<qh;y++)for(int x=0;x<qw;x++){
        seed=seed*1664525u+1013904223u;
        int a=seed&255,b=(seed>>15)&255;
        if((x>>5)%3==0)b=a;
        if((x>>5)%3==1)a=b=((x+y/3)&1)?16+(y&1):0;
        s.g[0].y[y][x+edge]=uint8_t(a);
        s.g[1].y[y][x+edge]=uint8_t(b);
    }
    for(int k=0;k<2;k++)for(int y=0;y<qh;y++){
        auto p=s.g[k].y[y]+edge;
        memset(p-edge,p[0],edge);
        memset(p+qw,p[qw-1],stride-edge-qw);
    }
    auto& field=p.middle.adjusted;
    memset(&field,0x5b,sizeof(field));
    auto raw=reinterpret_cast<uint8_t*>(&field);
    Bank::Stencil mask{s,raw};
    int calls=0;
    auto run=[&](auto fn,void* data,int n){
        if(!calls++)return 74;
        for(int i=n;i-->0;)fn(data,i,0);
        return 0;
    };
    if(mask.prepare(run)!=74 || mask.ready || mask.prepare(run) || !mask.ready ||
       mask.prepare(run) || calls!=2)return false;
    int seen=0;
    for(int y=-1;y<=qh;y++)for(int x=-1;x<=qw;x++){
        float u=float(x)+.375f,v=float(y)-.25f;
        bool a=View::Batch::fixed_edge(s.g[0],s.g[1],u,v);
        bool b=View::Batch::fixed_edge(s.g[1],s.g[0],u,v,raw);
        if(a!=b)return false;
        seen+=a;
    }
    for(unsigned i=Bank::Stencil::line*ny;i<sizeof(field);i++)if(raw[i]!=0x5b)return false;
    return seen>qw*qh/8 && seen<qw*qh*7/8;
}

// Exactly one coincident edge amid near-stationary lettering. It
// should be revoked unless separate, strong regions support a HUD.
inline bool check_fringe(State& s,fixed::Overlay& mask){
    using O=fixed::Overlay;
    O::Build build{mask,s,6,true,true};
    for(int solid=0;solid<=1;solid++){
        for(int y=0;y<qh;y++)for(int k=0;k<2;k++){
            auto p=s.g[k].y[y]+edge;
            for(int x=0;x<qw;x++){
                bool same=(solid && x>=qw/2) || (y==4 && (x==12 || x==13));
                p[x]=uint8_t(24+(x&1)*12+(same?0:k*4));
            }
            memset(p-edge,p[0],edge);
            memset(p+qw,p[qw-1],stride-edge-qw);
        }
        if(O::edge_count(s,0,0)!=1)return false;
        O::Build::task(&build,0,0);
        if(!(mask.used[0][0]&O::provisional))return false;
        for(int fail=0;fail<=(solid?1:2);fail++){
            bool active=true;
            int calls=0;
            int rc=build.prepare([&](auto fn,void* data,int n){
                if(++calls==fail)return 75;
                for(int i=n;i-->0;)fn(data,i,0);
                return 0;
            },active);
            if(fail){
                if(rc!=75 || active || calls!=fail)return false;
            }else if(rc || active!=bool(solid) || calls!=2-solid ||
                     mask.includes(48,16)!=active || mask.includes(W-24,H-8)!=active)return false;
        }
    }
    memset(mask.used,0,sizeof(mask.used));
    mask.used[0][0]=O::anchored+O::provisional+6;
    mask.used[0][1]=O::anchored+4;
    if(!mask.recheck())return false;
    mask.used[0][1]++;
    return !mask.recheck();
}

inline bool check_margin(State& state,uint8_t* mem){
    Job j{&state,mem,mem+bytes,mem+2*bytes,0,64,2,false};
    fixed::Map<group> map{};
    map.value[0]=15;
    // All endpoint differences live in red. Use green for the
    // replacement error. At 180, even the larger margin must fail.
    const int gap[4]={179,179,180,80};
    for(int y=0;y<4;y++)for(int x=0;x<32;x++){
        int i=pitch*y+4*x,g=gap[x&3];
        auto a=mem+i,b=a+bytes;
        memset(a,0,4);memset(b,0,4);b[0]=uint8_t(g);
        auto out=j.output(0)+i;
        memset(out,0,4);out[0]=uint8_t((g+1)/2);out[1]=uint8_t(g+64-(x%4==1));
    }
    fixed::restore<1,group,false,true>(j,map,0,0);
    for(int y=0;y<4;y++)for(int x=0;x<32;x++){
        int i=pitch*y+4*x,g=gap[x&3];
        bool use=x<16 && (x%4==0 || x%4==3);
        if(j.output(0)[i]!=(g+1)/2 || j.output(0)[i+1]!=(use?0:g+64-(x%4==1)))return false;
    }
    return true;
}
} // namespace zr::adaptive::fixture
