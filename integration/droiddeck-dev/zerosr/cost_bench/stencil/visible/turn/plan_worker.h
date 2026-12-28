#include "pace.inc"

constexpr int64_t period_ns=1000000000LL/120;
struct Timing {
    unsigned plan=0,slots=0,skipped=0;
    int held=0;
    double start=0,recorded=0,ready=0,gpu=0,first=0,last=0;
    float phases[4]{};
    Check checks{};
};

int64_t issue_time(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

unsigned pace(unsigned mult,int64_t issue,unsigned requested,Timing& row){
    int64_t present[4]{};
    const unsigned count=fge_pacer_plan(mult,period_ns,issue/period_ns*period_ns,issue,
                                        requested,present,row.phases);
    MUST(count>=1 && count<=requested+1 && row.phases[count-1]==1.f);
    fge_pacer_last(&row.skipped,&row.held);
    for(unsigned i=1;i<count;++i)MUST(present[i]>present[i-1]);
    row.first=double(present[0]-issue)/1e6;
    row.last=double(present[count-1]-issue)/1e6;
    row.phases[count-1]=0.f;
    zfg_set_phases(row.phases,count-1);
    return count-1;
}

Timing group(Clock::time_point due,unsigned n,bool paced,bool forced,unsigned mult=4){
    auto began=Clock::now();
    const int64_t issue=issue_time();
    Timing row;
    row.start=std::chrono::duration<double,std::milli>(began-due).count();
    row.plan=zfg_plan(3,n+2);
    MUST(row.plan<mult);
    zfg_set_phases(nullptr,0);
    row.slots=paced?pace(mult,issue,row.plan,row):row.plan;
    constexpr float quarter[]={.25f,.5f,.75f};
    if(forced){
        row.slots=3;
        zfg_set_phases(quarter,3);
    }
    begin();
    vkCmdResetQueryPool(cmd,timestamp,0,2);
    wall(cmd);
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,0);
    source(at(n+1),n+2,row.slots);
    for(unsigned i=0;i<row.slots;i++){
        float t=zfg_phase(i,row.slots);
        MUST(t>(i?row.phases[i-1]:0.f) && t<1.f);
        MUST((!paced || t==row.phases[i]) && (!forced || t==quarter[i]));
        row.phases[i]=t;
        auto& out=images[i+2].im;
        zfg_generate(cmd,i,row.slots,out.image,out.view,W,H);
    }
    MUST(!zfg_unavailable() && (!row.slots || zfg_group_complete(row.slots)));
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,1);
    wall(cmd);
    row.recorded=elapsed(began);
    submit();
    zfg_commit_history_update();
    row.ready=elapsed(due);
    if(paced)fge_pacer_completed(issue,issue_time());
    uint64_t ticks[2]{};
    OK(vkGetQueryPoolResults(device,timestamp,0,2,sizeof ticks,ticks,sizeof(uint64_t),
                             VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
    row.gpu=double((ticks[1]-ticks[0])&tickmask)*tick;
    MUST(row.gpu>0 && row.recorded>0);
    return row;
}

Check read(unsigned count){
    if(!count)return {};
    begin();
    wall(cmd);
    for(unsigned i=0;i<count;++i){
        region.bufferOffset=i*BYTES;
        vkCmdCopyImageToBuffer(cmd,images[2+i].im.image,VK_IMAGE_LAYOUT_GENERAL,staging,1,&region);
    }
    wall(cmd);
    submit();
    Check sums{};
    Frame copy(PIX);
    for(unsigned i=0;i<count;++i){
        std::memcpy(copy.data(),data+PIX*i,BYTES);
        sums[i]=checksum(copy.data());
        MUST(sums[i]!=0);
    }
    return sums;
}

Check fixed(unsigned phase){
    prime();
    auto group0=group(Clock::now(),0,false,true);
    auto sums=read(group0.slots);
    std::fprintf(stderr,"fixed=%u,%08x,%08x,%08x\n",phase,sums[0],sums[1],sums[2]);
    return sums;
}

void measure(){
    auto total=Clock::now();
    zfg_device_ready(instance_fn,instance,gpu,device,VK_API_VERSION_1_3,1,1);
    MUST(zfg_caps_ok() && zfg_start() && zfg_prepare(W,H,images[0].im.format));
    MUST(!std::strcmp(zfg_backend_name(),"Auto"));
    std::fprintf(stderr,"create_resize_ms=%.6f\n",elapsed(total));
    auto started=Clock::now();
    Frame frame(PIX);
    auto stream=gzopen("clip-1080.gz","rb");
    MUST(stream && !gzbuffer(stream,1U<<18));
    for(unsigned k=0;k<25;++k){
        MUST(gzread(stream,frame.data(),unsigned(BYTES))==int(BYTES));
        std::fprintf(stderr,"frame=%u,%08x\n",k,checksum(frame.data()));
        if(k%4==0)put(frame,k/4);
    }
    MUST(gzgetc(stream)==-1 && gzeof(stream) && gzclose(stream)==Z_OK);
    std::fprintf(stderr,"source_ms=%.6f\n",elapsed(started));
    std::puts("driver,pass,period,a,b,hz,jitter_us,mult,paced,plan,slots,t1,t2,t3,start_ms,record_ms,ready_ms,gpu_ms,first_ms,last_ms,held,skipped,p1,p2,p3");
#ifdef __ANDROID__
    constexpr unsigned periods=24;
#else
    constexpr unsigned periods=2;
#endif
    const auto test=fixed(0);
    for(unsigned pass=0;pass<8;++pass){
        const bool paced=pass>=4;
        const unsigned pattern=pass%4;
        const unsigned mult=pattern==3?3:4;
        started=Clock::now();
        Timing report[periods]{};
        unsigned hz[periods]{};
        int jitter[periods]{};
        int64_t ticks=0;
        prime();
        zfg_configure(mult,120.f);
        fge_pacer_reset();
        g_readiness.Reset();
        auto origin=Clock::now();
        if(paced){
            Timing dummy;
            MUST(!pace(mult,issue_time(),0,dummy));
        }
        int64_t offset=0;
        for(unsigned n=0;n<periods;++n){
            hz[n]=pattern>=2?40:(!pattern && n>=6 && n<14?60:30);
            jitter[n]=pattern?(n%2?1100:-1100):0;
            ticks+=120/hz[n];
            offset+=jitter[n]*1000LL;
            auto due=origin+std::chrono::nanoseconds(ticks*1000000000LL/120+offset);
            std::this_thread::sleep_until(due);
            report[n]=group(due,n,paced,false,mult);
        }
        std::fprintf(stderr,"pass_ms=%u,%.6f\n",pass,elapsed(started));
        report[periods-1].checks=read(report[periods-1].slots);
        for(unsigned n=0;n<periods;++n){
            const auto& row=report[n];
            std::printf("%u,%u,%u,%u,%u,%u,%d,%u,%u,%u,%u,%.9f,%.9f,%.9f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%d,%u,%08x,%08x,%08x\n",
                        driver,pass,n,at(n),at(n+1),hz[n],jitter[n],mult,unsigned(paced),row.plan,row.slots,
                        row.phases[0],row.phases[1],row.phases[2],row.start,row.recorded,row.ready,row.gpu,
                        row.first,row.last,row.held,row.skipped,row.checks[0],row.checks[1],row.checks[2]);
        }
        std::fflush(stdout);
    }
    MUST(fixed(1)==test);
    zfg_device_lost();
    std::fprintf(stderr,"measure_ms=%.6f\n",elapsed(total));
}
}
extern "C" void sc_layer_cadence_info(int64_t*,int*){MUST(false);}
