// Android inline interpolation. C ABI, one serialized owner per session.
// No loader, platform service, compositor or presentation engine included.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct zfn_session zfn_session;
struct AHardwareBuffer;

enum { ZFN_OK=0, ZFN_INVALID=1, ZFN_FAILED=2 };
enum { ZFN_INPUTS=3, ZFN_SLOTS=9, ZFN_OUTPUTS=3 };

typedef struct zfn_options {
    int32_t width,height;    // 1280x720 or 1920x1080
    int32_t mode;            // 52 or later with explicit phase support
    int32_t workers,corner;  // 1..4, 1..3
} zfn_options;

typedef struct zfn_pair {
    uint64_t a_id,b_id; // nonzero content identities, never buffer indices
    int32_t a,b;        // two different input slots in [0, 3)
    uint32_t count;     // 1..3
    int32_t output[ZFN_OUTPUTS]; // distinct slots in [3, 9)
    float phase[ZFN_OUTPUTS];    // strictly increasing, inside (0, 1)
} zfn_pair;

// Takes ownership of the preconnected trusted SOCK_SEQPACKET descriptor,
// even on failure. The worker must match the requested geometry.
int zfn_open(zfn_session** result,int owned_fd,const zfn_options* options);

// Opt-in cache placement for sharing the DSP with a second workload.
// Direct uses the supplied planes and ordinary session memory. Levels
// requests only two small motion pyramids in VTCM. Neither retries with
// a larger allocation. Old owners reject both requests at the handshake.
// Pair borrows the full geometry-specific cache only for the timed RPC.
// Serialize this profile with HTP inference. The DSP rejects a failed
// acquisition instead of generating a frame with another policy.
enum { ZFN_CACHE_DEFAULT=0, ZFN_CACHE_DIRECT=1, ZFN_CACHE_LEVELS=2, ZFN_CACHE_PAIR=3 };
int zfn_open_cached(zfn_session** result,int owned_fd,const zfn_options* options,int cache);

// Borrowed linear RGBA8 handles, stable until zfn_close. The caller owns
// all graphics synchronization, including external queue-family transfers.
struct AHardwareBuffer* zfn_image(zfn_session* session,int32_t slot);

// Blocking. Complete both input writes and all old uses of the selected
// output slots before entering. No access to these slots until success.
// ZFN_INVALID declines an invalid pair before dispatch. ZFN_FAILED is
// terminal. In either case no output of this pair may be presented.
int zfn_generate(zfn_session* session,const zfn_pair* pair);

// Opt in at connection time. A worker and owner that do not support two
// completion points refuse this handshake. Ordinary zfn_open is unchanged.
int zfn_open_progressive(zfn_session** result,int owned_fd,const zfn_options* options);

// As in zfn_generate, with one early notification for pairs with 2 or 3
// outputs. The callback can submit output[0] for reading. Only that plane
// is ready. Keep both inputs and all other outputs untouched until return.
// A later failure invalidates the remaining outputs, never the one already
// released. A single-output pair needs no callback. Do not re-enter, block
// or throw in the callback. The caller must drain before closing as usual.
typedef void (*zfn_ready)(void* context);
int zfn_generate_progressive(zfn_session* session,const zfn_pair* pair,zfn_ready first,void* context);

// Optional source-time extension, mode 69 or later. Set progressive to
// 0 or 1. Use only zfn_generate_clocked with this session. Pass the two
// real frames' sampling times on one monotonic timeline in nanoseconds.
// The first time may be zero. Require 0 < b_ns - a_ns <= UINT32_MAX.
// The previous slot, ID and sample time must all agree for reuse. A
// mismatch starts a fresh sequence. Pass NULL for first unless using
// progressive delivery. Its release rules are the same as above.
// If only arrival or intended display times are available, use zfn_open.
int zfn_open_clocked(zfn_session** result,int owned_fd,const zfn_options* options,int progressive);
int zfn_generate_clocked(zfn_session* session,const zfn_pair* pair,uint64_t a_ns,uint64_t b_ns,
                         zfn_ready first,void* context);

// Discard continuity after a seek, source reset, or rewritten previous
// image. Keeping both the ID and slot promises unchanged input bytes.
void zfn_reset(zfn_session* session);

// Drain all consumers and release imports first. Always consumes session.
int zfn_close(zfn_session* session);

#ifdef __cplusplus
}
#endif
