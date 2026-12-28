int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(115);
    const int rounds=4;
#else
    alarm(1200);
    const int rounds=getenv("GPU_SMOKE")?1:4;
    if(argc==2 && !std::strcmp(argv[1],"--inputs")){
        load();
        for(const auto& test:cases())for(int p=0;p<=test.factor;++p){
            auto frame=picture(test,p);
            MUST(std::fwrite(frame.pixel.data(),4,PIX,stdout)==PIX);
        }
        return 0;
    }
#endif
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
    load();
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
