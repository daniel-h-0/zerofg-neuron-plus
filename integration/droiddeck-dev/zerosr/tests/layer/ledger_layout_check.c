/* Pins the v1 phase ledger (jitter_shm.h) to the byte offsets its readers
 * hard-code: the layer and compositor read the receipt at
 * sizeof(struct jitter_shm_state), the app (suite/droiddeck/core/ZeroLive.kt)
 * reads the first 384 bytes at fixed little-endian offsets, and both readers
 * accept only version 1 and that exact size. Compile-time only; also builds
 * freestanding for aarch64:
 *
 *   cc -std=c11 -fsyntax-only -I.. ledger_layout_check.c
 *   clang --target=aarch64-linux-gnu -ffreestanding -std=c11 -fsyntax-only -I.. ledger_layout_check.c
 */
#include <stddef.h>
#include "../jitter_shm.h"

#define AT(T, m, off) _Static_assert(offsetof(struct T, m) == (off), #T "." #m " moved")

_Static_assert(sizeof(struct jitter_shm_state) == 384, "ledger v1 is 384 bytes");
_Static_assert(sizeof(struct jitter_shm_slot) == 40, "ZeroLive.kt steps slots by 40");
_Static_assert(sizeof(struct jitter_queue_ack) == 32, "receipt is 32 bytes at offset 384");
_Static_assert(JITTER_SHM_VERSION == 1u && JITTER_SHM_RING == 8u, "readers accept version 1, ring 8");
AT(jitter_shm_state, seq_begin, 0);
AT(jitter_shm_state, magic, 4);
AT(jitter_shm_state, version, 8);
AT(jitter_shm_state, flags, 12);
AT(jitter_shm_state, mode, 16);
AT(jitter_shm_state, pattern, 20);
AT(jitter_shm_state, target_w, 24);
AT(jitter_shm_state, target_h, 28);
AT(jitter_shm_state, swap_w, 32);
AT(jitter_shm_state, swap_h, 36);
AT(jitter_shm_state, game_pid, 40);
AT(jitter_shm_state, pad0, 44); /* carries JITTER_QUEUE_REQUEST */
AT(jitter_shm_state, head_frame_idx, 48);
AT(jitter_shm_state, slots, 56);
AT(jitter_shm_state, seq_end, 376);
AT(jitter_shm_state, pad1, 380);
AT(jitter_shm_slot, frame_idx, 0);
AT(jitter_shm_slot, timestamp_ns, 8);
AT(jitter_shm_slot, pid, 16);
AT(jitter_shm_slot, period, 20);
AT(jitter_shm_slot, jx_q16, 24);
AT(jitter_shm_slot, jy_q16, 28);
AT(jitter_shm_slot, applied_passes, 32);
AT(jitter_shm_slot, applied_draws, 36);
AT(jitter_queue_ack, timestamp_ns, 0);
AT(jitter_queue_ack, frame, 8);
AT(jitter_queue_ack, game_pid, 16);
AT(jitter_queue_ack, seq, 20);
AT(jitter_queue_ack, interval_us, 24);
AT(jitter_queue_ack, seq_end, 28);

int ledger_layout_check;
