/*
 * owner_stack_init.cpp — Raises the Hexagon v73 FastRPC main RPC thread stack from
 * the 16 KiB default to 128 KiB before owner.cpp calls resident_open().
 *
 * Needed because 1080p adaptive::Compass::attempt (13.6 KiB) + generate (3.3 KiB) +
 * Bank::fit (5.4 KiB) and 720p/1080p Meridian::recover (19.0 KiB) exceed the 16 KiB
 * default FastRPC user-PD RPC thread stack when non-scroll 3D motion enters separate().
 * Linked alongside unmodified Astra owner.cpp in build_neuron_fg.ps1.
 */
#include "remote.h"
#include <cstdio>

__attribute__((constructor))
static void thor_neuron_set_fastrpc_stack() {
    struct remote_rpc_thread_params tp{};
    tp.domain = 3;           /* CDSP_DOMAIN_ID */
    tp.prio = -1;            /* default priority */
    tp.stack_size = 131072;  /* 128 KiB */
    int rc = remote_session_control(FASTRPC_THREAD_PARAMS, &tp, sizeof(tp));
    if (rc != 0) {
        fprintf(stderr, "owner_stack_init: FASTRPC_THREAD_PARAMS(128KiB) rc=%d\n", rc);
    }
}
