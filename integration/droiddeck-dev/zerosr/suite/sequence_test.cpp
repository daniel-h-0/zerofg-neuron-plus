#include <cassert>
#include <initializer_list>
#include "../compositor/jitter_sequence.h"

static void pending_test() {
    jitter_shm_state s{};
    s.magic = JITTER_SHM_MAGIC;
    s.version = JITTER_SHM_VERSION;
    s.flags = JITTER_SHM_FLAG_ACTIVE | JITTER_SHM_FLAG_FEEDBACK;
    s.mode = 2; s.pattern = 1; s.game_pid = 42;
    s.swap_w = s.target_w = 1280;
    s.swap_h = s.target_h = 720;
    s.seq_begin = s.seq_end = 2;
    s.pad0 = JITTER_QUEUE_REQUEST;
    s.pad1 = JITTER_IMAGES_PRESENT | (1u << 24) | 1;
    s.slots[0] = {0, 1000000, 0, 4, -2, -6, 1, 1};
    jitter_attachment a{1, 1, 2000000, 9, 1280, 720};
    jitter_attachment early{1, 2, 27000000, 10, 1280, 720};
    jsr_identity id{};
    uint64_t frame = 99;
    // Leaving the previous singleton visible until Present returns would
    // attribute this new, early attachment to the old frame on a cold read.
    assert(jsr_identify(&id, &early, &s, early.commit_ns, &frame) == JSR_LATEST && frame == 0);
    id = {};
    assert(jsr_identify(&id, &a, &s, a.commit_ns, &frame) == JSR_LATEST);
    jsr_history h{};
    assert(jsr_source_sequence(&h, &s, frame, a.commit_ns, &id) == JSR_RESTART);
    jitter_queue_ack old{}, current{};
    assert(jsr_submit_offer(&s, JSR_RESTART, frame, a.commit_ns, &old));
    s.head_frame_idx = 1;
    s.seq_end = 4;
    s.seq_begin = 4 ^ JITTER_PRESENT_PENDING;
    s.pad1 |= 2u << 3;
    s.slots[1] = {1, 26000000, 1, 4, 6, -2, 1, 1};
    assert(jsr_keep_anchor(&id, &early, &s));
    auto other = s;
    ++other.game_pid; assert(!jsr_keep_anchor(&id, &early, &other));
    other = s; other.pad1 += 1u << 24; assert(!jsr_keep_anchor(&id, &early, &other));
    other = s; ++other.slots[0].timestamp_ns; assert(!jsr_keep_anchor(&id, &early, &other));
    assert(jsr_identify(&id, &early, &s, early.commit_ns, &frame) == JSR_NO_MATCH && id.serial == 1);
    assert(jsr_source_sequence(&h, &s, 1, early.commit_ns, &id) == JSR_INACTIVE && h.count == 0);
    assert(!jsr_ack_current(&s, old, early.commit_ns, 1));
    assert(!jsr_submit_offer(&s, JSR_RESTART, 1, early.commit_ns, &current));
    s.seq_begin = s.seq_end;
    const auto later = early.commit_ns + 1000000;
    assert(jsr_identify(&id, &early, &s, later, &frame) == JSR_LATEST && frame == 1);
    assert(jsr_source_sequence(&h, &s, frame, later, &id) == JSR_RESTART && h.count == 1);
    assert(!jsr_ack_current(&s, old, later, 1));
    assert(jsr_submit_offer(&s, JSR_RESTART, frame, later, &current));
    assert(jsr_ack_current(&s, current, later, 1));
}

