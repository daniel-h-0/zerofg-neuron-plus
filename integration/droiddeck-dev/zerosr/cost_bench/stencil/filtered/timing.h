// Host diagnostic. A single pair of rendered endpoints admits three
// different event times. All trajectories use the same moving background.
Image sign_picture(const Frame& background,int position,Filter filter){
    Image sample{background, Region(PIX)};
    for(int y=0;y<351;++y)for(int x=0;x<470;++x){
        int u=(x+22-y/25)%22;
        if((u>=10 || y%77>=72) && y%91>=7)continue;
        int pixel=(160+y+5*position/4)*W+349+x+13*position/4;
        sample.pixel[pixel]=u<5?rgb(23,28,32):rgb(227,229,233);
        sample.owner[pixel]=2;
    }
    if(filter==Filter::Half)sample.pixel=transform<Filter::Half>(sample.pixel);
    if(filter==Filter::Blur)sample.pixel=transform<Filter::Blur>(sample.pixel);
    if(filter==Filter::Sharp)sample.pixel=transform<Filter::Sharp>(sample.pixel);
    return sample;
}

void hidden_timing(){
    MUST(H==720 && W==1280);
    std::array<Frame,5> bg;
    for(auto& picture:bg){
        picture.resize(PIX);
        MUST(fread(picture.data(),4,PIX,stdin)==PIX);
    }
    MUST(fgetc(stdin)==EOF);
    auto fast=zerofg::Interpolator::Create(info);
    auto option=trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info));
    MUST(fast && option);
    MUST(fast->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(option->Resize(W,H,images[0].im.format,images[2].im.format)==trial::Status::kSuccess);
    std::puts("filter,phase,event,crcA,crcB,crcGT,crc0,crc1,changed,fixed,added,worse,stray,rgb0,rgb1");
    int step=0;
    for(std::string name:{"raw","half","box","contrast"}){
        Filter filter=identify(name+".");
        const auto a=sign_picture(bg.front(),0,filter),b=sign_picture(bg.back(),4,filter);
        fast->ResetReallyZeroHistory();option->ResetReallyZeroHistory();
        upload(a.pixel,b.pixel,++step);
        const auto x=run(fast.get(),4,false,false,false);
        const auto y=run(option.get(),4,false,false,false);
        MUST(x.blits==0 && y.blits==0);
        for(int j=1;j<=3;++j){
            const auto& before=x.frames[j-1];const auto& after=y.frames[j-1];
            for(auto position:{j,4,0}){
                const auto truth=sign_picture(bg[j],position,filter);
                const auto score=evaluate(before,after,a,b,truth);
                MUST(!score.alpha);
                std::printf("%s,%d,%s,%u,%u,%u,%u,%u,%lld,%lld,%lld,%lld,%lld,%lld,%lld\n",
                            name.c_str(),j,position==j?"steady":position==4?"early":"late",
                            fingerprint(a.pixel),fingerprint(b.pixel),score.gt,
                            fingerprint(before),fingerprint(after),score.changed,score.fixed,
                            score.added,score.worse,score.stray,score.err0,score.err1);
            }
        }
    }
}

int main(int argc,char** argv){
    if(argc!=2 || std::strcmp(argv[1],"--timing"))return replay_main(argc,argv);
    alarm(1200);
    open_gpu(nullptr);
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
    setup();
    hidden_timing();
    teardown();
    return 0;
}
