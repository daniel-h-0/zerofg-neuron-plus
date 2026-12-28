// CPU Vulkan replay, one selected arm per process. Input contains only A, B,
// the phase count and the history flag. No target data enters this program.
void stream(){
    auto fg=zerofg::Interpolator::Create(info);
    MUST(fg);
    MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    Frame a(PIX), b(PIX);
    uint64_t sequence=0;
    uint32_t args[2]{};
    while(true){
        const auto got=std::fread(args,1,sizeof args,stdin);
        if(!got && std::feof(stdin))break;
        MUST(got==sizeof args && args[0]>=1 && args[0]<=3 && args[1]<=1);
        MUST(std::fread(a.data(),1,BYTES,stdin)==BYTES);
        MUST(std::fread(b.data(),1,BYTES,stdin)==BYTES);
        if(args[1]){
            fg->ResetReallyZeroHistory();
            sequence=1;
        }
        MUST(sequence>0);
        upload(a,b,sequence++);
        const auto result=run(fg.get(),args[0]+1,false,false,false);
        MUST(result.frames.size()==args[0]);
        const auto stage=args[0]==1?2u:8u;
        MUST(stages[arm]&stage);
        for(const auto& frame:result.frames)
            MUST(std::fwrite(frame.data(),1,BYTES,stdout)==BYTES);
        MUST(std::fflush(stdout)==0);
    }
}
}

int main(int argc,char** argv){
    MUST(argc==2);
    for(arm=0;arm<count && std::strcmp(argv[1],labels[arm]);++arm){}
    MUST(arm<count);
    open_gpu(nullptr);
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
    setup();
    stream();
    teardown();
    return 0;
}
