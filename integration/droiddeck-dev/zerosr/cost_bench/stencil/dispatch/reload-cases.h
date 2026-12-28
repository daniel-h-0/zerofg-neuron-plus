#include "cache-cases.h"
#include "reload-glue.h"

void compare(int round){
    VkPhysicalDeviceProperties2 desc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    vkGetPhysicalDeviceProperties2(gpu,&desc);
    g_vk={properties,lookup,vkGetDeviceProcAddr};
    info.vulkan.pipeline_cache=borrow;
    if(round<0)MUST(!mkdir("cache",0700));
    const bool active=!turnip;
    const long before=persisted();
    MUST((before>0)==(active && round>=0));
    std::unique_ptr<zerofg::Interpolator> engines[2];
    Timings setup_cost[2]{};
    int swap=round<0?0:round%2;
    auto select=[](int on){
        g_jsr_cfg.pipeline_cache=jsr_pipeline_policy(on?"system":"0");
        MUST(!jsr_pipelines() && !vkp_effects_pipeline_cache(VK_NULL_HANDLE));
        cache_calls=0;
    };
    for(int rank=0;rank<2;++rank){
        int arm=swap^rank;
        select(arm);
        setup_cost[arm]=measure([&]{
            auto& fg=engines[arm];
            fg=zerofg::Interpolator::Create(info);
            MUST(fg);
            MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
        });
        MUST(cache_calls>0 && uint32_t(cache_calls)==setup_cost[arm].built);
        MUST(setup_cost[arm].cached==uint32_t(active && arm?cache_calls:0));
    }
    MUST(bool(g_jsr_system_pipelines.loaded)==(active && round>=0));
    MUST(!g_jsr_pipelines.tried && bool(g_jsr_system_pipelines.cache)==active);
    std::printf("pid,driver,version,height,round,frame,factor,rank,arm,before,loaded,setup_ns,setup_n,record_ns,compile_n,cached,gpu_ms,crc\n");
#ifdef __ANDROID__
    usleep(250000);
    constexpr int hot=12;
#else
    constexpr int hot=3;
#endif
    auto left=frame(0);
    for(int i=0;i<2+(round<0?0:hot);++i){
        int factor=i==0?2:i==1?4:2+(i-2)%3;
        auto right=frame(i+1);
        upload(left,right,i+1);
        left=std::move(right);
        std::vector<Frame> expected;
        for(int rank=0;rank<2;++rank){
            int arm=swap^rank^(i%2);
            select(arm);
            state={};
            auto out=run(engines[arm].get(),factor,false,false,false);
            MUST(out.ms>0 && out.frames.size()==size_t(factor-1));
            MUST(out.call==out.updates);
            MUST(out.call==uint32_t(driver==VK_DRIVER_ID_MESA_LLVMPIPE?
                 (H==720?32:36)*(factor-1):8*(factor-1)+2));
            MUST(cache_calls==(i==0?2:i==1?1:0));
            MUST(state.built==uint32_t(cache_calls) && state.cached==uint32_t(active && arm?cache_calls:0));
            uint32_t crc=0;
            for(const auto& f:out.frames)
                crc=crc32(crc,reinterpret_cast<const unsigned char*>(f.data()),BYTES);
            if(!rank)expected=std::move(out.frames);
            else MUST(expected==out.frames);
            std::printf("%ld,%u,%u,%u,%d,%d,%d,%d,%d,%ld,%d,%llu,%u,%llu,%u,%u,%.6f,%u\n",
                long(getpid()),driver,desc.properties.driverVersion,H,round,i,factor,rank,arm,before,
                int(bool(g_jsr_system_pipelines.loaded)),(unsigned long long)setup_cost[arm].elapsed,
                setup_cost[arm].built,(unsigned long long)out.ns,state.built,state.cached,out.ms,crc);
        }
    }
    engines[0].reset();
    engines[1].reset();
    select(1);
    jsr_close_pipelines();
    MUST(!g_jsr_system_pipelines.cache && !g_jsr_system_checked);
    MUST((persisted()>0)==active);
    MUST(access("cache/" JSR_PIPELINE_FILE,F_OK) && errno==ENOENT);
    if(!active)MUST(access("cache/" JSR_SYSTEM_FOLDER,F_OK) && errno==ENOENT);
    std::fprintf(stderr,"saved=%ld\n",persisted());
}
}
int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(70);
#else
    alarm(600);
#endif
    if(argc==6 && !std::strcmp(argv[2],"--turnip"))turnip=true;
    else if(argc!=2)return 2;
    int round=std::atoi(argv[1]);
    MUST(round>=-1 && round<=3 && std::to_string(round)==argv[1]);
    open_gpu(turnip?argv+3:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();
    compare(round);
    teardown();
    alarm(0);
    return 0;
}
