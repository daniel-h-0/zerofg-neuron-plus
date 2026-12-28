uint32_t hash(const Frame& f){
    MUST(f.size()==PIX);
    return crc32(0,reinterpret_cast<const unsigned char*>(f.data()),unsigned(BYTES));
}
void tests(int rounds){
    MUST(timestamp && tickmask);
    auto control=zerofg::Interpolator::Create(info);
    auto trial=trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info));
    MUST(control && trial);
    MUST(control->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(trial->Resize(W,H,images[0].im.format,images[2].im.format)==trial::Status::kSuccess);
    const auto list=cases();
    const int levels=H==720?6:7;
    std::puts("driver,height,round,id,case,trip,mult,phase,first,abort,crcA,crcB,ref,candidate,old_calls,new_calls,old_writes,new_writes,old_cpu_ns,new_cpu_ns,old_gpu_ms,new_gpu_ms");
    for(int round=0;round<rounds;++round){
        uint32_t previous=0;
        for(int i=0;i<int(list.size());++i){
            const Case& test=list[i];
#ifndef __ANDROID__
            if(std::getenv("GPU_SMALL") && i>2 && (i<15 || i>17)) continue;
#endif
            const auto a=picture(test,0);
            const auto b=picture(test,test.factor);
            const auto crcA=hash(a.pixel),crcB=hash(b.pixel);
            if(!test.next()){
                control->ResetReallyZeroHistory();
                trial->ResetReallyZeroHistory();
            }else MUST(previous==crcA);
            previous=crcB;
            upload(a.pixel,b.pixel,i+1);
            const bool flip=(round+i)%2,abort=round==rounds-1 && rounds>1;
            auto execute=[&](auto* engine){
                if(abort)run(engine,test.factor,true,false,false);
                return run(engine,test.factor,false,false,false);
            };
            Output x,y;
            if(flip){y=execute(trial.get());x=execute(control.get());}
            else{x=execute(control.get());y=execute(trial.get());}
            const int phases=test.factor-1;
            MUST(x.ms>0 && y.ms>0 && x.ns && y.ns);
            if(x.call!=(4u*levels+8u)*phases || y.call!=8u*phases+2u)
                std::fprintf(stderr,"observed counts %u %u for %u x%d\n",x.call,y.call,H,test.factor);
            MUST(x.call==(4u*levels+8u)*phases && y.call==8u*phases+2u);
            MUST(x.call==x.updates && y.call==y.updates);
            for(int j=0;j<phases;++j){
                const auto& l=x.frames[j];const auto& r=y.frames[j];
                MUST(l==r);
                std::printf("%u,%u,%d,%d,%s,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%.8f,%.8f\n",driver,H,round,i,test.name.c_str(),test.pair,test.factor,j+1,int(flip),int(abort),crcA,crcB,hash(l),hash(r),x.call,y.call,x.updates,y.updates,(unsigned long long)x.ns,(unsigned long long)y.ns,x.ms,y.ms);
            }
        }
        std::fflush(stdout);
    }
}
