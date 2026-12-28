// Real adapter and command path. No presentation, capture, or live driver selection here.
using Check = std::array<unsigned,3>;
struct Timing {
    unsigned plan;
    double start_ms, recorded_ms, ready_ms, gpu_ms;
    Check checks{};
};

unsigned checksum(const void* frame){
    return unsigned(crc32(0,static_cast<const Bytef*>(frame),unsigned(BYTES)));
}

Check read_slots(){
    begin();
    wall(cmd);
    for(unsigned i=0;i<3;i++){
        region.bufferOffset=i*BYTES;
        vkCmdCopyImageToBuffer(cmd,images[2+i].im.image,VK_IMAGE_LAYOUT_GENERAL,staging,1,&region);
    }
    wall(cmd);
    submit();
    return {checksum(data),checksum(data+PIX),checksum(data+PIX*2)};
}

void process(unsigned image,unsigned seq,unsigned requested){
    const auto& src=images[image].im;
    zfg_process(cmd,src.image,src.view,W,H,src.format,seq,requested);
}

void prime(){
    zfg_forget_targets();
    zfg_configure(4,120.0f);
    MUST(!zfg_plan(3,1));
    begin();
    wall(cmd);
    process(0,1,0);
    wall(cmd);
    submit();
    zfg_commit_history_update();
}

Timing group(Clock::time_point due,unsigned n){
    auto started=Clock::now();
    Timing t{};
    t.start_ms=std::chrono::duration<double,std::milli>(started-due).count();
    t.plan=zfg_plan(3,n+2);
    MUST(t.plan<=3);
    // Fixed workload. Log the adaptive capacity independently even when it would thin the group.
    constexpr float phases[]={.25f,.50f,.75f};
    zfg_set_phases(phases,3);
    begin();
    vkCmdResetQueryPool(cmd,timestamp,0,2);
    wall(cmd);
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,0);
    process((n+1)%2,n+2,3);
    for(unsigned i=0;i<3;i++){
        MUST(zfg_phase(i,3)==phases[i]);
        const auto& slot=images[2+i].im;
        zfg_generate(cmd,i,3,slot.image,slot.view,W,H);
    }
    MUST(zfg_group_complete(3));
    vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,1);
    wall(cmd);
    t.recorded_ms=elapsed(started);
    submit();
    zfg_commit_history_update();
    t.ready_ms=elapsed(due);
    uint64_t ticks[2]{};
    OK(vkGetQueryPoolResults(device,timestamp,0,2,sizeof ticks,ticks,sizeof(uint64_t),
                             VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
    t.gpu_ms=double((ticks[1]-ticks[0])&tickmask)*tick;
    MUST(t.gpu_ms>0 && t.recorded_ms>0);
    return t;
}

void measure(){
    auto started=Clock::now();
    zfg_device_ready(instance_fn,instance,gpu,device,VK_API_VERSION_1_3,1,1);
    MUST(zfg_caps_ok() && zfg_start() && zfg_prepare(W,H,images[0].im.format));
    MUST(!std::strcmp(zfg_backend_name(),"Auto"));
    std::fprintf(stderr,"create_resize_ms=%.6f\n",elapsed(started));
    auto stream=gzopen("clip-1080.gz","rb");
    MUST(stream && !gzbuffer(stream,1U<<18));
    std::puts("driver,id,a,b,pass,period,plan,start_ms,record_ms,ready_ms,gpu_ms,p1,p2,p3");
#ifdef __ANDROID__
    constexpr unsigned periods=24;
#else
    constexpr unsigned periods=2;
#endif
    for(unsigned id:{1u,2u}){
        Frame a(PIX),b(PIX);
        MUST(gzread(stream,a.data(),unsigned(BYTES))==int(BYTES));
        MUST(gzread(stream,b.data(),unsigned(BYTES))==int(BYTES));
        Frame truth[3]={Frame(PIX),Frame(PIX),Frame(PIX)};
        for(auto& t:truth)MUST(gzread(stream,t.data(),unsigned(BYTES))==int(BYTES));
        std::map<Check,bool> seen[2];
        const unsigned ca=checksum(a.data()),cb=checksum(b.data());
        upload(a,b,1);
        Check last{};
        for(unsigned pass=0;pass<2;pass++){
            prime();
            Timing report[periods]{};
            const auto origin=Clock::now();
            for(unsigned i=0;i<periods;i++){
                auto due=Clock::now();
                if(pass){
                    due=origin+std::chrono::nanoseconds((i+1)*1000000000LL/30);
                    std::this_thread::sleep_until(due);
                }
                auto& row=report[i];
                row=group(due,i);
                // Full validation is a separate untimed run. No staging copies in the paced train.
                if(!pass || i+1==periods)row.checks=read_slots();
                const unsigned rev=i%2;
                if(!pass && seen[rev].emplace(row.checks,true).second){
                    auto bytes=[](const uint32_t* p){return reinterpret_cast<Pixel>(p);};
                    Pixel prior=bytes((rev?b:a).data()),prior_truth=prior;
                    const Pixel after=bytes((rev?a:b).data());
                    for(unsigned j=0;j<3;j++){
                        Pixel image=bytes(data+j*PIX),target=bytes(truth[rev?2-j:j].data());
                        uint64_t metrics[8]{};
                        evaluate(W,H,j==2,image,target,prior,prior_truth,after,after,metrics);
                        std::fprintf(stderr,"grade=%u,%u,%08x,%08x,%08x,%u,%08x",id,rev,
                                     row.checks[0],row.checks[1],row.checks[2],j+1,checksum(target));
                        for(auto v:metrics)std::fprintf(stderr,",%llu",(unsigned long long)v);
                        std::fputc('\n',stderr);
                        prior=image;
                        prior_truth=target;
                    }
                }
            }
            if(!pass)last=report[periods-1].checks;
            else MUST(last==report[periods-1].checks);
            for(unsigned n=0;n<periods;n++){
                const auto& row=report[n];
                std::printf("%u,%u,%08x,%08x,%u,%u,%u,%.7f,%.7f,%.7f,%.7f,%08x,%08x,%08x\n",
                    driver,id,ca,cb,pass,n,row.plan,row.start_ms,row.recorded_ms,row.ready_ms,row.gpu_ms,
                    row.checks[0],row.checks[1],row.checks[2]);
            }
            std::fflush(stdout);
        }
    }
    MUST(gzgetc(stream)==-1 && gzeof(stream) && gzclose(stream)==Z_OK);
    zfg_device_lost();
}
}
extern "C" void sc_layer_cadence_info(int64_t*,int*){MUST(false);}