static void extended_identity_test() {
    jitter_shm_state s{};
    s.game_pid = 42; s.mode = 2; s.pattern = 1;
    s.swap_w = s.target_w = 1280;
    s.swap_h = s.target_h = 720;
    s.pad1 = JITTER_IMAGES_PRESENT | (1u << 24);
    s.flags = JITTER_SHM_FLAG_ACTIVE;
    jsr_identity id{};
    jsr_history h{};
    for (uint64_t i = 0; i < 70; ++i) {
        uint64_t stamp = 10000000 + i * 25000000;
        const unsigned slot = i % JITTER_SHM_RING;
        const unsigned code = 1 + i % 14;
        const unsigned shift = 3 * slot;
        auto p = jsr_phase_step(s.pattern, i % 4);
        s.seq_begin = s.seq_end = 2 * (i + 1);
        s.head_frame_idx = i;
        s.slots[slot] = {i, stamp, unsigned(i % 4), 4, p[0], p[1], 1, 1};
        s.pad1 &= ~(7u << shift);
        s.flags &= ~(7u << (shift + 8));
        if (code <= 7) s.pad1 |= code << shift;
        else s.flags |= (code - 7u) << (shift + 8);
        s.version = s.flags >> 8 ? JITTER_SHM_EXTENDED : JITTER_SHM_VERSION;
        assert(jitter_ledger_format(&s));
        if (i >= 7) {
            auto old = s;
            old.version = JITTER_SHM_VERSION;
            assert(!jitter_ledger_format(&old));
        }
        if (i) s.pad1 |= JITTER_PREVIOUS_ACK;
        assert(jitter_image_key(&s, i) == code);
        jitter_attachment a{123, i+1, stamp+1, 90+code, 1280, 720};
        uint64_t selected = 0;
        if (code > 7) {
            auto legacy = s;
            legacy.flags &= JITTER_PHASE_MASK;
            assert(!jitter_ledger_format(&legacy));
            auto trial = id;
            assert(jsr_identify(&trial, &a, &legacy, stamp+2, &selected) == JSR_NO_MATCH);
            auto malformed = s;
            malformed.pad1 |= 1u << shift;
            assert(!jitter_ledger_format(&malformed));
            assert(!jitter_image_key(&malformed, i));
            assert(jsr_identify(&trial, &a, &malformed, stamp+2, &selected) == JSR_NO_MATCH);
        }
        assert(jsr_identify(&id, &a, &s, stamp+2, &selected) == JSR_LATEST);
        assert(selected == i);
        assert(jsr_source_sequence(&h, &s, i, stamp+2, &id) == (i ? JSR_ADVANCE : JSR_RESTART));
        assert(h.count == (i < 8 ? i + 1 : 8));
    }
    for (unsigned k = 1; k <= 14; ++k)
        assert(id.image[k].hits == 2 && id.image[k].buffer == 90+k);
}

