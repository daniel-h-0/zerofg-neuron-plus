// shared DSP-side helpers (timing, power, aligned memory, VTCM, cache ops).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "HAP_farf.h"
#include "HAP_power.h"
#include "HAP_compute_res.h"
#include "qurt.h"
#include "hexagon_types.h"
#include "hexagon_protos.h"
#include "hvx_hexagon_protos.h"

#define TF_ERR_ARGS 0x7f01
#define TF_ERR_NOMEM 0x7f02
#define TF_ERR_STATE 0x7f03
#define TF_ERR_VTCM 0x7f04
#define TF_ERR_HVX 0x7f05
#define TF_ERR_THREAD 0x7f06

#define TF_TICK_HZ 19200000ull  // qurt_sysclock_get_hw_ticks runs at 19.2 MHz

static inline uint64_t tf_ticks(void) { return qurt_sysclock_get_hw_ticks(); }

static inline void* tf_alloc(size_t n) {  // 128-byte aligned, zeroed, with 256 bytes of slack for vector over-reads
  void* p = memalign(128, n + 256);
  if (p) memset(p, 0, n + 256);
  return p;
}

static inline void tf_cache_invalidate(void* p, size_t n) {
  qurt_mem_cache_clean((qurt_addr_t)p, n, QURT_MEM_CACHE_INVALIDATE, QURT_MEM_DCACHE);
}
static inline void tf_cache_flush(void* p, size_t n) {
  qurt_mem_cache_clean((qurt_addr_t)p, n, QURT_MEM_CACHE_FLUSH, QURT_MEM_DCACHE);
}

#ifdef __cplusplus
extern "C" {
#endif
// Power votes (tf_power.cpp). mode 0 = drop the vote, 1 = the service setup (DCVS off, every corner max, sleep
// disabled, latency 40 us, HVX powered), 2 = the same with DCVS left on in performance mode. ctx identifies the client.
// mode may carry a core and bus corner above its low 4 bits: corner << 4, with 0 MAX, 1 TURBO, 2 NOM_PLUS, 3 NOM.
// rc_out, when given, gets [0] the result of the HVX vote and [1] that of the DCVS vote.
int tf_power(void* ctx, int mode, int64_t* rc_out);

// VTCM through the compute resource manager (tf_power.cpp). Returns the context id (0 = failed).
typedef struct tf_vtcm {
  unsigned int ctx;
  void* ptr;
  unsigned int size;
  uint64_t acquire_ticks, release_ticks;
} tf_vtcm;
int tf_vtcm_acquire(tf_vtcm* v, unsigned int size, unsigned int timeout_us);
int tf_vtcm_release(tf_vtcm* v);
#ifdef __cplusplus
}
#endif
