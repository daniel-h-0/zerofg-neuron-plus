// Optional final section of the paired descriptor replay. Emit diagnostics
// separately. The main timing schedule, order and counters stay unchanged.
void joined_checks(){
    for(int order=0;order<2;++order){
        decltype(zerofg::Interpolator::Create(info)) control;
        decltype(trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info))) option;
        uint64_t init0=0,init1=0;
        auto init=[&](auto& fg,auto properties,auto ok){
            const auto t=clocks();
            fg=std::remove_reference_t<decltype(*fg)>::Create(properties);
            MUST(fg && fg->Resize(W,H,images[0].im.format,images[2].im.format)==ok);
            return clocks()-t;
        };
        auto ordinary=[&](){init0=init(control,info,zerofg::Status::kSuccess);};
        auto candidate=[&](){init1=init(option,std::bit_cast<trial::CreateInfo>(info),trial::Status::kSuccess);};
        if(order){candidate();ordinary();}else{ordinary();candidate();}
        for(int step=0;step<7;++step){
            const int m=step==0?2:(step==2||step==6?3:4);
            const Frame& a=source[step];
            const Frame& b=source[step==2?step:step==5?12:step+1];
            // Cold first pair, continuity, a held source, unknown identity,
            // rejected recording, declared cut, and a nearest-policy phase.
            upload(a,b,step<3?101+step:201+step*9);
            if(step==3)images[0].im.sequence=images[1].im.sequence=0;
            Output x,y;
            auto execute=[&](auto* fg,auto input,auto invalid,auto unsupported){
                if(step==4){
                    begin();
                    fg->BeginReallyZeroBatch();
                    auto image=[&](int n){return std::bit_cast<decltype(input)>(images[n].im);};
                    MUST(fg->Interpolate(cmd,0,image(0),image(1),0.5f,image(0))==invalid);
                    MUST(fg->Interpolate(cmd,0,image(0),image(1),0.0f,image(2))==unsupported);
                    OK(vkEndCommandBuffer(cmd));
                    OK(vkResetCommandPool(device,pool,0));
                    fg->EndReallyZeroBatch(false);
                    run(fg,m,true,false,false);
                }
                if(step==0||step==1){
                    // A fixed pause controls the time since our previous queue
                    // submission. No driver cache flush or power-state change.
                    timespec delay{0,250000000};
                    MUST(nanosleep(&delay,nullptr)==0);
                }
                return run(fg,m,false,step==5,step==6);
            };
            auto left=[&](){x=execute(control.get(),zerofg::Image{},zerofg::Status::kInvalidArgument,zerofg::Status::kUnsupported);};
            auto right=[&](){y=execute(option.get(),trial::Image{},trial::Status::kInvalidArgument,trial::Status::kUnsupported);};
            if(order){right();left();}else{left();right();}
            MUST(x.frames==y.frames && int(x.frames.size())==m-1);
            MUST(x.call==x.updates && y.call==y.updates && x.call>y.call && y.call);
            MUST(x.ms>0 && y.ms>0 && x.ns && y.ns);
            uint32_t crc=0;
            for(const auto& frame:x.frames)
                crc=crc32(crc,reinterpret_cast<const unsigned char*>(frame.data()),unsigned(BYTES));
            std::fprintf(stderr,"joined,%u,%u,%d,%d,%d,%u,%u,%u,%llu,%llu,%llu,%llu,%.8f,%.8f\n",
                driver,H,order,step,m,crc,x.call,y.call,(unsigned long long)init0,(unsigned long long)init1,
                (unsigned long long)x.ns,(unsigned long long)y.ns,x.ms,y.ms);
        }
    }
}
