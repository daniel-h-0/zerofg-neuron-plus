// The pipe carries endpoints and phase count only. Preserve arbitrary
// input histories. The caller keeps all missing frames out of this process.
void stream(){
    auto fg=zerofg::Interpolator::Create(info);
    MUST(fg);
    MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(failed_as_requested==force_failure);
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
        if(retry)run(fg.get(),args[0]+1,true,false,false);
        auto result=run(fg.get(),args[0]+1,false,declared_cut,nearest_cut);
        MUST(result.frames.size()==args[0]);
        unsigned stage=args[0]==1?2u:8u;
        if(packed || transfer)stage>>=1;
        MUST(stages[arm]&stage);
        for(auto& frame:result.frames){
            if(packed)for(auto& pixel:frame){
                const auto unpack=[pixel](unsigned shift) { return (((pixel>>shift)&1023u)*255u+511u)/1023u; };
                pixel=unpack(0)|(unpack(10)<<8)|(unpack(20)<<16)|0xff000000u;
            }
            MUST(std::fwrite(frame.data(),1,BYTES,stdout)==BYTES);
        }
        MUST(std::fflush(stdout)==0);
    }
}
}

int main(int argc,char** argv){
    MUST(argc==2);
    const std::string mode(argv[1]);
    arm=0;
    retry=mode=="retry";
    declared_cut=mode=="declared";
    nearest_cut=mode=="nearest";
    packed=mode=="packed"||mode=="failpacked";
    transfer=mode=="transfer"||mode=="failtransfer";
    force_failure=mode=="failure"||mode=="failpacked"||mode=="failtransfer";
    MUST(retry||declared_cut||nearest_cut||packed||transfer||force_failure||mode=="control");
    open_gpu(nullptr);
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
    setup();
    stream();
    teardown();
    return 0;
}