static void identity_test() {
    jsr_identity id{};
    jitter_shm_state s{};
    s.game_pid = 616;
    s.swap_w = 1280;
    s.swap_h = 720;
    s.pad1 = JITTER_IMAGES_PRESENT | (1u << 24);
    const uint64_t ms = 1000000;
    uint64_t use = 0;
    auto publish = [&](uint64_t f) {
        s.head_frame_idx = f;
        auto &sl = s.slots[f % JITTER_SHM_RING];
        sl.frame_idx = f;
        sl.timestamp_ns = f * ms;
        unsigned shift = 3 * (f % JITTER_SHM_RING);
        s.pad1 = (s.pad1 & ~(7u << shift)) | ((1 + f % 3) << shift);
    };
    auto commit = [&](uint64_t f) {
        return jitter_attachment{4, 77 + f, f * ms + 1, 50 + f % 3, 1280, 720};
    };
    auto identify = [&](jitter_attachment a) {
        return jsr_identify(&id, &a, &s, s.head_frame_idx * ms + ms/2, &use);
    };
    publish(1);
    publish(2);
    auto cold = commit(1);
    cold.commit_ns = 2 * ms + 1;
    assert(identify(cold) == JSR_NO_MATCH && id.uncertain && !use);
    assert(identify(cold) == JSR_NO_MATCH && !use);
    auto caught_up = commit(2);
    ++caught_up.commit_ns;
    assert(identify(caught_up) == JSR_LATEST && use == 2 && !id.uncertain);
    id = {};
    assert(identify(commit(1)) == JSR_TIMED && use == 1);
    id = {};
    s.pad1 |= JITTER_PREVIOUS_ACK;
    assert(identify(commit(2)) == JSR_LATEST && use == 2);
    id = {};
    s.pad1 = JITTER_IMAGES_PRESENT | (1u << 24);
    for (uint64_t f = 1; f <= 12; ++f) {
        publish(f);
        assert(identify(commit(f)) == JSR_LATEST && use == f);
        if (f == 4) {
            for (auto &b : id.image) assert(!b.hits);
            s.pad1 |= JITTER_PREVIOUS_ACK;
        }
    }
    assert(id.image[1].hits == 2);
    const auto trained = id;
    publish(13);
    publish(14);
    // The callback already arrived, but the compositor hasn't read it yet.
    assert(identify(commit(13)) == JSR_TIMED && use == 13);
    assert(identify(commit(13)) == JSR_SAME && use == 13);
    auto bad = commit(13);
    ++bad.buffer;
    assert(identify(bad) == JSR_NO_MATCH);
    assert(identify(commit(14)) == JSR_LATEST && use == 14);

    // Both publications already arrived at the callback. Match by buffer
    // in either direction, or fail closed on missing/conflicting bindings.
    id = trained;
    auto late = commit(13);
    late.commit_ns = 14 * ms + 1;
    assert(identify(late) == JSR_BUFFER && use == 13);
    id = trained;
    late.buffer = commit(14).buffer;
    assert(identify(late) == JSR_BUFFER && use == 14);
    id = trained;
    late.buffer = 99;
    assert(identify(late) == JSR_NO_MATCH);
    late.buffer = commit(13).buffer;
    id.image[2].hits = 1;
    assert(identify(late) == JSR_NO_MATCH);
    id = trained;
    auto backwards = commit(13);
    backwards.serial -= 2;
    assert(identify(backwards) == JSR_NO_MATCH);
    assert(identify(commit(15)) == JSR_NO_MATCH);
    bad = commit(14);
    bad.width = 1;
    assert(identify(bad) == JSR_NO_MATCH);
    s.slots[13 % JITTER_SHM_RING].timestamp_ns = 11 * ms;
    assert(identify(commit(14)) == JSR_NO_MATCH);
    publish(13);
    publish(14);
    assert(identify(commit(14)) == JSR_LATEST && use == 14); // merged
    id = trained;
    publish(15);
    publish(16);
    // A backlog of three new publications is not a one-frame phase lag.
    assert(identify(commit(13)) == JSR_TIMED && use == 13);
    auto two_back = commit(14);
    two_back.commit_ns = 16 * ms + 1;
    assert(identify(two_back) == JSR_BUFFER && use == 14);
    auto expired = commit(15);
    assert(identify(expired) == JSR_NO_MATCH); // callback clock regressed
    expired.commit_ns = 0;
    assert(identify(expired) == JSR_NO_MATCH);
    id = trained;
    const uint32_t word = s.pad1;
    s.pad1 &= ~(7u << (3u * (14 % JITTER_SHM_RING)));
    assert(identify(commit(13)) == JSR_NO_MATCH);
    s.pad1 = word;
    id = trained;
    late.commit_ns = 16 * ms + 1;
    assert(identify(late) == JSR_NO_MATCH); // same image in two eligible slots
    assert(id.uncertain && id.frame == 13 && identify(late) == JSR_NO_MATCH);
    auto unknown = commit(14);
    unknown.commit_ns = 16 * ms + 2;
    unknown.buffer = 99;
    assert(identify(unknown) == JSR_NO_MATCH && id.uncertain && id.frame == 14);
    unknown = commit(15);
    unknown.commit_ns = 16 * ms + 3;
    assert(identify(unknown) == JSR_BUFFER && use == 15 && !id.uncertain);
    id = trained;
    for (int f = 17; f <= 20; ++f) publish(f);
    assert(identify(commit(20)) == JSR_NO_MATCH); // anchor overwritten
    for (int change = 0; change < 3; ++change) {
        id = trained;
        auto fresh = commit(20);
        if (change == 0) ++fresh.surface;
        if (change == 1) ++s.game_pid;
        if (change == 2) s.pad1 ^= 2u << 24;
        assert(identify(fresh) == JSR_LATEST && use == 20);
        for (auto &b : id.image) assert(!b.hits);
        s.game_pid = 616;
    }
    id = {};
    s.pad1 &= ~JITTER_PREVIOUS_ACK;
    assert(identify(commit(20)) == JSR_NO_MATCH && !id.serial); // full ring, no anchor
    s.pad1 = 0;
    assert(identify(commit(20)) == JSR_NO_MATCH);
}

