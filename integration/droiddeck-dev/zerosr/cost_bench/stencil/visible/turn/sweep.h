// Six consecutive variable-angle intervals. Traverse both directions twice,
// preserving exactly one adapter history and the same seven input views.
constexpr unsigned views[]={0,1,5,6,7,8,9};
constexpr unsigned at(unsigned n){return n%12<6 ? n%12 : 12-n%12;}
using Check=std::array<unsigned,3>;
struct Timing {
    unsigned plan=0,slots=0;
    double start=0, recorded=0, ready=0, gpu=0;
    float phases[3]{};
    Check checks{};
};
unsigned checksum(const void* frame){
    return unsigned(crc32(0,static_cast<const Bytef*>(frame),unsigned(BYTES)));
}

void source(unsigned k,unsigned seq,unsigned count){
    auto& im=images[views[k]].im;
    zfg_process(cmd,im.image,im.view,W,H,im.format,seq,count);
}

void put(const Frame& picture,unsigned index){
    begin();
    std::memcpy(data,picture.data(),BYTES);
    wall(cmd);
    region.bufferOffset=0;
    auto& image=images[views[index]].im;
    vkCmdCopyBufferToImage(cmd,staging,image.image,image.layout,1,&region);
    wall(cmd);
    submit();
}

void prime(){
    zfg_forget_targets();
    zfg_configure(4,120.0f);
    zfg_set_phases(nullptr,0);
    MUST(!zfg_plan(3,1));
    begin();
    wall(cmd);
    source(0,1,0);
    wall(cmd);
    submit();
    zfg_commit_history_update();
}

