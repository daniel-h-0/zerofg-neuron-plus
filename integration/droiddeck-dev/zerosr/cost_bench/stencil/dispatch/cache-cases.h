Frame frame(uint32_t delta) {
    Frame pixels(PIX);
    for(uint32_t j=0;j<H;++j)for(uint32_t i=0;i<W;++i){
        auto x=i+7*delta,y=j+3*delta;
        uint32_t rgb=(x*13u+y*273u+(x^y)*721u+((x/17)^(y/7))*1733u)*31u;
        if(i>W/4+delta*13 && i<W/2+delta*13 && j>H/3 && j<2*H/3)
            rgb=((i-13*delta+j*9)%23<9)?0x16c882u:0xc38432u;
        pixels[j*W+i]=rgb|0xff000000u;
    }
    return pixels;
}
long file_bytes(){
    struct stat st{};
    if(stat((std::string(path)+"/" JSR_PIPELINE_FILE).c_str(),&st)==0)return long(st.st_size);
    MUST(errno==ENOENT);
    return 0;
}
void remove_file(){
    if(file_bytes())MUST(!unlink((std::string(path)+"/" JSR_PIPELINE_FILE).c_str()));
    MUST(!rmdir(path));
}
void tests(int rounds){
    auto a=frame(0), b=frame(1), c=frame(2);
    VkPhysicalDeviceProperties2 desc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    vkGetPhysicalDeviceProperties2(gpu,&desc);
    hw=desc.properties;
    char seed[]="./gpu-seed-XXXXXX";
    MUST(mkdtemp(seed));
    std::vector<Frame> reference[2];
    std::printf("driver,version,height,round,rank,mode,joined,persisted,loaded,save_ns");
    for(auto name:{"create","resize","prepare","middle","phases"})
        std::printf(",%s_ns,%s_pipelines,%s_cached,%s_compile_ns",name,name,name,name);
    std::printf(",gpu_mid,gpu_phases,middle_crc,phases_crc\n");
    // Use a bootstrap cache once and read it without mutation. The
    // rotating fresh-cache control gets its own empty directory each time.
    constexpr int choices=5;
    for(int i=-1;i<rounds*choices;++i){
        int round=i<0?-1:i/choices, rank=i<0?-1:i%choices;
        int mode=i<0?1:(rank+2*round)%choices;
        char blank[]="./gpu-blank-XXXXXX";
        bool fresh=i>=0 && mode==1;
        if(fresh)MUST(mkdtemp(blank));
        path=fresh?blank:seed;
        auto before=file_bytes();
        info.vulkan.pipeline_cache=(mode==1 || mode==2 || mode==4)?provide:nullptr;
        std::unique_ptr<zerofg::Interpolator> fg;
        Timings t[5]{};
        t[0]=measure([&]{fg=zerofg::Interpolator::Create(info);MUST(fg);});
        t[1]=measure([&]{
            MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
        });
        upload(a,b,1);
        // Real abort path with no queue submission. This compiles both
        // phase variants of the final pass before the idle gap.
        if(mode>=3)t[2]=measure([&]{run(fg.get(),4,true,false,false);});
#ifdef __ANDROID__
        usleep(250000);
#endif
        double gpu_ms[2];
        uint32_t crc[2]{};
        bool joined=false;
        for(int pass=0;pass<2;++pass){
            if(pass)upload(b,c,2);
            int factor=pass?4:2;
            state={};
            auto out=run(fg.get(),factor,false,false,false);
            t[3+pass]=state;
            t[3+pass].elapsed=out.ns;
            gpu_ms[pass]=out.ms;
            MUST(out.ms>0 && out.frames.size()==size_t(factor-1));
            if(!pass)joined=out.call==10;
            MUST(out.call==out.updates);
            MUST(out.call==uint32_t(joined?8*(factor-1)+2:(H==720?32:36)*(factor-1)));
            if(i<0)reference[pass]=out.frames;
            else MUST(reference[pass]==out.frames);
            for(const auto& f:out.frames)
                crc[pass]=crc32(crc[pass],reinterpret_cast<const unsigned char*>(f.data()),BYTES);
        }
        fg.reset();
        bool loaded=store.loaded!=0;
        auto save=measure([&]{jsr_pipeline_end(&store,path,device,mode==1);});
        auto bytes=file_bytes();
        if(mode==1)MUST(!before && !loaded);
        if(mode==0 || mode==3)MUST(!loaded && bytes==before);
        if(mode==2 || mode==4)MUST(bytes==before && loaded==(before>0));
        if(fresh)remove_file();
        std::printf("%u,%u,%u,%d,%d,%d,%d,%ld,%d,%llu",driver,hw.driverVersion,H,
            round,rank,mode,int(joined),bytes,int(loaded),(unsigned long long)save.elapsed);
        for(const auto& s:t){
            std::printf(",%llu,%u,%u,%llu",(unsigned long long)s.elapsed,s.built,
                s.cached,(unsigned long long)s.pipeline);
        }
        std::printf(",%.6f,%.6f,%u,%u\n",gpu_ms[0],gpu_ms[1],crc[0],crc[1]);
        std::fflush(stdout);
    }
    path=seed;
    remove_file();
}
}
int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(115);
    const int rounds=5;
#else
    alarm(1200);
    const int rounds=1;
#endif
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
    open_gpu(turnip?argv+2:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();
    tests(rounds);
    teardown();
    alarm(0);
    return 0;
}
