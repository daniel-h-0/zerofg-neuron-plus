// The portable kit over the worker's real planes, on the system Vulkan driver or
// on Turnip (ZEROFG_TURNIP). Exact, and silent about image quality.
//
// Each session runs two pairs through Generator, whose inputs reach the NPU and
// whose outputs leave it only through the imported planes. A second worker then
// gets the same pixels from a CPU mapping, and answers into one. Every generated
// frame must be the same in both.
#include "consumer.hpp"
#include "client.hpp"
#include "launch.hpp"
#include "../producer.hpp"
#include "device.hpp"
#include <chrono>
#include <thread>

namespace {
using namespace zr::present;
using namespace zr::link;
using zerofg_hexagon::Generator;
using zerofg_hexagon::Options;
using zerofg_hexagon::Transport;
using Pixels=std::vector<uint32_t>;
constexpr VkFormat rgba=VK_FORMAT_R8G8B8A8_UNORM;
unsigned failures=0;
double ms(uint64_t ns){return ns*1e-6;}

// A textured pan. Nothing in it repeats within the worker's search range.
uint32_t color(unsigned x,unsigned y){
    uint32_t a=(x/6)*337u+(y/6)*919u;
    a^=a>>13;
    a*=0x9e3779b1u;
    return 0xff000000u|(a&0xe0e0e0u)|((x*11u+y*17u)&31u)*0x10101u;
}
// Ten-bit codes that a correct conversion turns back into the same eight bits.
uint32_t ten_bit(uint32_t v){
    uint32_t out=3u<<30;
    for(int c=0;c<3;c++)out|=((((v>>(8*c))&255)*1023+127)/255)<<(10*c);
    return out;
}

struct Input {
    Gpu& g;
    VkFormat format;
    int w,h;
    Pixels frames[3];
    zerofg::Image images[3]{};
    Buffer io;
    VkSemaphore signal{};
    Input(Gpu& gpu,int height,VkFormat f):g(gpu),format(f),w(height*16/9),h(height),io(g.buffer(4*w*h)){
        for(int i=0;i<3;i++){
            auto* p=reinterpret_cast<uint32_t*>(io.data);
            for(int y=0;y<h;y++)for(int x=0;x<w;x++)frames[i].push_back(color(x+4*i,y));
            for(size_t k=0;k<frames[i].size();k++)p[k]=format==rgba?frames[i][k]:ten_bit(frames[i][k]);
            g.begin();
            images[i]=g.image(w,h,format,false);
            g.copy(images[i].image,w,h,io,0,true);
            transition(g,g.cmd,images[i].image,VK_IMAGE_LAYOUT_GENERAL,readable);
            g.submit();
        }
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;type.initialValue=1;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
        VK(proc<PFN_vkCreateSemaphore>(g,"vkCreateSemaphore")(g.device,&info,nullptr,&signal));
    }
    ~Input(){proc<PFN_vkDestroySemaphore>(g,"vkDestroySemaphore")(g.device,signal,nullptr);}
    Host::GenerationRequest request(int i,int k)const{
        Host::GenerationRequest q{};
        q.previous_source_id=i+1;q.current_source_id=i+2;
        q.previous_image=images[i].image;q.previous_view=images[i].view;
        q.current_image=images[i+1].image;q.current_view=images[i+1].view;
        q.extent=q.source_physical_extent={uint32_t(w),uint32_t(h)};
        q.frame_count=4;q.frame_index=k;q.phase=k*.25f;
        q.input_wait_count=1;q.input_wait_semaphores[0]=signal;q.input_wait_values[0]=1;
        return q;
    }
    Pixels read(const Result& r){
        check(r.image && r.view && r.extent.width==unsigned(w) && r.extent.height==unsigned(h),"output geometry");
        g.begin();
        transition(g,g.cmd,r.image,readable,VK_IMAGE_LAYOUT_GENERAL);
        g.copy(r.image,w,h,io,0,false);
        transition(g,g.cmd,r.image,VK_IMAGE_LAYOUT_GENERAL,readable);
        g.hostRead();g.submit();
        auto* p=reinterpret_cast<const uint32_t*>(io.data);
        return {p,p+size_t(w)*h};
    }
};

int spawn(Child& child,const char* owner){
    std::string dir(owner);
    dir.resize(dir.rfind('/')+1);
    const auto path=dir+";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/dsp";
    check(!setenv("ADSP_LIBRARY_PATH",path.c_str(),1),"DSP path");
    return child.start(owner);
}

// Two pairs, three generated frames each.
std::array<Pixels,6> through_kit(Device& device,Input& in,const char* owner,const Options& opts){
    std::array<Pixels,6> out;
    Child child;
    auto live=Generator::open(device,spawn(child,owner),opts);
    auto generate=live->generation();
    auto poll=live->polling();
    auto release=live->releasing();
    for(int i:{0,1}){
        uint32_t slots[4]{};
        const auto t=mono();
        for(int k:{1,2,3}){
            Result r{};
            check(generate(in.request(i,k),r) && r.submission_accepted,"job submission");
            slots[k]=r.synthetic_index;
        }
        for(int k:{1,2,3}){
            Result r{};
            bool ready=false;
            while(!ready){
                check(poll(slots[k],r,ready),"failed batch");
                check(mono()-t<5000000000ull,"generation timeout");
                if(!ready)std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
            if(k==1)fprintf(stderr,"pair=%d request to readable=%.2f ms\n",i,ms(mono()-t));
            out[3*i+k-1]=in.read(r);
            release(slots[k]);
        }
    }
    live->stopping()();
    check(live->finish() && child.reap(),"clean retirement");
    return out;
}
std::array<Pixels,6> through_cpu(const Input& in,const char* owner,const Options& opts){
    std::array<Pixels,6> out;
    Child child;
    Client client(spawn(child,owner),{in.w,in.h});
    client.connect(opts.workers,opts.corner,in.h==720?3:18);
    const size_t pixels=size_t(in.w)*in.h;
    for(int i:{0,1}){
        const auto order=zr::Planes::order(i);
        if(!i)plane_write(client.images.buffers[order[0]].fd,in.frames[0]);
        plane_write(client.images.buffers[order[1]].fd,in.frames[i+1]);
        int marks[stamps]{};
        check(!Client::process(client.token(),i,opts.mode,order.data(),5,marks,stamps),"CPU-fed pair");
        for(int k=0;k<3;k++)out[3*i+k]=plane_read(client.images.buffers[order[2+k]].fd,pixels);
    }
    client.finish();
    check(child.reap(),"clean exit");
    return out;
}

void compare(TestDevice& dev,Device& device,int height,const char* owner,int mode,Transport transport){
    Options opts{{uint32_t(height*16/9),uint32_t(height)},rgba,mode};
    opts.transport=transport;
    std::array<Pixels,6> want;
    for(VkFormat format:{rgba,packed}){
        Input in(dev.g,height,format);
        if(format==rgba)want=through_cpu(in,owner,opts);
        opts.input=format;
        const auto got=through_kit(device,in,owner,opts);
        size_t bad=0,plain=0;
        for(int k=0;k<6;k++){
            bad+=differing(got[k],want[k]);
            // Guards the oracle: a generated frame is neither of its two inputs.
            plain+=!differing(want[k],in.frames[k/3]) || !differing(want[k],in.frames[k/3+1]);
        }
        failures+=bad || plain;
        printf("%s kit %dx%d %s mode=%d frames=6 differing_pixels=%zu of %zu\n",bad || plain?"FAIL":"PASS",in.w,in.h,
               format==rgba?"RGBA8":"A2B10G10R10",mode,bad,6*want[0].size());
    }
}
void refused(Device& device,const char* owner,Transport transport){
    Child child;
    Options opts{{1280,720},rgba,38};
    opts.transport=transport;
    try{auto unexpected=Generator::open(device,spawn(child,owner),opts);}
    catch(const std::runtime_error& e){printf("PASS refused: %s\n",e.what());return;}
    ++failures;
    puts("FAIL: an unavailable transport was accepted");
}
} // namespace

int main(int argc,char** argv){
    setvbuf(stdout,nullptr,_IOLBF,0);
    try{
        if(argc<3 || argc>5)throw std::invalid_argument("owner720 owner1080 [mode] [auto|dmabuf|ahb]");
        const int mode=argc>3?atoi(argv[3]):38;
        const std::string name=argc>4?argv[4]:"auto";
        const auto transport=name=="ahb"?Transport::ahb:name=="dmabuf"?Transport::dmabuf:Transport::automatic;
        TestDevice dev;
        Wrapped host(dev.g);
        if(!dev.dmabuf)refused(*host.device,argv[1],Transport::dmabuf);
        compare(dev,*host.device,720,argv[1],mode,transport);
        compare(dev,*host.device,1080,argv[2],mode,transport);
    }catch(const std::exception& e){
        printf("FAIL: %s\n",e.what());
        ++failures;
    }
    puts(failures?"FAILED":"PASS portable kit transport");
    fflush(nullptr);
    _exit(failures?1:0); // keep the driver mapped, skip its exit handlers
}