// Switching caps can leave a fresh commit more than 100 ms after the
// last accepted one. The full ring can no longer bootstrap from scratch.
static void resume_test() {
    constexpr uint64_t ms = 1000000;
    jitter_shm_state s{};
    s.seq_begin = s.seq_end = 40;
    s.magic = JITTER_SHM_MAGIC; s.version = JITTER_SHM_VERSION;
    s.game_pid = 42; s.flags = JITTER_SHM_FLAG_ACTIVE; s.mode = 2; s.pattern = 1;
    s.target_w = s.swap_w = 1280;
    s.target_h = s.swap_h = 720;
    s.pad1 = JITTER_IMAGES_PRESENT | (2u << 24) | JITTER_PREVIOUS_ACK;
    auto publish = [&](uint64_t f, uint64_t t) {
        auto p = (uint32_t)(f % 4);
        auto off = jsr_phase_step(1,p);
        auto pos = f % JITTER_SHM_RING;
        s.slots[pos] = {f, t*ms, p, 4, off[0], off[1], 1, 1};
        s.pad1 = (s.pad1 & ~(7u << (3*pos))) | ((1u+(uint32_t)(f%3)) << (3*pos));
        s.head_frame_idx = f;
        s.seq_begin = s.seq_end += 2;
        return jitter_attachment{9, 100+f, t*ms+1, 17+f%3, 1280, 720};
    };
    jsr_identity proof{};
    jsr_history h{};
    uint64_t pick = 0;
    for (unsigned i=1; i<=12; ++i) {
        auto a = publish(i,i*25);
        assert(jsr_identify(&proof,&a,&s,a.commit_ns,&pick)==JSR_LATEST && pick==i);
        proof.owner = 42;
        assert(jsr_source_sequence(&h,&s,pick,a.commit_ns,&proof)==(i==1?JSR_RESTART:JSR_ADVANCE));
    }
    assert(h.count==8 && proof.image[1].hits==2);
    s.pad1 &= ~JITTER_PREVIOUS_ACK;
    {
        // One new consumer attachment per publication but the producer
        // stays ahead by one. Time alone can prove some of the pairs.
        // Others straddle both publications. No producer receipt can
        // bootstrap learning here.
        const auto original = s;
        auto lag = proof;
        for (auto &b : lag.image) b = {};
        auto cur = publish(13,325);
        for (unsigned i=13;i<=26;++i) {
            auto next = publish(i+1,25*(i+1));
            auto incoming = cur;
            const bool ambiguous = !(i&1);
            if (ambiguous) incoming.commit_ns = next.commit_ns;
            auto test = lag;
            const auto image = jitter_image_key(&s,i);
            const auto got = jsr_identify(&test,&incoming,&s,next.commit_ns,&pick);
            if (ambiguous && i<22) {
                assert(got==JSR_NO_MATCH && test.uncertain && test.frame==i);
                assert(test.image[image].hits==lag.image[image].hits);
            } else {
                assert(got==(ambiguous ? JSR_BUFFER : JSR_TIMED) && pick==i);
                assert(test.image[image].hits==(i<=17 ? 1u : 2u));
                const auto repeat = test;
                assert(jsr_identify(&test,&incoming,&s,next.commit_ns,&pick)==JSR_SAME);
                assert(test.image[image].hits==repeat.image[image].hits);
            }
            if (i==13) {
                // None of these untrusted or stale observations may teach
                // a binding, even if a single timestamp remains eligible.
                for (int k=0;k<10;++k) {
                    auto suspect=lag;
                    auto state=s;
                    auto input=incoming;
                    if (k==0) suspect.owner=0;
                    if (k==1) state.magic=0;
                    if (k==2) state.flags=0;
                    if (k==3) state.version=99;
                    if (k==4) state.seq_begin=state.seq_end=1;
                    if (k==5) state.seq_begin=state.seq_end=0;
                    if (k==6) state.slots[i%8].timestamp_ns=input.commit_ns;
                    if (k==7) state.pad1 &= ~(7u<<(3*(12%8)));
                    if (k==8) state.slots[i%8].applied_passes=0;
                    if (k==9) state.slots[i%8].period=0;
                    jsr_identify(&suspect,&input,&state,next.commit_ns,&pick);
                    assert(!suspect.image[image].hits);
                }
            }
            lag=test;
            cur=next;
        }
        for (int i=1;i<=3;++i) assert(lag.image[i].hits==2);
        s=original;
    }
    {
        // A cold pipeline recorded frame 12 for over two seconds. The
        // first new commit that can be timed is one behind publication.
        // Both buffers were confirmed before the recording. An older
        // match can rebuild history, never acknowledge the head.
        const auto original = s;
        auto marked = proof;
        jsr_record_bound(&marked,12,2730*ms);
        assert(marked.recorded==2730*ms);
        publish(13,2630);
        publish(14,2680);
        publish(15,2700);
        auto behind = publish(16,2745);
        const auto ahead = publish(17,2770);
        const uint64_t now = 2775*ms;
        auto resumed = marked;
        assert(jsr_identify(&resumed,&behind,&s,now,&pick)==JSR_TIMED && pick==16);
        behind.commit_ns = now;
        auto reject = [&](jsr_identity id, jitter_attachment att, jitter_shm_state state) {
            uint64_t none = 71;
            assert(jsr_identify(&id,&att,&state,now,&none)==JSR_NO_MATCH && none==71);
            assert(id.frame==12 && id.serial==112);
        };
        reject(proof,behind,s);
        for (int i=0;i<16;++i) {
            auto id = marked;
            auto att = behind;
            auto state = s;
            if (i==0) id.image[2].hits=1;
            if (i==1) id.image[3].hits=1;
            if (i==2) id.image[3].buffer=att.buffer;
            if (i==3) att.buffer=ahead.buffer;
            if (i==4) --att.serial;
            if (i==5) id.recorded=2746*ms;
            if (i==6) id.recorded=2675*ms;
            if (i==7) --state.slots[0].frame_idx;
            if (i==8) state.slots[0].timestamp_ns=now+1;
            if (i==9) state.pad1 &= ~(7u<<21);
            if (i==10) state.pad1=(state.pad1 & ~7u) | 3u;
            if (i==11) id.uncertain=1;
            if (i==12) att.commit_ns=2745*ms-1;
            if (i==13) id.image[1].buffer=att.buffer;
            if (i==14) --state.slots[4].timestamp_ns;
            if (i==15) id.recorded=2745*ms;
            reject(id,att,state);
        }
        resumed = marked;
        assert(jsr_identify(&resumed,&behind,&s,now,&pick)==JSR_BUFFER && pick==16);
        assert(resumed.resumed && !resumed.recorded && resumed.frame!=s.head_frame_idx);
        for (auto b: resumed.image) assert(!b.hits);
        auto rebuilt=h;
        assert(jsr_source_sequence(&rebuilt,&s,pick,now,&resumed)==JSR_RESTART && rebuilt.count==1);
        auto catchup=publish(18,2790);
        assert(jsr_identify(&resumed,&catchup,&s,catchup.commit_ns,&pick)==JSR_LATEST && pick==18);
        s=original;
    }
    auto a = publish(13,400);
    auto refuse = [&](jsr_identity id, jitter_attachment att, jitter_shm_state state, uint64_t now) {
        uint64_t none = 77;
        assert(jsr_identify(&id,&att,&state,now,&none)==JSR_NO_MATCH && none==77);
    };
    refuse({},a,s,a.commit_ns);
    auto id = proof;
    id.uncertain = 1;
    refuse(id,a,s,a.commit_ns);
    id = proof; id.owner = 0;
    refuse(id,a,s,a.commit_ns);
    // The independent adaptive route still starts cold on a genuine
    // singleton. It cannot borrow the guarded route's anchor.
    auto single = s;
    single.pad1 &= ~JITTER_IMAGES_MASK | (7u<<15);
    assert(jsr_identify(&id,&a,&single,a.commit_ns,&pick)==JSR_LATEST && pick==13);
    for (int i=0; i<18; ++i) {
        auto bad = a;
        auto state = s;
        if (i==0) ++bad.surface;
        if (i==1) ++bad.serial;
        if (i==2) --bad.serial;
        if (i==3) --bad.width;
        if (i==4) bad.commit_ns -= 2;
        if (i==5) ++bad.buffer;
        if (i==6) ++state.game_pid;
        if (i==7) state.pad1 ^= 1u<<24;
        if (i==8) ++state.slots[4].timestamp_ns;
        if (i==9) ++state.seq_end;
        if (i==10) state.pad1 &= ~(7u<<12);
        if (i==11) ++state.slots[4].frame_idx;
        if (i==12) state.seq_begin = state.seq_end = 0;
        if (i==13) state.seq_begin = state.seq_end = 1;
        if (i==14) state.flags &= ~JITTER_SHM_FLAG_ACTIVE;
        if (i==15) state.magic = 0;
        if (i==16) ++state.version;
        if (i==17) bad.buffer = 17;
        refuse(proof,bad,state,a.commit_ns);
        if (i==10) refuse({},bad,state,a.commit_ns);
    }
    refuse(proof,a,s,a.commit_ns+100*ms);
    id = proof;
    assert(jsr_identify(&id,&a,&s,a.commit_ns,&pick)==JSR_LATEST && pick==13);
    for (auto b : id.image) assert(!b.hits);
    assert(jsr_source_sequence(&h,&s,pick,a.commit_ns,&id)==JSR_RESTART && h.count==1);
    assert(jsr_identify(&id,&a,&s,a.commit_ns,&pick)==JSR_SAME);
    assert(jsr_source_sequence(&h,&s,pick,a.commit_ns,&id)==JSR_REPEAT);
    for (unsigned i=14; i<=20; ++i) {
        a = publish(i,400+25*(i-13));
        auto delayed = proof;
        auto result = jsr_identify(&delayed,&a,&s,a.commit_ns,&pick);
        if (i==20) assert(result==JSR_NO_MATCH); // proof overwritten
        else {
            assert(result==JSR_LATEST && pick==i);
            auto fewer = a; --fewer.serial;
            refuse(proof,fewer,s,a.commit_ns);
            auto hole = s; hole.slots[5].timestamp_ns = 0;
            refuse(proof,a,hole,a.commit_ns);
        }
        assert(jsr_identify(&id,&a,&s,a.commit_ns,&pick)==JSR_LATEST && pick==i);
        assert(jsr_source_sequence(&h,&s,pick,a.commit_ns,&id)==JSR_ADVANCE);
    }
    assert(h.count==8);
    // The last bound is no longer usable after half a second even
    // when the two clocks advanced identically through a long stall.
    a = publish(21,1075);
    refuse(id,a,s,a.commit_ns);
    // The first switch into a new resolve can spend two seconds
    // recording an already identified source. The next fresh commit
    // can span several publications, all still visible in the ring.
    auto late = id;
    jsr_record_bound(&late,19,2595*ms);
    jsr_record_bound(&late,20,600*ms);
    assert(!late.recorded);
    publish(21,2570);
    publish(22,2580);
    a = publish(23,2598);
    refuse(late,a,s,a.commit_ns);
    jsr_record_bound(&late,20,2595*ms);
    assert(late.recorded==2595*ms);
    auto bad = late;
    bad.recorded = a.commit_ns+1;
    refuse(bad,a,s,a.commit_ns);
    bad = late;
    bad.recorded = a.commit_ns-100*ms;
    refuse(bad,a,s,a.commit_ns);
    auto hole = s;
    hole.slots[6].timestamp_ns = 0;
    refuse(late,a,hole,a.commit_ns);
    auto mismatch = a;
    --mismatch.serial;
    refuse(late,mismatch,s,a.commit_ns);
    mismatch = a;
    ++mismatch.buffer;
    // After the earlier gap no consecutive acknowledged pair has
    // relearned a binding. Supply a known one for the conflict test.
    bad = late;
    bad.image[1+23%3] = {a.buffer,2};
    refuse(bad,mismatch,s,a.commit_ns);
    assert(jsr_identify(&late,&a,&s,a.commit_ns,&pick)==JSR_LATEST && pick==23);
    assert(!late.recorded && late.resumed);
    assert(jsr_source_sequence(&h,&s,pick,a.commit_ns,&late)==JSR_RESTART && h.count==1);
    a = publish(24,3300);
    refuse(late,a,s,a.commit_ns);
}

