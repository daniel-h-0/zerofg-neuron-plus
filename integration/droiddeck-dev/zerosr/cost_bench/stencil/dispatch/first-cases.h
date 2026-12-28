struct Episode {
    Timings build{},steps[4]{};
    double gpu_ms[4]{};
    uint32_t crc[4]{},calls[4]{};
};
template<class Engine,class Info> Episode sample(
    const Info& cfg,int path,std::vector<std::vector<Frame>>& expected,const std::vector<Frame>& inputs){
    Episode e;
    std::unique_ptr<Engine> fg;
    e.build=measure([&]{
        fg=Engine::Create(cfg);
        MUST(fg);
        MUST(int(fg->Resize(W,H,images[0].im.format,images[2].im.format))==0);
    });
    const bool capture=expected.empty();
    for(int i=0;i<4;++i){
        int factor=(i%2)?4:2;
        transfer=pure_transfer || (path ? i<2 : i>=2);
        for(int s=2;s<5;++s){
            auto& usage=images[s].im.usage;
            if(transfer)usage&=~VK_IMAGE_USAGE_STORAGE_BIT;
            else usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        }
        upload(inputs[i],inputs[i+1],i+1);
        state={};
        auto out=run(fg.get(),factor,false,false,false);
        MUST(out.ms>0 && out.call==out.updates);
        e.steps[i]=state;
        e.steps[i].elapsed=out.ns;
        e.gpu_ms[i]=out.ms;
        e.calls[i]=out.call;
        for(const auto& f:out.frames)
            e.crc[i]=crc32(e.crc[i],reinterpret_cast<const unsigned char*>(f.data()),BYTES);
        if(capture)expected.push_back(std::move(out.frames));
        else MUST(expected.at(i)==out.frames);
    }
    return e;
}
void tests(int rounds){
    std::vector<Frame> inputs;
    for(int i=0;i<5;++i)inputs.push_back(frame(i));
    VkPhysicalDeviceProperties2 desc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    vkGetPhysicalDeviceProperties2(gpu,&desc);
    std::printf("driver,version,height,round,transfer_first,trial_first,arm,setup_ns,setup_n,setup_compile_ns");
    for(int i=0;i<4;++i)
        std::printf(",step%d_ns,step%d_n,step%d_compile_ns,step%d_calls,step%d_crc,step%d_ms",i,i,i,i,i,i);
    std::printf("\n");
    for(int r=0;r<rounds;++r)for(int path=0;path<2;++path){
        std::vector<std::vector<Frame>> expected;
        int first=(r+path)&1;
        for(int j=0;j<2;++j){
            bool option=(first^j)!=0;
            auto e=option?
                sample<trial::Interpolator>(std::bit_cast<trial::CreateInfo>(info),path,expected,inputs):
                sample<zerofg::Interpolator>(info,path,expected,inputs);
            std::printf("%u,%u,%u,%d,%d,%d,%d,%llu,%u,%llu",driver,desc.properties.driverVersion,H,
                r,path,first,int(option),(unsigned long long)e.build.elapsed,e.build.built,
                (unsigned long long)e.build.pipeline);
            for(int i=0;i<4;++i){
                const auto& t=e.steps[i];
                std::printf(",%llu,%u,%llu,%u,%u,%.7f",(unsigned long long)t.elapsed,t.built,
                    (unsigned long long)t.pipeline,e.calls[i],e.crc[i],e.gpu_ms[i]);
            }
            std::printf("\n");
            std::fflush(stdout);
        }
    }
}
}
int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(115);
    const int rounds=6;
#else
    alarm(1200);
    const int rounds=1;
    packed=std::getenv("GPU_PACKED");
    crop_case=std::getenv("GPU_CROP");
    transfer=pure_transfer=std::getenv("GPU_TRANSFER");
    if(const char* value=std::getenv("GPU_IDENTITY"))injected=std::atoi(value);
#endif
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
    open_gpu(turnip?argv+2:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
    if(std::getenv("GPU_COMPAT"))info.backend=zerofg::Backend::kCompat;
    if(std::getenv("GPU_MODERN"))info.backend=zerofg::Backend::kModern;
    if(std::getenv("GPU_QCOM"))info.backend=zerofg::Backend::kQcom;
#endif
    setup();
    tests(rounds);
    teardown();
    alarm(0);
    return 0;
}
