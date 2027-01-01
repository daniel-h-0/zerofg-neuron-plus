// All private implementation details stay out of consumer.hpp. The app
// provides Device B and a connected descriptor. It does not launch a service.
#ifndef RESIDENT_HOST_ONLY
#error Build the portable client without the FastRPC implementation
#endif
#include "client.hpp"
#include "../kit.hpp"
#include "consumer.hpp"
#include <utility>

namespace zerofg_hexagon {
using zr::present::Kit;
using zr::link::Channel;
using zr::link::Client;
static_assert(int(Transport::automatic)==neuron_ahb::kAuto && int(Transport::dmabuf)==neuron_ahb::kDmabuf &&
              int(Transport::ahb)==neuron_ahb::kAhb);

bool Generator::supports(const Options& opts) noexcept {
    auto e=opts.extent;
    return zr::Geometry::supported(e.width,e.height) &&
           (opts.input==VK_FORMAT_R8G8B8A8_UNORM || opts.input==VK_FORMAT_A2B10G10R10_UNORM_PACK32) &&
           opts.mode>=24 && opts.mode<=zr::latest_mode && opts.workers>=1 && opts.workers<=4 &&
           opts.corner>=1 && opts.corner<=3 &&
           opts.transport>=Transport::automatic && opts.transport<=Transport::ahb;
}

struct Generator::Impl {
    Client client;
    std::unique_ptr<Kit> kit;
    Statistics last{};
    bool good=true;

    Impl(Device& device,Channel& owner,const Options& opts):
        client(std::exchange(owner.fd,-1),{int(opts.extent.width),int(opts.extent.height)}) {
        client.connect(opts.workers,opts.corner,opts.extent.height==720?3:18);
        kit=std::make_unique<Kit>(device,client.token(),client.images,opts.mode,opts.input,
                                  Client::process,int(opts.transport));
    }
    Statistics stats() const noexcept {
        if(!kit)return last;
        auto v=kit->callbacks().statistics();
        return {v.batches,v.cold,v.completed,v.claims,v.waits,v.rpc,v.notice,
                v.publication,v.publish_calls,v.acquires};
    }
    bool finish() noexcept {
        if(!kit)return good;
        kit->callbacks().shutdown();
        if(kit->callbacks().failed() || kit->callbacks().occupied())good=false;
        last=stats();
        // Destroy all Vulkan imports before allowing the owner to unmap
        // the slots. Keep the AHB references through the final reply.
        kit.reset();
        try{client.finish();}
        catch(const std::exception& e){
            fprintf(stderr,"link close failed: %s\n",e.what());
            good=false;
        }
        return good;
    }
    ~Impl(){finish();}
};

Generator::Generator(std::unique_ptr<Impl> state) noexcept:impl(std::move(state)){}
Generator::~Generator()=default;
std::unique_ptr<Generator> Generator::open(Device& device,int fd,const Options& opts) {
    Channel owner(fd);
    int type=0;
    socklen_t len=sizeof(type);
    sockaddr_storage peer{};
    socklen_t n=sizeof(peer);
    if(!supports(opts) || fd<0 || getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&len) ||
       len!=sizeof(type) || type!=SOCK_SEQPACKET || getpeername(fd,reinterpret_cast<sockaddr*>(&peer),&n) ||
       peer.ss_family!=AF_UNIX)throw std::invalid_argument("invalid generator options or channel");
    return std::unique_ptr<Generator>(new Generator(std::make_unique<Impl>(device,owner,opts)));
}

namespace {
bool closed(Presenter::GenerationResult& result) noexcept {
    result={};
    result.failure_stage=Presenter::GenerationFailureStage::kAdapter;
    return false;
}
}
bool Generator::generate(const Presenter::GenerationRequest& q,Presenter::GenerationResult& r) noexcept {
    if(!impl->good || !impl->kit)return closed(r);
    return impl->kit->callbacks().generate(q,r);
}
bool Generator::poll(uint32_t s,Presenter::GenerationResult& r,bool& ready) noexcept {
    ready=false;
    if(!impl->good || !impl->kit)return closed(r);
    return impl->kit->callbacks().poll(s,r,ready);
}
bool Generator::release(uint32_t s) noexcept {
    if(!impl->kit)return false;
    if(impl->kit->callbacks().release(s))return true;
    impl->good=false;
    return false;
}
void Generator::shutdown() noexcept {
    if(impl->kit)impl->kit->callbacks().shutdown();
}
Presenter::GenerationCallback Generator::generation(){
    return [this](const auto& q,auto& r){return generate(q,r);};
}
Presenter::GenerationPollCallback Generator::polling(){
    return [this](uint32_t s,auto& r,bool& ready){return poll(s,r,ready);};
}
Presenter::SyntheticReleaseCallback Generator::releasing(){
    return [this](uint32_t s){release(s);};
}
Presenter::GenerationShutdownCallback Generator::stopping(){
    return [this]{shutdown();};
}
void Generator::integrate_post(){
    if(!impl->kit || !impl->good)throw std::logic_error("inactive Post integration");
    impl->kit->callbacks().integrate_post();
}
uint32_t Generator::acquire_for_post(VkCommandBuffer cmd,VkImage image){
    if(!impl->kit || !impl->good)throw std::logic_error("inactive Post acquisition");
    return impl->kit->callbacks().acquire_for_post(cmd,image);
}
void Generator::acquired_by_post(uint32_t token) noexcept {
    if(impl->kit)impl->kit->callbacks().acquired_by_post(token);
}
Statistics Generator::statistics() const noexcept {return impl->stats();}
bool Generator::finish() noexcept {return impl->finish();}
} // namespace zerofg_hexagon
