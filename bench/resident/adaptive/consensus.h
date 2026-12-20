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
// Select directly into the raw slot after its final read. The Hexagon
// compiler otherwise lowers several by-value Plan copies per tile to
// out-of-line memcpy calls. A screened tile always uses the second vote.
inline void merge_layer(Plan& raw,const Plan& adjusted,bool screen){
    const bool stationary=!adjusted.main.x && !adjusted.main.y;
    if(screen || (!stationary && (!raw.layers || adjusted.layers))){
        raw.main=adjusted.main;
        raw.second=adjusted.second;
        raw.dual=adjusted.dual;
        raw.layers=adjusted.layers;
        raw.bracket=adjusted.bracket;
        raw.prefer_main=adjusted.prefer_main;
    }
    if(!screen)raw.bracket=stationary && !raw.layers;
}
inline Plan retain_layer(const Plan& adjusted,Plan raw) {
    merge_layer(raw,adjusted,false);
    return raw;
}

// Neighboring integer velocities can be samples of one continuously
// moving surface. Keep the original layers if any raw match in this
// local vote was convincing, even when the two velocities are close.
inline void limit_close_motion(const Field& field,int x,int y,Plan& p,Move center){
    if(!(p.dual || p.layers) || distance(p.main,p.second)>5)return;
    for(int j=high(0,y-2);j<=low(y+2,ny-1);j++)
        for(int i=high(0,x-2);i<=low(x+2,nx-1);i++)
            if(field[j][i].cost<=640)return;
    if(!p.main.x && !p.main.y)p.main=p.second;
    else if(distance(p.main,center)<=3)p.main=center;
    p.dual=false;
    p.layers=false;
}

inline Plan close_motion(const Field& field,int x,int y,Plan p,Move center){
    limit_close_motion(field,x,y,p,center);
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

#ifdef __hexagon__
// Each halfword lane ranks candidates for one output tile. The count
// occupies the high bits and the inverted raster position the low bits.
// Even a tie is therefore ordered. Once a key loses the lead, a repeat
// cannot beat the runner-up, whose score is at least the key's old score.
struct VoteRank {
    V win,runner,picked;
    inline void consider(V key,V score,V invalid){
        auto ignore=Q6_Q_or_QQ(Q6_Q_vcmp_eq_VhVh(key,invalid),Q6_Q_vcmp_eq_VhVh(key,picked));
        score=Q6_V_vmux_QVV(ignore,Q6_V_vzero(),score);
        picked=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VhVh(score,win),key,picked);
        runner=Q6_Vh_vmax_VhVh(runner,Q6_Vh_vmin_VhVh(score,win));
        win=Q6_Vh_vmax_VhVh(win,score);
    }
    inline void store(uint16_t (&result)[2][64]) const {
        *reinterpret_cast<V*>(result[0])=win;
        *reinterpret_cast<V*>(result[1])=runner;
    }
};
#endif

// The 7x7 vote includes every comparison needed by the 5x5 vote.
// Count both on one traversal. The other radii use a single counter.
template<int R>
inline void choose_row(const Field& field,int y,Plan* plans){
    static_assert(R>=2 && R<=4);
#ifdef __hexagon__
    constexpr int width=2*R+1,size=width*width;
    constexpr int block=R==3?6:4;
    constexpr int bits=R==4?7:6,mask=(1<<bits)-1;
    static_assert(nx<=64 && size<=mask && mask*mask+2*mask<=32767);
    V lanes[size+block-1];
    for(int j=0;j<width;j++){
        alignas(128) uint16_t keys[128];
        auto r=keys+32;
        memset(keys,0xff,sizeof(keys));
        if(unsigned(y+j-R)<ny)for(int i=0;i<nx;i++){
            // Wide search +/-192 by +/-64 plus 4+2+1 refinement.
            Move m=field[y+j-R][i];
            r[i]=uint16_t((m.y+72)*400+(m.x+200));
        }
        for(int d=0;d<width;d++)
            lanes[width*j+d]=load(reinterpret_cast<const uint8_t*>(r+d-R));
    }
    V zero=Q6_V_vzero(),invalid=Q6_V_vsplat_R(-1);
    VoteRank outer{zero,zero,invalid},inner=outer;
    for(int i=size;i<size+block-1;i++)lanes[i]=invalid;
    // Each match contributes one outer vote and, for a sample
    // inside the 5x5 square, one inner vote. 49 cannot carry into
    // the inner count. Only inner candidates can win the inner vote.
    uint16_t weight[size+block-1];
    if constexpr(R==3){
#pragma clang loop unroll(full)
        for(int i=0;i<size+block-1;i++){
            bool inside=i/width>=1 && i/width<width-1 && i%width>=1 && i%width<width-1;
            weight[i]=1+(int(inside)<<bits);
        }
    }
    V top=Q6_Vh_vsplat_R(mask<<bits);
    // Each first occurrence sees every matching displacement. Later
    // occurrences cannot score higher. In the 7x7 case the last two
    // positions are outside the inner square and cannot start a new
    // group of three, the minimum required to extend the vote.
#pragma clang loop unroll(disable)
    for(int base=0;base<size-(R==3?2:0);base+=block){
        V count[block]{};
#pragma clang loop unroll_count(2)
        for(int k=base;k<size;k++){
            V v=lanes[k],step=Q6_Vh_vsplat_R(R==3?weight[k]:1);
#pragma clang loop unroll(full)
            for(int u=0;u<block;u++)
                count[u]=Q6_Vh_condacc_QVhVh(Q6_Q_vcmp_eq_VhVh(lanes[base+u],v),count[u],step);
        }
#pragma clang loop unroll(full)
        for(int u=0;u<block;u++){
            int i=base+u;
            V key=lanes[i],order=Q6_Vh_vsplat_R(mask-i);
            V votes=Q6_Vh_vasl_VhR(count[u],bits);
            if constexpr(R==3)votes=Q6_V_vand_VV(votes,top);
            outer.consider(key,Q6_V_vor_VV(votes,order),invalid);
            if constexpr(R==3){
                if(weight[i]>1)inner.consider(key,Q6_V_vor_VV(Q6_V_vand_VV(count[u],top),order),invalid);
            }
        }
    }
    alignas(128) uint16_t result[2][64],local[2][64];
    outer.store(result);
    if constexpr(R==3)inner.store(local);
    for(int x=0;x<nx;x++){
        auto at=[&](int score){
            int index=mask-(score&mask);
            return field[y+index/width-R][x+index%width-R];
        };
        int n=result[0][x]>>bits,m=result[1][x]>>bits;
        if constexpr(R==3){
            Plan extension=resolve<3>(field,x,y,at(result[0][x]),m?at(result[1][x]):field[y][x],n,m,{});
            if(extension.layers){plans[x]=extension;continue;}
            n=local[0][x]>>bits;m=local[1][x]>>bits;
            plans[x]=resolve<2>(field,x,y,at(local[0][x]),m?at(local[1][x]):field[y][x],n,m,{});
        }else{
            plans[x]=resolve<R>(field,x,y,at(result[0][x]),m?at(result[1][x]):field[y][x],
                                n,m,R==2?Plan{}:plans[x]);
        }
    }
#else
    for(int x=0;x<nx;x++){
        if constexpr(R==3)plans[x]=vote<3>(field,x,y,vote<2>(field,x,y));
        else plans[x]=vote<R>(field,x,y,R==2?Plan{}:plans[x]);
    }
#endif
}
} // namespace zr::adaptive
