#pragma once
#include "bank.h"
namespace zr::adaptive {
// Fallback for large turns in wide views. Consider a ray whose screen
// projection is n/p, where n is a unit direction and p is reciprocal
// radius in half-width units. With C=(x,y)/W and R=r/W in Bank, its
// endpoints lie at (n +/- (p*C + R*perp(n))) / (p -/+ k*dot(n,C)).
// Around p=5, the radial change is approximately (25+k)*dot(n,C)
// and the angular change is R+5*dot(perp(n),C). Twelve short spokes
// give a joint translation, curvature and roll proposal. The worker
// still fits and checks the original rectangular images.
struct Meridian {
    static constexpr int directions=12, radius=10, yaw=12, roll=6, samples=9;
    static constexpr int rows=radius*2+1, cols=yaw*2+1;
    static constexpr float arc=.22f, sweep=.035f;
    static constexpr int extent=radius+samples-1;
    static constexpr float d=.866025404f;
    static constexpr float east[directions]={1,d,.5f,0,-.5f,-d,-1,-d,-.5f,0,.5f,d};
    static constexpr float north(int i){return east[(i+9)%12];}
    const Eighth& a;
    const Eighth& b;
    static constexpr int pad=4,padded=cols+2*pad+3;
    // Four plausible values of 5/(25+k), shared by the proposal and vote.
    static constexpr float lenses[]={.037f,.062f,.103f,.154f};
    static constexpr int ceiling=72*samples;
    static_assert(directions*ceiling<65536 && padded==36);
    struct Patch {
        uint16_t cost[rows][padded];
        int best;
        int mean;
#ifdef __hexagon__
        // The last legal vote reads 16 half-words ending at the
        // right edge. Pad even the final direction to a full vector.
        uint8_t tail[88]{};
#endif
    } field[directions];
    struct Span {
        float inv[2*extent+1]{};
        constexpr Span(){
            // p is reciprocal radius in half-width units. Step by a
            // fixed angle in atan(p/sqrt(42)) around p=5, either way.
            constexpr float u=arc/67;
            constexpr float step=u*(1+14*u*u);
            float hi=5,lo=5;
            inv[extent]=1/hi;
            for(int n=1;n<=extent;n++){
                hi=(hi+42*step)/(1-hi*step);
                lo=(lo-42*step)/(1+lo*step);
                inv[extent+n]=1/hi;inv[extent-n]=1/lo;
            }
        }
    };
    // A fixed angular grid is shared by every real pair. At the
    // opposite yaw B uses exactly A's sample address. Store each
    // location once as row and column, including clipping at the edge.
    struct Locations {
        uint16_t points[directions][cols][2*extent+1]{};
        static_assert(ew<=256 && eh<=256);
        constexpr Locations(){
            Span path{};
            for(int dir=0;dir<directions;dir++){
                float u=east[dir],v=north(dir);
                for(int omega=-yaw;omega<=yaw;omega++){
                    for(int n=0;n<=2*extent;n++){
                        float rho=path.inv[n];
                        float x=u*rho,y=v*rho;
                        float t=omega*sweep*(.88f*rho+.024f);
                        int i=int(ew*.5f+(x+t*v)*(ew*.5f));
                        int j=int(eh*.5f+(y-t*u)*(ew*.5f));
                        i=i<0?0:i>=ew?ew-1:i;
                        j=j<0?0:j>=eh?eh-1:j;
                        points[dir][omega+yaw][n]=uint16_t(j*256+i);
                    }
                }
            }
        }
    };
    static void measure(void* ctx,int dir,int){
        auto& m=*static_cast<Meridian*>(ctx);
        auto& table=m.field[dir];
        static constexpr Locations locations{};
        const auto& taps=locations.points[dir];
        int smallest=1<<26,sum=0;
        for(int omega=-yaw;omega<=yaw;omega++){
            int a[2*extent+1],b[2*extent+1];
            for(int n=0;n<=2*extent;n++){
                auto pick=[](const Eighth& src,uint16_t pos){
                    return int(src.y[pos>>8][128+(pos&255)]);
                };
                a[n]=pick(m.a,taps[yaw+omega][n]);
                b[n]=pick(m.b,taps[yaw-omega][n]);
            }
            for(int r=-radius;r<=radius;r++){
                int score=0;
                for(int j=radius;j<=radius+2*(samples-1);j+=2)
                    score+=low(72,diff(a[j+r],b[j-r]));
                table.cost[r+radius][pad+omega+yaw]=uint16_t(score);
                sum+=score;
                smallest=low(smallest,score);
            }
        }
        for(auto& p:table.cost){
            for(int i=0;i<pad;i++)p[i]=p[pad];
            for(int i=pad+cols;i<padded;i++)p[i]=p[pad+cols-1];
        }
        table.mean=sum/(rows*cols);table.best=smallest;
    }
    struct Pick {
        int x=0,y=0,lens=0,spin=0,cost=1<<28;
        Bank proposal()const{
            float v=lenses[lens];
            return Bank{x*(arc*W/5)*v,y*(arc*W/5)*v,spin*(sweep*W),5/v-25};
        }
    };
    Pick best[rows]{};
    // Directions six apart receive reflected windows. Precompute
    // the position of each window once, in half-word units.
    static constexpr int center=pad+yaw-roll;
    static_assert(directions==12 && padded-16==2*center);
    struct Rays {
        uint16_t address[4][6]{};
    };
    struct Lattice {
        Rays rays[rows][rows]{};
        constexpr Lattice(){
            for(int y=-radius;y<=radius;y++){
                for(int x=-radius;x<=radius;x++){
                    auto& item=rays[y+radius][x+radius];
                    if(x*x+y*y>radius*radius)continue;
                    for(int j=0;j<6;j++){
                        int r=View::nearest(east[j]*x+north(j)*y);
                        float f=(east[j]*y-north(j)*x)*(arc/sweep);
                        for(int k=0;k<4;k++){
                            int u=View::nearest(f*lenses[k]);
                            int drift=u<-center?-center:u>center?center:u;
                            item.address[k][j]=uint16_t((radius+r)*padded+center+drift);
                        }
                    }
                }
            }
        }
    };
    static void vote(void* ctx,int slot,int){
        auto& m=*static_cast<Meridian*>(ctx);
        Pick& found=m.best[slot];
        int y=slot-radius;
#ifdef __hexagon__
        // Keep all 13 spins together. Each legal candidate receives a
        // distinct low half-word in the original x, lens, spin order.
        // The maximum cost is below 32768, so signed word minima keep
        // the first winner of every tied vote.
        static_assert(cols==25 && 2*roll+1<=16 && directions*ceiling<32768);
        static_assert(sizeof(Patch)>=rows*padded*sizeof(uint16_t)+128-32);
        static constexpr Lattice lattice{};
        alignas(128) static constexpr int order[32]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
        V ordinal;memcpy(&ordinal,order,128);
        V reject=Q6_V_vsplat_R(0x7fffffff),best_key=reject;
        for(int x=-radius;x<=radius;x++){
            if(x*x+y*y>radius*radius)continue;
            const auto& ray=lattice.rays[slot][x+radius];
            for(int k=0;k<4;k++){
                float norm=Pick{x,y,k,0}.proposal().momentum();
                if(norm>=.098f)continue;
                int reach=roll;
                while(reach && norm+reach*reach*sweep*sweep>=.098f)--reach;
                auto sample=[&](int j,int start){
                    return load(reinterpret_cast<const uint8_t*>(&m.field[j])+2*start);
                };
                V left=Q6_V_vzero(),right=left;
#pragma clang loop unroll(full)
                for(int j=0;j<6;j++){
                    int a=ray.address[k][j];
                    left=Q6_Vh_vadd_VhVh(left,sample(j,a));
                    right=Q6_Vh_vadd_VhVh(right,sample(j+6,2*(radius*padded+center)-a));
                }
                V total=Q6_Vh_vadd_VhVh(left,right);
                V tagged=Q6_V_lo_W(Q6_W_vshuff_VVR(total,Q6_V_vzero(),-2));
                V base=Q6_V_vsplat_R(((x+radius)*4+k)*16);
                V key=Q6_Vw_vadd_VwVw(tagged,Q6_Vw_vadd_VwVw(base,ordinal));
                auto used=Q6_Q_xor_QQ(Q6_Q_vsetq_R(4*(roll+reach+1)),Q6_Q_vsetq_R(4*(roll-reach)));
                best_key=Q6_Vw_vmin_VwVw(best_key,Q6_V_vmux_QVV(used,key,reject));
            }
        }
#pragma clang loop unroll(full)
        for(int d=32;d>=4;d>>=1)
            best_key=Q6_Vw_vmin_VwVw(best_key,Q6_V_vror_VR(best_key,d));
        int key=Q6_R_vextract_VR(best_key,0);
        if(key!=0x7fffffff && (key>>16)<found.cost)
            found={((key&65535)>>6)-radius,y,(key>>4)&3,(key&15)-roll,key>>16};
#else
        for(int x=-radius;x<=radius;x++){
            if(x*x+y*y>radius*radius)continue;
            const uint16_t* p[directions];
            float proj[directions];
            for(int j=0;j<directions;j++){
                int r=View::nearest(east[j]*x+north(j)*y);
                p[j]=m.field[j].cost[r+radius];
                proj[j]=(east[j]*y-north(j)*x)*(arc/sweep);
            }
            for(int k=0;k<4;k++){
                Pick test{x,y,k,0};
                float norm=test.proposal().momentum();
                if(norm>=.098f)continue;
                // Each little-endian lane represents one roll. Twelve
                // costs of at most 648 cannot carry into the next half-word.
                uint64_t lo=0,hi=0,l2=0,h2=0;
                for(int j=0;j<directions;j++){
                    int u=View::nearest(proj[j]*lenses[k])+yaw+pad-roll;
                    int base=high(0,low(padded-16,u));
                    uint64_t q,w,e,r;
                    memcpy(&q,p[j]+base,8);
                    memcpy(&w,p[j]+base+4,8);
                    memcpy(&e,p[j]+base+8,8);
                    memcpy(&r,p[j]+base+12,8);
                    lo+=q;hi+=w;l2+=e;h2+=r;
                }
                for(int n=0;n<=2*roll;n++){
                    int d=int(((n<4?lo:n<8?hi:n<12?l2:h2)>>((n&3)*16))&65535);
                    int w=n-roll;
                    if(d<found.cost && norm+w*w*sweep*sweep<.098f)found={x,y,k,w,d};
                }
            }
        }
#endif
    }
    template<class Run>
    static int recover(Turn& turn,const Job& j,View& target,Run run,Bank::Stencil* edges=nullptr){
        auto& m=*new(j.s->camera_storage<Meridian>()) Meridian{turn.a,turn.b,{}};
        int rc=run(measure,&m,directions);if(rc)return rc;
        if((rc=run(vote,&m,rows)))return rc;
        Pick first;int avg=0,best=0;
        for(auto& b:m.field){avg+=b.mean;best+=b.best;}
        for(auto& p:m.best)if(p.cost<first.cost)first=p;
        // The joint vote must recover a substantial part of the
        // improvement available to the twelve independent searches.
        if(avg<=best || first.cost*10>9*avg || 6*(avg-first.cost)<avg-best)return 0;
        auto z=first.proposal();
        View v;
        if((rc=z.fit(j,run,v,turn.levels,0,true,false,edges,Bank::Refine::Normal,Bank::goal(target))))return rc;
        Bank::consider(target,v);
        return 0;
    }
};
}
