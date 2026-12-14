// Convert the scheduler's requested times to one increasing rational
// grid. Preserve simple fractions (including thirds) exactly. No sorting,
// duplicate removal or endpoint clamping on behalf of the scheduler.
#pragma once
#include "../../adaptive/schedule.h"

namespace zr::link {
inline uint32_t encode(const float* phases,unsigned count) noexcept{
    if(!phases || !count || count>outputs)return 0;
    // Do not turn virtually identical phases into adjacent frames just
    // because they straddle a rounding boundary.
    float last=0;
    for(unsigned i=0;i<count;i++){
        if(!(phases[i]-last>=.5f/255 && phases[i]<=1.f-.5f/255))return 0;
        last=phases[i];
    }
    uint32_t result=0;
    double error=1;
    for(unsigned d=count+1;d<=255;d++){
        unsigned prev=0;
        uint32_t word=d;
        double max_error=0;
        for(unsigned i=0;i<count;i++){
            unsigned n=unsigned(double(phases[i])*d+.5);
            if(n<=prev || n>=d){max_error=1;break;}
            double diff=double(n)/d-phases[i];
            if(diff<0)diff=-diff;
            if(diff>max_error)max_error=diff;
            word|=n<<(8+i*8);
            prev=n;
        }
        if(max_error<error){
            error=max_error;
            result=word;
            if(error<=0.00000004)break;
        }
    }
    // Decline the pair when no common grid can represent the phases
    // within half of the finest step. Never substitute equal spacing.
    return error<=.5/255 ? result : 0;
}
} // namespace zr::link
