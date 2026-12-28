void tests(int rounds){
    MUST(timestamp && tickmask);
    auto baseline=zerofg::Interpolator::Create(info);
    auto option=trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info));
    MUST(baseline && option);
    MUST(baseline->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(option->Resize(W,H,images[0].im.format,images[2].im.format)==trial::Status::kSuccess);
    std::puts("driver,clip,round,pair,start,factor,phase,first,discarded,crcA,crcB,crcGT,crc0,crc1,ms0,ms1,changed,better,worse,fixed,added,best_gain,worst_loss,rgb0,q0,severe0,single0,worst0,vertical0,horizontal0,temporal0,rgb1,q1,severe1,single1,worst1,vertical1,horizontal1,temporal1");
    gzFile file=gzopen("first-nine.gz","rb");
    MUST(file);
    for(int index=0;index<clip_count;++index){
        Clip clip=decode(file);
        std::map<std::pair<int,int>,Evidence> proof;
        for(int round=0;round<rounds;++round){
            int pair=0;
            for(int factor:{2,3,4}){
                baseline->ResetReallyZeroHistory();option->ResetReallyZeroHistory();
                History history;
                for(int start=0;start+factor<clip_frames;start+=factor,++pair){
                    upload(clip[start],clip[start+factor],start/factor+1);
                    const bool trial_first=(index+round+pair)&1,abandon=round==3;
                    auto execute=[&](auto* engine){
                        if(abandon)run(engine,factor,true,false,false);
                        return run(engine,factor,false,false,false);
                    };
                    Output a,b;
                    if(trial_first){b=execute(option.get());a=execute(baseline.get());}
                    else{a=execute(baseline.get());b=execute(option.get());}
                    MUST(a.ms>0 && b.ms>0 && !a.blits && !b.blits);
                    for(int phase=1;phase<factor;++phase){
                        const Frame& x=a.frames[phase-1];const Frame& y=b.frames[phase-1];
                        auto& p=proof[{pair,phase}];
                        if(!round)p=score(x,y,clip,start,factor,phase,history);
                        else MUST(crc(x)==p.left && crc(y)==p.right);
                        std::printf("%u,%d,%d,%d,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.7f,%.7f",driver,index,round,pair,start,factor,phase,int(trial_first),int(abandon),p.a,p.b,p.target,p.left,p.right,a.ms,b.ms);
                        for(auto v:{p.changed,p.better,p.worse,p.fixed,p.added,p.worst_gain,p.worst_loss})
                            std::printf(",%lld",v);
                        for(const auto& s:{p.control,p.trial})
                            for(auto v:{s.rgb,s.squared,s.severe,s.lonely,s.worst,s.vertical,s.horizontal,s.temporal})
                                std::printf(",%lld",v);
                        std::puts("");
                    }
                }
            }
            MUST(pair==8 && proof.size()==14);
            std::fflush(stdout);
        }
    }
    finish(file);
}
