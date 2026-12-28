int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(145);
    const int rounds=4;
#else
    alarm(1200);
    const int rounds=getenv("GPU_SMOKE")?1:4;
    if(argc==2 && !std::strcmp(argv[1],"--inputs")){
        gzFile file=gzopen("first-nine.gz","rb");MUST(file);
        for(int i=0;i<clip_count;++i)
            for(const Frame& frame:decode(file))
                MUST(std::fwrite(frame.data(),1,BYTES,stdout)==BYTES);
        finish(file);
        return 0;
    }
#endif
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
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