Timing group(Clock::time_point due,unsigned n,bool adapt){
    auto begin_time=Clock::now();
    Timing row;
    row.start=std::chrono::duration<double,std::milli>(begin_time-due).count();
    row.plan=zfg_plan(3,n+2);
    MUST(row.plan<=3);
    row.slots=adapt?row.plan:3u;
    constexpr float quarter[]={.25f,.5f,.75f};
    zfg_set_phases(quarter,adapt?0:3);
    begin();
    vkCmdResetQueryPool(cmd,timestamp,0,2);
    wall(cmd);
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,0);
    source(at(n+1),n+2,row.slots);
    for(unsigned i=0;i<row.slots;i++){
        float t=zfg_phase(i,row.slots);
        MUST(t>(i?row.phases[i-1]:0.f) && t<1.f && (adapt || t==quarter[i]));
        row.phases[i]=t;
        auto& out=images[i+2].im;
        zfg_generate(cmd,i,row.slots,out.image,out.view,W,H);
    }
    MUST(!zfg_unavailable() && (!row.slots || zfg_group_complete(row.slots)));
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,1);
    wall(cmd);
    row.recorded=elapsed(begin_time);
    submit();
    zfg_commit_history_update();
    row.ready=elapsed(due);
    uint64_t ticks[2]{};
    OK(vkGetQueryPoolResults(device,timestamp,0,2,sizeof ticks,ticks,sizeof(uint64_t),
                             VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
    row.gpu=double((ticks[1]-ticks[0])&tickmask)*tick;
    MUST(row.gpu>0 && row.recorded>0);
    return row;
}

using Stats=std::array<std::array<uint64_t,8>,3>;
Stats grade(const uint32_t* pixels,const Frame* movie,unsigned n){
    auto bytes=[](const uint32_t* p){return reinterpret_cast<Pixel>(p);};
    const int first=int(at(n)*4), last=int(at(n+1)*4), delta=(last-first)/4;
    Pixel prior=bytes(movie[first].data()), prior_truth=prior, end=bytes(movie[last].data());
    Stats result{};
    for(int j=0;j<3;++j){
        Pixel image=bytes(pixels+PIX*j), target=bytes(movie[first+delta*(j+1)].data());
        evaluate(W,H,j==2,image,target,prior,prior_truth,end,end,result[j].data());
        prior=image;
        prior_truth=target;
    }
    return result;
}

Check inspect(const Frame* movie,unsigned n,bool tail,Frame& copy){
    const auto start=Clock::now();
    begin();
    wall(cmd);
    for(unsigned i=0;i<3;++i){
        region.bufferOffset=i*BYTES;
        vkCmdCopyImageToBuffer(cmd,images[2+i].im.image,VK_IMAGE_LAYOUT_GENERAL,staging,1,&region);
    }
    wall(cmd);
    submit();
    const double transfer=elapsed(start);
    auto t=Clock::now();
    std::memcpy(copy.data(),data,3*BYTES);
    const double copied=elapsed(t);
    t=Clock::now();
    Check checks={checksum(copy.data()),checksum(copy.data()+PIX),checksum(copy.data()+2*PIX)};
    const double crc=elapsed(t);
    if(tail)return checks;
    t=Clock::now();
    Stats scores=grade(copy.data(),movie,n);
    const double cached=elapsed(t);
    std::fprintf(stderr,"staging=%u,%.6f,%.6f,%.6f,%.6f\n",n,transfer,copied,crc,cached);
    // Direct and copied CPU reads see exactly the same finished output.
    if(n<2){
        t=Clock::now();
        Check direct={checksum(data),checksum(data+PIX),checksum(data+2*PIX)};
        const double mapped_crc=elapsed(t);
        t=Clock::now();
        Stats slow=grade(data,movie,n);
        const double mapped=elapsed(t);
        MUST(slow==scores && direct==checks);
        std::fprintf(stderr,"mapped=%u,%.6f,%.6f\n",n,mapped_crc,mapped);
    }
    for(unsigned i=0;i<3;i++){
        std::fprintf(stderr,"grade=%u,%u,%08x",n,i+1,checks[i]);
        for(auto v:scores[i])std::fprintf(stderr,",%llu",(unsigned long long)v);
        std::fputc('\n',stderr);
    }
    return checks;
}

void measure(){
    auto total=Clock::now();
    zfg_device_ready(instance_fn,instance,gpu,device,VK_API_VERSION_1_3,1,1);
    MUST(zfg_caps_ok() && zfg_start() && zfg_prepare(W,H,images[0].im.format));
    MUST(!std::strcmp(zfg_backend_name(),"Auto"));
    std::fprintf(stderr,"create_resize_ms=%.6f\n",elapsed(total));
    auto started=Clock::now();
    Frame movie[25];
    auto stream=gzopen("clip-1080.gz","rb");
    MUST(stream && !gzbuffer(stream,1U<<18));
    for(unsigned k=0;k<25;++k){
        movie[k].resize(PIX);
        MUST(gzread(stream,movie[k].data(),unsigned(BYTES))==int(BYTES));
        std::fprintf(stderr,"frame=%u,%08x\n",k,checksum(movie[k].data()));
        if(k%4==0)put(movie[k],k/4);
    }
    MUST(gzgetc(stream)==-1 && gzeof(stream) && gzclose(stream)==Z_OK);
    std::fprintf(stderr,"source_ms=%.6f\n",elapsed(started));
    std::puts("driver,pass,period,a,b,hz,plan,slots,t1,t2,t3,start_ms,record_ms,ready_ms,gpu_ms,p1,p2,p3");
#ifdef __ANDROID__
    constexpr unsigned periods=24;
#else
    constexpr unsigned periods=6;
#endif
    Frame copy(3*PIX);
    Check last{};
    for(unsigned pass=0;pass<3;++pass){
        started=Clock::now();
        Timing report[periods]{};
        unsigned hz[periods]{};
        int ticks=0;
        prime();
        auto origin=Clock::now();
        for(unsigned n=0;n<periods;++n){
            hz[n]=(pass==2 && n>=6 && n<14)?60:30;
            auto due=Clock::now();
            if(pass){
                ticks+=120/hz[n];
                due=origin+std::chrono::nanoseconds(ticks*1000000000LL/120);
                std::this_thread::sleep_until(due);
            }
            auto& row=report[n];
            row=group(due,n,pass==2);
            if(!pass || (pass==1 && n+1==periods))row.checks=inspect(movie,n,pass>0,copy);
        }
        if(pass==0)last=report[periods-1].checks;
        if(pass==1)MUST(last==report[periods-1].checks);
        std::fprintf(stderr,"pass_ms=%u,%.6f\n",pass,elapsed(started));
        for(unsigned n=0;n<periods;++n){
            const auto& row=report[n];
            std::printf("%u,%u,%u,%u,%u,%u,%u,%u,%.8f,%.8f,%.8f,%.7f,%.7f,%.7f,%.7f,%08x,%08x,%08x\n",
                        driver,pass,n,at(n),at(n+1),hz[n],row.plan,row.slots,
                        row.phases[0],row.phases[1],row.phases[2],row.start,row.recorded,row.ready,row.gpu,
                        row.checks[0],row.checks[1],row.checks[2]);
        }
        std::fflush(stdout);
    }
    zfg_device_lost();
    std::fprintf(stderr,"measure_ms=%.6f\n",elapsed(total));
}
}
extern "C" void sc_layer_cadence_info(int64_t*,int*){MUST(false);}
