#include <cassert>
#include "../compositor/jitter_sequence.h"

int main() {
    static_assert(sizeof(jitter_shm_state) == 384);
    static_assert(sizeof(jitter_queue_ack) == 32);
    const jitter_queue_ack want{500000000, 88, 17, 178, 0, 178};
    jitter_queue_ack ack{500000000, 88, 17, 178, 21000, 178};
    assert(jitter_queue_state(want, ack) == 1);
    assert(jitter_queue_state(want, {}) == -1);
    for (int i=0; i<6; ++i) {
        auto r = ack;
        if (i == 0) ++r.game_pid;
        if (i == 1) ++r.seq_end;
        if (i == 2) --r.timestamp_ns;
        if (i == 3) ++r.frame;
        if (i == 4) r.interval_us = 25001;
        if (i == 5) r.interval_us = 16666;
        assert(jitter_queue_state(want, r) == -1);
    }
    --ack.frame; ack.timestamp_ns -= 20000000;
    ack.seq = ack.seq_end = 176;
    assert(jitter_queue_state(want, ack) == 0);
    ack.timestamp_ns -= 80000000;
    assert(jitter_queue_state(want, ack) == -1);
    uint32_t budget = 20833;
    for (int i=0;i<80;i++) budget = jsr_queue_interval(budget, 5000000);
    assert(budget == 16667);
    assert(jsr_queue_interval(budget, 8000000) == budget);
    assert(jsr_queue_interval(budget, 18000000) == budget + 1250);
    for (int i=0;i<80;i++) budget = jsr_queue_interval(budget, 30000000);
    assert(budget == 25000);
    assert(jsr_queue_interval(budget, 12000000) == 24875);
    jsr_history h{};
    jitter_shm_state s{};
    s.flags = JITTER_SHM_FLAG_ACTIVE | JITTER_SHM_FLAG_WGUARD;
    s.game_pid = 44; s.mode = 2; s.pattern = 1;
    s.target_w = 1280; s.target_h = 720;
    uint64_t time = 1000000000ull;
    auto put = [&](uint64_t i) -> jitter_shm_slot& {
        constexpr int x[] = {-2,6,-6,2}, y[] = {-6,-2,2,6};
        unsigned p = i%4;
        time += 16666667;
        s.head_frame_idx = i;
        auto& v = s.slots[i%8];
        v = {i,time,p,4,x[p],y[p],1,297};
        return v;
    };
    auto step = [&] { return jsr_sequence(&h, &s, s.head_frame_idx, time); };
    put(25);
    assert(!jitter_queue_request(&s, 1, 25, time));
    s.pad0 = JITTER_QUEUE_REQUEST;
    assert(jitter_queue_request(&s, 1, 25, time));
    assert(!jitter_queue_request(&s, 1, 24, time));
    assert(!jitter_queue_request(&s, 0, 0, time));
    s.flags ^= JITTER_SHM_FLAG_ACTIVE;
    assert(step() == JSR_INACTIVE);
    assert(jitter_queue_request(&s, 0, 0, time));
    assert(!jitter_queue_request(&s, 0, 0, time + 100000000));
    assert(!jitter_queue_request(&s, 0, 0, time - 1));
    assert(!h.count);
    s.flags ^= JITTER_SHM_FLAG_ACTIVE;
    s.pad0 = 0;
    // Use the frame order and phase metadata observed in the saved Gloomwood ledger.
    for (unsigned i=4105; i<=4112; ++i) {
        put(i);
        assert(step() == (i==4105 ? JSR_RESTART : JSR_ADVANCE));
        assert(step() == JSR_REPEAT && h.count == i-4104);
    }
    put(4114); assert(step()==JSR_RESTART && h.count==1);
    put(4113); assert(step()==JSR_RESTART && h.count==1);
    ++s.game_pid; assert(step()==JSR_RESTART);
    put(4114); s.flags ^= JITTER_SHM_FLAG_FLIP_Y; assert(step()==JSR_RESTART);
    put(4115); ++s.target_w; assert(step()==JSR_RESTART);
    put(4116).pid = 3; assert(step()==JSR_INACTIVE && !h.count);
    put(4117).jx_q16 = 0; assert(step()==JSR_INACTIVE);
    put(4118).applied_draws = 0; assert(step()==JSR_INACTIVE);
    put(4119).period = 8; assert(step()==JSR_INACTIVE);
    put(4120); time += 500000000; assert(step()==JSR_INACTIVE);
    put(4121).timestamp_ns++; assert(step()==JSR_INACTIVE);
    put(4122); s.pattern=2; assert(step()==JSR_INACTIVE);
    put(4123); s.pattern=5; assert(step()==JSR_INACTIVE);
    s.slots[4123%8].jx_q16 = 4; s.slots[4123%8].jy_q16 = 4;
    assert(step()==JSR_RESTART);
    assert(jsr_sequence(&h, nullptr, 0, time)==JSR_INACTIVE && h.count==0);
    jsr_sample b{12,11,time-100,3,1,3};
    assert(jsr_pair_valid(b,12,time,time-100));
    assert(!jsr_pair_valid(b,11,time,time-100));
    assert(!jsr_pair_valid(b,10,time,time-100));
    assert(!jsr_pair_valid(b,13,time,time-100));
    assert(!jsr_pair_valid(b,12,time-101,time-100));
    assert(!jsr_pair_valid(b,12,time+99999900,time-100));
    assert(!jsr_pair_valid(b,12,time,time-99));
    jsr_delay d{};
    for (int n=0;n<4;++n) {
        const int slots=jsr_history_slots(n&1,n&2);
        assert(slots==((n&1)?8:1)+(n>>1));
        for (int head=0;head<slots;head++) {
            for (int k=0;k<8;k++) {
                int slot=jsr_history_slot(slots,head,k);
                assert(slot>=0 && slot<slots && (slot+k)%slots==head);
                if ((n&2) && ((n&1) || k==0)) assert(slot!=(head+1)%slots);
            }
        }
    }
    for (int k=0;k<100;++k) {
        time+=16666667;
        jsr_sample in{500u+unsigned(k),100u+unsigned(k),time,k%9,k>=7,unsigned(k)%4};
        jsr_delay_push(&d,in);
        const int a=k?k-1:k;
        assert(d.display.head==a%9 && d.display.phase==unsigned(a)%4 && d.display.locked==(a>=7));
        assert(d.display.frame==100u+a && d.display.source==500u+a);
        if (k) {
            for (int j=0;j<8;j++) assert((d.display.head-j+9)%9!=in.head);
            const auto stamp=time-16666667;
            assert(jsr_pair_valid(d.display,in.source-1,time,stamp));
            assert(!jsr_pair_valid(d.display,in.source-2,time,stamp));
            assert(!jsr_pair_valid(d.display,in.source,time,stamp));
            assert(!jsr_pair_valid(d.display,in.source-1,time,stamp+1));
            assert(!jsr_pair_valid(d.display,in.source-1,stamp+100000000,stamp));
        }
    }
    jsr_delay_push(&d,{604,204,time+10,6,0,0});
    assert(d.display.source==604);
    jsr_delay_push(&d,{605,205,time+100000010,7,0,1});
    assert(d.display.source==605);
    assert(jsr_pair_too_late(42,40,1,10000000,16666667));
    assert(!jsr_pair_too_late(42,41,1,10000000,16666667));
    assert(!jsr_pair_too_late(42,40,0,10000000,16666667));
    assert(!jsr_pair_too_late(42,40,1,6000000,16666667));
    assert(!jsr_pair_too_late(42,40,1,10000000,33333333));
}