static void cycle_test() {
    jsr_acc_label labels[9]{};
    for (int delay=0; delay<=1; ++delay) {
        const int slots=8+delay;
        for (int head=0; head<slots; ++head) for (unsigned start=0; start<4; ++start) {
            int newest=(head+delay)%slots;
            auto ready=[&](int count, int depth) {
                return jsr_source_cycle(labels, slots, newest, head, count, depth);
            };
            for (unsigned pattern : {1u, 5u}) {
                for (int i=0; i<5; ++i)
                    labels[jsr_history_slot(slots, head, i)]={pattern, (start+4-i)&3, 1, 3};
                assert(ready(4+delay, 4));
                assert(!ready(3+delay, 4));   // discontinuous source
                assert(!ready(8, 3));         // not enough distinct resolves
                assert(!jsr_has_sources(slots, newest, head, 4+delay, 5));
                assert(jsr_has_sources(slots, newest, head, 5+delay, 5));
                assert(jsr_same_projection(&labels[head], &labels[jsr_history_slot(slots,head,4)], 4));
                for (int i=1; i<4; ++i) {
                    auto &v=labels[jsr_history_slot(slots, head, i)];
                    const auto saved=v;
                    v.yflip=0; assert(!ready(8, 4)); v=saved;
                    v.rotation=2; assert(!ready(8, 4)); v=saved;
                    v.pattern=6-pattern; assert(!ready(8, 4)); v=saved;
                    v.pid^=1; assert(!ready(8, 4)); v=saved;
                }
                labels[head].pattern=0;
                assert(!ready(8, 4));
            }
        }
    }
    assert(!jsr_has_sources(3, 2, 2, 4, 4));
    assert(!jsr_has_sources(4, 0, 3, 5, 4));   // input overwrote the oldest tap
}

