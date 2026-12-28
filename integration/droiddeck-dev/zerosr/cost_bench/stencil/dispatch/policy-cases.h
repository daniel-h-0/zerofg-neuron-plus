#include "cache-cases.h"
#include "reload-glue.h"

long cache_bytes(){
    struct stat st{};
    if(!stat("cache/" JSR_PIPELINE_FILE,&st)){
        MUST(S_ISREG(st.st_mode) && !(st.st_mode&0077));
        return long(st.st_size);
    }
    MUST(errno==ENOENT);
    return 0;
}

void check_policy(int mode){
    // One renderer in a fresh process. Alternate no explicit cache,
    // empty shared cache and a shared cache saved by the seed process.
    VkPhysicalDeviceProperties2 desc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    vkGetPhysicalDeviceProperties2(gpu,&desc);
    g_vk={properties,lookup,vkGetDeviceProcAddr};
    info.vulkan.pipeline_cache=borrow;
    g_jsr_cfg.pipeline_cache=jsr_pipeline_policy(mode?"1":"0");
    if(mode==1)MUST(!mkdir("cache",0700));
    const long before=cache_bytes();
    MUST((before==0)==(mode==1));
    std::unique_ptr<zerofg::Interpolator> fg;
    cache_calls=0;
    const auto cost=measure([&]{
        fg=zerofg::Interpolator::Create(info);
        MUST(fg);
        MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    });
    MUST(cache_calls>0 && uint32_t(cache_calls)==cost.built);
    MUST(cost.cached==uint32_t(mode?cache_calls:0));
    MUST(bool(g_jsr_pipelines.loaded)==(mode==2));
    MUST(bool(g_jsr_pipelines.cache)==(mode!=0) && jsr_pipelines()==g_jsr_pipelines.cache);
    MUST(!g_jsr_system_checked && !g_jsr_system_pipelines.tried);
    std::printf("pid,driver,version,height,mode,frame,factor,before,loaded,setup_ns,setup_n,record_ns,compile_n,cached,gpu_ms,crc\n");
#ifdef __ANDROID__
    usleep(250000);
    constexpr int hot=6;
#else
    constexpr int hot=3;
#endif
    auto left=frame(0);
    for(int i=0;i<2+hot;++i){
        int factor=i==0?2:i==1?4:2+(i-2)%3;
        auto right=frame(i+1);
        upload(left,right,i+1);
        left=std::move(right);
        state={};
        cache_calls=0;
        auto out=run(fg.get(),factor,false,false,false);
        MUST(out.ms>0 && out.frames.size()==size_t(factor-1));
        MUST(out.call==out.updates);
        MUST(out.call==uint32_t(driver==VK_DRIVER_ID_MESA_LLVMPIPE?
             (H==720?32:36)*(factor-1):8*(factor-1)+2));
        MUST(cache_calls==(i==0?2:i==1?1:0));
        MUST(state.built==uint32_t(cache_calls) && state.cached==uint32_t(mode?cache_calls:0));
        uint32_t crc=0;
        for(const auto& f:out.frames)
            crc=crc32(crc,reinterpret_cast<const unsigned char*>(f.data()),BYTES);
        std::printf("%ld,%u,%u,%u,%d,%d,%d,%ld,%d,%llu,%u,%llu,%u,%u,%.6f,%u\n",
            long(getpid()),driver,desc.properties.driverVersion,H,mode,i,factor,before,
            int(bool(g_jsr_pipelines.loaded)),(unsigned long long)cost.elapsed,
            cost.built,(unsigned long long)out.ns,state.built,state.cached,out.ms,crc);
    }
    fg.reset();
    auto close=measure([]{jsr_close_pipelines();});
    MUST(!g_jsr_pipelines.cache && !g_jsr_system_checked && !g_jsr_system_pipelines.tried);
    MUST(cache_bytes()>0 && (mode || cache_bytes()==before));
    MUST(access("cache/" JSR_SYSTEM_FOLDER,F_OK) && errno==ENOENT);
    std::fprintf(stderr,"saved=%ld ns=%llu\n",cache_bytes(),(unsigned long long)close.elapsed);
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
    int mode=std::atoi(argv[1]);
    MUST(mode>=0 && mode<=2 && std::to_string(mode)==argv[1]);
    open_gpu(turnip?argv+3:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();
    check_policy(mode);
    teardown();
    alarm(0);
    return 0;
}
