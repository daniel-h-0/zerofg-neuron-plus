// Link against the SDK declarations with local stand-ins, never the driver.
#include "session.hpp"
#include <cassert>
#include <cstring>

static int step,fail_at;
extern "C" int remote_session_control(uint32_t request,void* data,uint32_t size){
    ++step;
    if(step==1){
        assert(request==FASTRPC_THREAD_PARAMS && size==sizeof(remote_rpc_thread_params));
        auto& t=*static_cast<remote_rpc_thread_params*>(data);
        assert(t.domain==CDSP_DOMAIN_ID && t.prio==-1 && t.stack_size==131072);
    }else{
        assert(step==2 && request==DSPRPC_CONTROL_UNSIGNED_MODULE &&
               size==sizeof(remote_rpc_control_unsigned_module));
        auto& c=*static_cast<remote_rpc_control_unsigned_module*>(data);
        assert(c.domain==CDSP_DOMAIN_ID && c.enable==1);
    }
    return fail_at==step?23:0;
}
extern "C" int resident_open(const char* uri,remote_handle64* handle){
    ++step;
    assert(step==3 && !std::strcmp(uri,resident_URI "&_dom=cdsp"));
    if(fail_at==step)return 23;
    *handle=42;
    return 0;
}
int main(){
    const char* error[]={"","RPC stack rc=23","session rc=23","open rc=23"};
    for(fail_at=0;fail_at<=3;fail_at++){
        step=0;
        remote_handle64 h{};
        try{
            zr::open_worker(h);
            assert(!fail_at && h==42 && step==3);
        }catch(const std::runtime_error& e){
            assert(fail_at && !h && step==fail_at && !std::strcmp(e.what(),error[fail_at]));
        }
    }
}