// A producer gap is different from an unreported slip in the jitter
// clock. After three misses the new projection even has the same phase
// as the last one. Use the actual frame and receipt, never just the phase.
static void source_gap_test() {
    for (unsigned pattern : {1u, 5u}) for (unsigned start = 0; start < 8; ++start)
    for (int delay : {0, 1}) {
        jitter_shm_state s{};
        s.magic = JITTER_SHM_MAGIC;
        s.version = JITTER_SHM_VERSION;
        s.flags = JITTER_SHM_FLAG_ACTIVE | JITTER_SHM_FLAG_FEEDBACK;
        s.mode = 2; s.pattern = pattern; s.game_pid = 44;
        s.pad0 = JITTER_QUEUE_REQUEST;
        s.target_w = s.swap_w = 1280;
        s.target_h = s.swap_h = 720;
        jsr_history history{};
        jsr_identity id{};
        id.surface = 8; id.chain = 1u << 24;
        jitter_queue_ack prior{};
        jsr_acc_label labels[JITTER_SHM_RING + 1]{};
        const int slots = jsr_history_slots(1, delay);
        int newest = 0;
        unsigned available = 0;
        uint64_t frame = 32 + start, now = 1000000000ull;
        auto arrive = [&](unsigned missing, bool stall = false) {
            const auto previous = frame;
            for (unsigned i = 0; i <= missing; ++i) {
                ++frame;
                now += stall ? 500000000ull : 16666667ull;
                unsigned p = frame & 3;
                const auto *j = jsr_phase_step(pattern, p);
                s.head_frame_idx = frame;
                s.seq_begin = s.seq_end = s.seq_end + 2;
                s.slots[frame % JITTER_SHM_RING] = {frame, now, p, 4, j[0], j[1], 1, 297};
            }
            if (missing == 3) assert((frame & 3) == (previous & 3));
            const int step = jsr_source_sequence(&history, &s, frame, now, &id);
            const bool restart = !available || missing || stall;
            assert(step == (restart ? JSR_RESTART : JSR_ADVANCE));
            if (restart) available = 0;
            ++available;
            assert(history.count == available && history.frame == frame);
            assert(!jsr_ack_current(&s, prior, now, 1));
            assert(jsr_submit_offer(&s, step, frame, now, &prior));
            assert(jsr_ack_current(&s, prior, now, 1));
            const auto repeat = jsr_source_sequence(&history, &s, frame, now + 1, &id);
            assert(repeat == JSR_REPEAT && history.count == available);
            assert(!jsr_submit_offer(&s, repeat, frame, now + 1, &prior));

            // Keep stale labels in the ring. A delayed display needs a
            // full cycle *behind* the newest pending worker request.
            newest = (newest + 1) % slots;
            labels[newest] = {pattern, unsigned(frame & 3), 1, 0};
            const int head = jsr_history_slot(slots, newest, delay);
            assert(!!jsr_source_cycle(labels, slots, newest, head, history.count, 4) ==
                   (available >= 4u + delay));
        };
        for (int i = 0; i < 5; ++i) arrive(0);
        for (unsigned lost : {3u, 1u, 2u, 7u, 3u}) {
            arrive(lost);
            if (lost == 3) arrive(3);
            for (int i = 0; i < 4; ++i) arrive(0);
        }
        arrive(0, true);
        for (int i = 0; i < 4; ++i) arrive(0);
    }
}

