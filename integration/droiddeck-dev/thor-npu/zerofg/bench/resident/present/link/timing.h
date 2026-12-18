// Diagnostic extension. Link against the client built with ZFN_PAIR_TIMING.
#pragma once
#include "inline.h"
#ifdef __cplusplus
extern "C" {
#endif

// Optional snapshot of the last completed batch. Read on the same serialized
// thread after success. The host round trip contains the owner's RPC time.
// The six non-overlapping DSP durations use raw hardware timer ticks and
// exclude per-pair VTCM acquisition and release. No new RPC or clock read.
typedef struct zfn_pair_timing {
    uint64_t a_id,b_id;
    uint64_t round_trip_ns,owner_ns;
    uint32_t input_ticks,prepare_ticks,search_ticks,plan_ticks,draw_ticks,flush_ticks;
    uint32_t cut;
} zfn_pair_timing;

// ZFN_INVALID before a completed call, after reset or a split delivery, or
// if timing is unavailable. Rejected input never replaces the prior sample.
// ZFN_FAILED after terminal failure. A non-null result is cleared on error.
int zfn_last_timing(const zfn_session* session,zfn_pair_timing* result);

#ifdef __cplusplus
}
#endif
