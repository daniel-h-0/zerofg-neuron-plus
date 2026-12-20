// Only the owner and the direct replay open FastRPC sessions.
#pragma once
#include <stdexcept>
#include <string>
#ifndef RESIDENT_HOST_ONLY
#include "remote.h"
#include "resident.h"
#endif

namespace zr {
inline void require_ok(int rc,const char* what) {
    if(rc) throw std::runtime_error(std::string(what)+" rc="+std::to_string(rc));
}

#ifndef RESIDENT_HOST_ONLY
inline void open_worker(remote_handle64& handle) {
    // Camera recovery can exceed the default 16 KiB RPC stack on v73.
    // Match the Android integration before the first CDSP open. HVX pool
    // worker stacks are separate and cannot protect this dispatch thread.
    remote_rpc_thread_params thread{};
    thread.domain=CDSP_DOMAIN_ID;
    thread.prio=-1;
    thread.stack_size=128*1024;
    require_ok(remote_session_control(FASTRPC_THREAD_PARAMS,&thread,sizeof thread),"RPC stack");
    remote_rpc_control_unsigned_module config{};
    config.domain=CDSP_DOMAIN_ID;
    config.enable=1;
    require_ok(remote_session_control(DSPRPC_CONTROL_UNSIGNED_MODULE,&config,sizeof config),"session");
    require_ok(resident_open(resident_URI "&_dom=cdsp",&handle),"open");
}
#endif
} // namespace zr