int main() {
    source_gap_test();
    extended_identity_test();
    pending_test();
    identity_test();
    resume_test();
    cycle_test();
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
    // Consecutive frame IDs and identical dimensions cannot carry
    // temporal history across a new surface, chain or untagged route.
    jsr_identity source{};
    source.surface = 8;
    source.chain = 1u << 24;
    auto tagged = [&](uint64_t f) {
        put(f);
        return jsr_source_sequence(&h, &s, f, time, &source);
    };
    assert(tagged(39) == JSR_RESTART && tagged(40) == JSR_ADVANCE);
    ++source.surface;
    assert(tagged(41) == JSR_RESTART && h.count == 1);
    source.chain = 2u << 24;
    assert(tagged(42) == JSR_RESTART && h.count == 1);
    put(43); assert(step() == JSR_RESTART && h.count == 1);
    assert(tagged(44) == JSR_RESTART && h.count == 1);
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
    assert(jsr_ack_current(&r, a, t + 20000000, 1));
    assert(!jsr_ack_current(&r, a, t + 20000000, 0));
    jitter_shm_state inactive = r;
    inactive.flags = 0;
    assert(jsr_ack_current(&inactive, a, t + 20000000, 0));
    inactive.head_frame_idx = 41;
    inactive.slots[41%8].frame_idx = 41;
    inactive.slots[41%8].timestamp_ns = t + 1000;
    assert(!jsr_ack_current(&inactive, a, t + 20000000, 0));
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
        assert(!jsr_ack_current(&v, c, now, 1));
    }
}
