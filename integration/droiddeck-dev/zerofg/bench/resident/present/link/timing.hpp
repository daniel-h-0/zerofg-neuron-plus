// Local interpretation of an existing timed response. No wire fields.
#pragma once
#include "timing.h"
#include "wire.hpp"

namespace zr::link {
struct Timing {
    int marks[stamps]{};
    uint64_t a_id=0,b_id=0;

    void complete(uint64_t a,uint64_t b,bool split){
        // A split reply only contains DSP stamps for the tail. Never
        // compare those with the whole RPC or reuse the prior sample.
        a_id=split?0:a;
        b_id=b;
    }
    int read(uint64_t round_trip,uint64_t owner,zfn_pair_timing& out) const{
        out={};
        if(!a_id || !b_id || owner>round_trip || unsigned(marks[10])>1)return ZFN_INVALID;
        uint32_t dt[6];
        int last=0;
        for(int i=0;i<6;i++){
            if(marks[i]<last)return ZFN_INVALID;
            dt[i]=uint32_t(marks[i]-last);
            last=marks[i];
        }
        out={a_id,b_id,round_trip,owner,dt[0],dt[1],dt[2],dt[3],dt[4],dt[5],uint32_t(marks[10])};
        return ZFN_OK;
    }
};
} // namespace zr::link
