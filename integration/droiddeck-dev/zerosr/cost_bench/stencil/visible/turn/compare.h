// Compress one endpoint sequence per packet. Never upload reference interiors.
// Collect a timestamp over the whole generated group, once per source pair.
// Postpone CPU grading until after the last repeat of that sequence.
struct Pair {
    unsigned id,gap;
    Frame a,b;
    std::vector<Frame> truth;
    std::vector<Output> reports;
};
Frame load_frame(gzFile stream){
    Frame f(PIX);
    MUST(gzread(stream,f.data(),unsigned(BYTES))==int(BYTES));
    return f;
}
auto pixels(const Frame& frame){
    MUST(frame.size()==PIX);
    return reinterpret_cast<const uint8_t*>(frame.data());
}
unsigned crc(const Frame& frame){
    return unsigned(crc32(0,pixels(frame),unsigned(BYTES)));
}
void grade(const Pair& p){
    const auto& y=p.reports.front().frames;
    for(unsigned i=0;i+1<p.gap;++i){
        bool last=i+2==p.gap;
        uint64_t scores[8]{};
        evaluate(W,H,last,pixels(y[i]),pixels(p.truth[i]),
                 pixels(i?y[i-1]:p.a),pixels(i?p.truth[i-1]:p.a),pixels(p.b),pixels(p.b),scores);
        const auto result=crc(y[i]),a=crc(p.a),b=crc(p.b),t=crc(p.truth[i]);
        for(unsigned round=0;round<p.reports.size();++round){
            const auto& q=p.reports[round];
            std::printf("%u,%u,%u,%u,%u,%u,%.7f,%.7f,%08x,%08x,%08x,%08x,%u,%u",
                        driver,H,p.id,p.gap,i+1,round,q.ms,q.record_ms,a,b,t,result,
                        unsigned(y[i]==p.a),unsigned(y[i]==p.b));
            for(const auto x:scores)std::printf(",%llu",(unsigned long long)x);
            std::puts("");
        }
#ifndef __ANDROID__
        if(std::getenv("ARC_DUMP")){
            std::string name="dump-"+std::to_string(H)+"-"+std::to_string(p.id)+".rgba";
            auto file=std::fopen(name.c_str(),i?"ab":"wb");
            MUST(file && std::fwrite(y[i].data(),1,BYTES,file)==BYTES && !std::fclose(file));
        }
#endif
    }
    std::fflush(stdout);
}
void measure(){
    auto started=Clock::now();
    auto fg=zerofg::Interpolator::Create(info);
    MUST(fg);
    MUST(fg->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    std::fprintf(stderr,"create_resize_ms=%.6f\n",elapsed(started));
#ifdef __ANDROID__
    constexpr unsigned rounds=8;
#else
    const unsigned rounds=std::getenv("ARC_REPEAT")?2:1;
#endif
    std::puts("driver,height,id,gap,phase,round,ms,record_ms,a,b,target,crc,equals_a,equals_b,"
              "rgb,severe,gradient,bad_gradient,temporal,bad_temporal,amplitude,reference");
    std::string file="clip-"+std::to_string(H)+".gz";
    auto stream=gzopen(file.c_str(),"rb");
    MUST(stream && !gzbuffer(stream,1U<<18));
    unsigned expected=0;
    uint32_t hdr[3];
    int n=gzread(stream,hdr,sizeof hdr);
    do {
        std::vector<Pair> pairs;
        do {
            MUST(n==sizeof hdr && hdr[0]==expected && hdr[1]>=2 && hdr[1]<=4 && hdr[2]==pairs.empty());
            Pair p{expected++,hdr[1],load_frame(stream),load_frame(stream)};
            MUST(pairs.empty() || pairs.back().b==p.a);
            for(unsigned i=1;i<p.gap;++i)p.truth.push_back(load_frame(stream));
            pairs.push_back(std::move(p));
            n=gzread(stream,hdr,sizeof hdr);
        } while(n==sizeof hdr && !hdr[2]);
        for(unsigned round=0;round<rounds;++round){
            fg->ResetReallyZeroHistory();
            unsigned seq=0;
            for(auto& p:pairs){
                upload(p.a,p.b,++seq);
                auto q=run(fg.get(),int(p.gap),false,false,false);
                MUST(q.frames.size()==p.gap-1 && q.ms>0 && q.record_ms>0 && !q.blits);
                if(round){
                    MUST(q.frames==p.reports.front().frames);
                    q.frames.clear();
                }
                p.reports.push_back(std::move(q));
            }
        }
        for(const auto& p:pairs)grade(p);
    } while(n>0);
    MUST(!n && gzeof(stream) && gzclose(stream)==Z_OK);
}
}
int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(120);
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
#else
    MUST(argc==1);
#endif
    open_gpu(turnip?argv+2:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();
    MUST(timestamp);
    measure();
    teardown();
    alarm(0);
    return 0;
}
