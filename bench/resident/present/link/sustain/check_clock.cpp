// Run the patched estimator with the presenter lifecycle and issue
// clock supplied by the test. No substitute for an actual surface run.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#ifdef NDEBUG
#error Run this test with assertions enabled.
#endif
#include <string>
#include <vector>
namespace cvars {
bool zerofg_phase_recovery = true;
bool zerofg_mfg_tick_retire = true;
}
struct Clock {
    bool one=true,locked=true,source_phase_reanchor_pending=false;
    uint64_t now=0;
    uint64_t stable_output_quantum_ns=8333333;
    uint64_t refresh=8333333;
    uint64_t semantic_epoch_origin_ns=1;
    Clock *main_surface_egress=this;
    uint64_t RefreshCycleNs(){return refresh;}
    uint64_t RateLockPeriodNs(){return locked?stable_output_quantum_ns*4:0;}
    uint64_t PresenterMonotonicTimeNs(){return now;}
    uint64_t SignedMagnitudeNs(int64_t x){return uint64_t(x<0?-x:x);}
    bool MfgOneRefreshPerOutput(){return one;}
    uint64_t PhaseRecoveryReferenceNs() const {return phase_recovery_trusted_period_ns;}
    enum class SourceReanchorRequestReason{kPhaseRecovery};
    uint64_t asked=0;
    const char* reason=nullptr;
    void RequestSourceReanchor(uint64_t period, SourceReanchorRequestReason){asked=period;}
#define XELOGI(...) do {reason=cause;(void)lag_median_ns;}while(0)
#include "logic.inc"
#undef XELOGI
    void record(uint64_t index,uint64_t issue,int64_t excess){
        now=issue;
        unsigned i=phase_recovery_sample_next;
        phase_recovery_sample_id[i]=index;
        phase_recovery_sample_issue_ns[i]=issue;
        phase_recovery_sample_epoch[i]=semantic_epoch_origin_ns;
        phase_recovery_sample_excess_ns[i]=excess;
        phase_recovery_sample_next=(i+1)%kPhaseRecoveryWindow;
        phase_recovery_sample_count=std::min(kPhaseRecoveryWindow,phase_recovery_sample_count+1);
    }
};

struct Trial {
    int64_t period=33333333;
    int64_t delta=2311;
    bool input_skip=false,change_epoch=false,paused=false;
    int64_t bias=0;
    int64_t jitter=0;
    bool fixed=true,enabled=true,exclusive=true,recovery=true;
    // Emulate only a perfect correction at the next sample. Hardware
    // must still test the actual safe reanchor, output queue and leads.
    bool apply=false;
    bool transient=false;
    int64_t delay(int i)const{
        uint32_t seed=uint32_t(i)*709607u;
        seed^=seed>>9;
        seed=seed*1664525u+1013904223u;
        return int64_t(int(seed%2003)-1001)*jitter/1001;
    }
    int exercise(const std::string& expect,int total=9000,int expect_at_least=1){
        Clock c;
        cvars::zerofg_mfg_tick_retire=enabled;
        cvars::zerofg_phase_recovery=recovery;
        c.locked=fixed;
        c.one=exclusive;
        int called=0,stage=0;
        int64_t active=period+delta;
        c.stable_output_quantum_ns=uint64_t(active)/4;
        c.refresh=uint64_t(period)/4;
        for(int i=0,id=0;i<total;i++){
            id+=(input_skip && i%101==99)?2:1;
            if(change_epoch && i%140==139)c.semantic_epoch_origin_ns++;
            int64_t origin=10000000000ll+id*period;
            if(transient && i>=200 && i<270)origin+=(i-200)*period/5000;
            int64_t sample=origin+delay(i);
            c.record(id,sample,bias);
            c.source_phase_reanchor_pending=paused;
            c.reason=nullptr;
            bool rc=c.ObservePhaseRecovery(active,period);
            if(!rc)continue;
            called++;
            if(stage++==0 && !expect.empty()){
                if(expect!=c.reason){std::cerr<<"first "<<c.reason<<" expected "<<expect<<" at "<<i<<"\n";std::abort();}
                if(expect=="T"){
                    assert(i>=315);
                    assert(std::abs(int64_t(c.asked)-period)<std::max<int64_t>(5,jitter/16));
                }
            }
            if(apply){active=c.asked;c.semantic_epoch_origin_ns++;}
        }
        if(expect.empty() ? called!=0 : called<expect_at_least){
            std::cerr<<"expected "<<expect<<" observed "<<called<<" times, delta "<<delta<<" jitter "<<jitter<<"\n";
            std::abort();
        }
        return called;
    }
};
int main(int argc,char** argv){
    if(argc==1){
        int cases=0;
        for(int64_t p:{16666667ll,25000000ll,33333333ll,41300000ll,50000000ll}){
            for(int sign:{-1,1}){
                Trial t;t.period=p;t.delta=sign*p/10000;
                t.apply=true;
                assert(t.exercise("T")==1);cases++;
                Trial slight=t;slight.jitter=4000;
                assert(slight.exercise("T")==1);cases++;
                Trial skip=t;skip.input_skip=true;skip.exercise("");cases++;
                Trial epoch=t;epoch.change_epoch=true;epoch.exercise("");cases++;
                Trial bound=t;bound.delta=sign*p/44000;bound.exercise("");cases++;
                Trial pending=t;pending.paused=true;pending.exercise("");cases++;
                Trial noise=t;noise.jitter=p/100;noise.exercise("");cases++;
                Trial lock=t;lock.fixed=false;lock.exercise("");cases++;
                Trial off=t;off.enabled=false;off.exercise("");cases++;
                Trial disabled=t;disabled.recovery=false;disabled.exercise("");cases++;
                Trial multi=t;multi.exclusive=false;multi.exercise("");cases++;
                Trial ordinary=t;ordinary.delta=sign*p/180;ordinary.exercise("F");cases++;
                Trial space=t;space.delta=0;space.bias=-100000000;space.exercise("L");cases++;
                Trial stable=t;stable.delta=0;stable.exercise("");cases++;
                Trial pulse=stable;pulse.transient=true;pulse.exercise("");cases++;
            }
        }
        std::cout<<cases<<" source-clock checks passed\n";
        return 0;
    }
    Clock c;c.stable_output_quantum_ns=uint64_t(std::stoull(argv[1]))/4;
    uint64_t id,issue;int step=0;
    while(std::cin>>id>>issue){
        c.record(id,issue,0);
        if(c.ObservePhaseRecovery(c.stable_output_quantum_ns*4,33333333)){
            std::cout<<step<<" "<<c.reason<<" "<<c.asked<<"\n";
            return 0;
        }
        step++;
    }
    std::cout<<"-\n";
}
