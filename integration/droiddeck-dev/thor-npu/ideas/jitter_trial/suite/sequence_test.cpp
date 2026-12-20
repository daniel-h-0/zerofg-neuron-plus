#include <cassert>
#include "../compositor/jitter_sequence.h"

int main() {
    const uint64_t start = 100000000;
    auto period = [=](uint64_t delay, uint64_t age) {
        return jsr_feedback_period(jsr_feedback_pack(start, start+delay), start, start+delay+age);
    };
    // All encodable waits, including quantization at both boundaries.
    // A stale observation must never slow the next present.
    for (uint64_t us = 0; us <= 65535; ++us) {
        const auto expected = us <= 9000 ? 25000 : us >= 14000 ? 26250 :
                              25000 + (us - 9000) / 4;
        assert(period(us * 1000, 0) == expected);
        assert(period(us * 1000, 50001000) == 25000);
    }
    assert(period(20000000, 50000000) == 26250);
    assert(period(20000000, 50001000) == 25000);
    assert(period(65536000, 0) == 25000);
    assert(!jsr_feedback_pack(start, start-1));
    auto sample = jsr_feedback_pack(start, start+12000000);
    assert(jsr_feedback_period(sample, start, start) == 25000);
    assert(jsr_feedback_period(sample, start+1000, start+12000000) == 25000);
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

    // Submission receipt for temporal routes without an NPU grid.
    jitter_shm_state r{};
    r.magic = JITTER_SHM_MAGIC; r.version = JITTER_SHM_VERSION;
    r.flags = JITTER_SHM_FLAG_ACTIVE; r.game_pid = 52; r.pad0 = JITTER_QUEUE_REQUEST;
    r.head_frame_idx = 40; r.seq_begin = r.seq_end = 82;
    const uint64_t t = 7000000000ull, soon = t + 5000000;
    r.slots[40%8].frame_idx = 40; r.slots[40%8].timestamp_ns = t;
    const jitter_queue_ack untouched{1,2,3,4,5,6};
    auto same = [](const jitter_queue_ack& x, const jitter_queue_ack& y) {
        return x.timestamp_ns==y.timestamp_ns && x.frame==y.frame && x.game_pid==y.game_pid &&
               x.seq==y.seq && x.interval_us==y.interval_us && x.seq_end==y.seq_end;
    };
    jitter_queue_ack a = untouched;
    assert(jsr_submit_offer(&r, JSR_RESTART, 40, soon, &a));
    assert(same(a, {t, 40, 52, 82, 16667, 82}));
    // The producer reads it as the matching receipt for frame 40.
    assert(jitter_queue_state({t, 40, 52, 82, 0, 82}, a) == 1);
    a = untouched;
    assert(jsr_submit_offer(&r, JSR_ADVANCE, 40, soon, &a) && same(a, {t, 40, 52, 82, 16667, 82}));
    for (int i=0; i<9; ++i) {
        jitter_shm_state v = r;
        int step = JSR_ADVANCE;
        uint64_t frame = 40, now = soon;
        if (i == 0) step = JSR_INACTIVE;
        if (i == 1) step = JSR_REPEAT;
        if (i == 2) frame = 39;             // a lagged phase is never the head
        if (i == 3) now = t + 100000000;    // stale
        if (i == 4) now = t - 1;
        if (i == 5) v.pad0 = 0;             // no request
        if (i == 6) v.game_pid = 0;
        if (i == 7) v.slots[40%8].frame_idx = 32; // overwritten head slot
        jitter_queue_ack b = untouched;
        assert(!jsr_submit_offer(i == 8 ? nullptr : &v, step, frame, now, &b));
        assert(same(b, untouched));
    }
    a = {t, 40, 52, 82, 16667, 82};
    assert(jsr_submit_current(&r, a, t + 20000000));
    for (int i=0; i<12; ++i) {
        jitter_shm_state v = r;
        jitter_queue_ack c = a;
        uint64_t now = t + 20000000;
        if (i == 0) v.flags = 0;                           // inactive
        if (i == 1) v.seq_begin = v.seq_end = 84;          // superseded
        if (i == 2) {                                      // newer frame
            v.head_frame_idx = 41;
            v.slots[41%8].frame_idx = 41; v.slots[41%8].timestamp_ns = t + 1000;
            v.seq_begin = v.seq_end = 84;
        }
        if (i == 3) ++v.game_pid;                          // another process
        if (i == 4) now = t + 100000000;                   // stale
        if (i == 5) v.magic = 0;
        if (i == 6) ++v.version;
        if (i == 7) ++v.slots[40%8].timestamp_ns;          // republished slot
        if (i == 8) v.seq_end = 84;                        // torn
        if (i == 9) c.seq = 0;
        if (i == 10) { v.seq_begin = v.seq_end = 83; c.seq = c.seq_end = 83; }
        if (i == 11) c.seq_end = 84;
        assert(!jsr_submit_current(&v, c, now));
    }
}
