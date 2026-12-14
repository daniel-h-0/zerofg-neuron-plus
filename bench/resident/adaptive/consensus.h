#pragma once
#include "refine.h"

namespace zr::adaptive {
struct Plan {
    Move main,second;
    bool dual;
    bool layers;
    bool bracket;
    bool prefer_main=false;
};

inline int low(int a,int b){return a<b?a:b;}
inline int high(int a,int b){return a>b?a:b;}
inline int median5(int a,int b,int c,int d,int e) {
    int u=high(low(a,b),low(c,d));
    int v=low(high(a,b),high(c,d));
    return high(low(u,v),low(e,high(u,v)));
}

inline Plan decide(const Field& field,int x,int y,Move winner,Move alternate,int n,int m) {
    Move v=field[y][x];
    if(n>=7) {
        Move a=winner,b=m>=2?alternate:v;
        // Visibility decisions require repeated evidence for *both*
        // surfaces. A zero secondary motion can still hide the first.
        bool layers=m>=2 && n+m>=14 &&
                    distance(a,b)>=2;
        return {a,b,bool((b.x||b.y) && distance(a,b)),layers,false};
    }
    // Without a reliable winner suppress isolated bad vectors while
    // retaining continuous changes in the direction of camera motion.
    Move l=field[y][x?x-1:x],r=field[y][low(x+1,nx-1)];
    Move t=field[y?y-1:y][x],b=field[low(y+1,ny-1)][x];
    Move a{median5(l.x,r.x,t.x,b.x,v.x),median5(l.y,r.y,t.y,b.y,v.y),0};
    return {a,v,false,false,false};
}

template<int R>
inline Plan resolve(const Field& field,int x,int y,Move a,Move b,int n,int m,Plan prior) {
    if constexpr(R==2)return decide(field,x,y,a,b,n,m);
    // Extend the vote only if two different velocities together explain
    // nearly half of this larger window. Otherwise keep the local plan.
    if(n<(R==3?13:20) || m<R || n+m<2*R*R+6 || distance(a,b)<2)return prior;
    return {a,b,bool(b.x||b.y),true,false};
}

// Midpoint correction can erase a thin second surface. Preserve the
// earlier consensus when that happens. A stationary corrected winner
// supplies a range constraint, even when the raw estimate still moves.
inline Plan retain_layer(Plan adjusted,Plan raw) {
    bool stationary=!adjusted.main.x && !adjusted.main.y;
    Plan p=stationary || (raw.layers && !adjusted.layers)?raw:adjusted;
    p.bracket=stationary && !p.layers;
    return p;
}

// Neighboring integer velocities can be samples of one continuously
// moving surface. Keep the original layers if any raw match in this
// local vote was convincing, even when the two velocities are close.
inline Plan close_motion(const Field& field,int x,int y,Plan p,Move center){
    if(!(p.dual || p.layers) || distance(p.main,p.second)>5)return p;
    for(int j=high(0,y-2);j<=low(y+2,ny-1);j++)
        for(int i=high(0,x-2);i<=low(x+2,nx-1);i++)
            if(field[j][i].cost<=640)return p;
    if(!p.main.x && !p.main.y)p.main=p.second;
    else if(distance(p.main,center)<=3)p.main=center;
    p.dual=false;
    p.layers=false;
    return p;
}

template<int R>
inline Plan vote(const Field& field,int x,int y,Plan prior={}) {
    constexpr int size=(2*R+1)*(2*R+1);
    // Count exact displacements in each window. Integer velocities that
    // reappear independently are evidence for a coherent moving surface.
    // Break ties in raster order on both implementations.
    Move v=field[y][x];
    Move bin[size];
    int weight[size]={}, n=0;
    for(int j=high(y-R,0);j<=low(y+R,ny-1);j++)
        for(int i=high(x-R,0);i<=low(x+R,nx-1);i++){
            Move m=field[j][i];
            int k=0;
            while(k<n && (m.x!=bin[k].x || m.y!=bin[k].y))++k;
            if(k==n)bin[n++]=m;
            weight[k]++;
        }
    int first=0,next=-1;
    for(int k=1;k<n;k++){
        if(weight[k]>weight[first]){next=first;first=k;}
        else if(next<0 || weight[k]>weight[next]) next=k;
    }
    return resolve<R>(field,x,y,bin[first],next>=0?bin[next]:v,weight[first],next>=0?weight[next]:0,prior);
}

inline int vote_radius(int mode){return mode==31 || mode==32?4:mode>=29?3:2;}
inline Plan choose(const Field& field,int x,int y,int mode=0){
    auto p=vote<2>(field,x,y);
    if(vote_radius(mode)==4)return vote<4>(field,x,y,p);
    if(vote_radius(mode)==3)return vote<3>(field,x,y,p);
    return p;
}

// Each halfword lane owns an output tile. The shifted rows compare
// all motion candidates for 40 tiles at once, preserving the first
// occurrence of each distinct velocity as the tie break.
template<int R>
inline void choose_row(const Field& field,int y,Plan* plans){
#ifdef __hexagon__
    static_assert(nx<=64 && R<=4);
    constexpr int width=2*R+1,size=width*width;
    alignas(128) uint16_t keys[width][128];
    constexpr int block=4;
    V lanes[size+block-1];
    for(int j=0;j<width;j++) {
        auto r=keys[j]+32;
        memset(keys[j],0xff,sizeof(keys[j]));
        if(unsigned(y+j-R)<ny)for(int i=0;i<nx;i++){
            // Wide search +/-192 by +/-64 plus 4+2+1 refinement.
            Move m=field[y+j-R][i];
            r[i]=uint16_t((m.y+72)*400+(m.x+200));
        }
        for(int d=0;d<width;d++)
            lanes[width*j+d]=load(reinterpret_cast<const uint8_t*>(r+d-R));
    }
    V win=Q6_V_vzero(),runner=win,first=win,next=win;
    V invalid=Q6_V_vsplat_R(-1),picked=invalid,one=Q6_Vh_vsplat_R(1);
    // The first occurrence of a velocity sees all its votes. Repeats
    // in this block can only tie it. Later blocks count a strict subset.
    // Raster order and strict comparison therefore keep both winners.
    for(int i=size;i<size+block-1;i++)lanes[i]=invalid;
#pragma clang loop unroll(disable)
    for(int base=0;base<size;base+=block){
        V count[block]{};
#pragma clang loop unroll_count(2)
        for(int k=base;k<size;k++){
            V v=lanes[k];
#pragma clang loop unroll(full)
            for(int u=0;u<block;u++)
                count[u]=Q6_Vh_condacc_QVhVh(Q6_Q_vcmp_eq_VhVh(lanes[base+u],v),count[u],one);
        }
#pragma clang loop unroll(full)
        for(int u=0;u<block;u++){
            int i=base+u;
            V key=lanes[i],votes=count[u];
            auto ignore=Q6_Q_or_QQ(Q6_Q_vcmp_eq_VhVh(key,invalid),Q6_Q_vcmp_eq_VhVh(key,picked));
            votes=Q6_V_vmux_QVV(ignore,Q6_V_vzero(),votes);
            auto best=Q6_Q_vcmp_gt_VhVh(votes,win);
            auto second=Q6_Q_vcmp_gt_VhVh(votes,runner);
            V index=Q6_Vh_vsplat_R(i);
            next=Q6_V_vmux_QVV(best,first,Q6_V_vmux_QVV(second,index,next));
            runner=Q6_V_vmux_QVV(best,win,Q6_Vh_vmax_VhVh(runner,votes));
            picked=Q6_V_vmux_QVV(best,key,picked);
            first=Q6_V_vmux_QVV(best,index,first);
            win=Q6_Vh_vmax_VhVh(win,votes);
        }
    }
    alignas(128) uint16_t result[4][64];
    *reinterpret_cast<V*>(result[0])=first;
    *reinterpret_cast<V*>(result[1])=next;
    *reinterpret_cast<V*>(result[2])=win;
    *reinterpret_cast<V*>(result[3])=runner;
    for(int x=0;x<nx;x++){
        auto at=[&](int index){return field[y+index/width-R][x+index%width-R];};
        int n=result[2][x],m=result[3][x];
        plans[x]=resolve<R>(field,x,y,at(result[0][x]),m?at(result[1][x]):field[y][x],
                            n,m,R==2?Plan{}:plans[x]);
    }
#else
    for(int x=0;x<nx;x++)plans[x]=vote<R>(field,x,y,R==2?Plan{}:plans[x]);
#endif
}
} // namespace zr::adaptive
