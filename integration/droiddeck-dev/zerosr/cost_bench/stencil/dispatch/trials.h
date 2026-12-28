#if KIT_HEIGHT==720
#include "packets.h"
#else
#include "scenes.h"
uint32_t crc(const Frame& frame){
    MUST(frame.size()==PIX);
    return crc32(0,reinterpret_cast<const unsigned char*>(frame.data()),unsigned(BYTES));
}
#endif
using Interp=decltype(zerofg::Interpolator::Create(info));
using Engines=std::array<Interp,count>;
void reset(Engines& set){
    for(auto& it:set)it->ResetReallyZeroHistory();
}
#ifdef __ANDROID__
const int small=0, rounds=4;
#else
const int small=std::getenv("GPU_SMALL")?1:0;
const int rounds=std::getenv("GPU_STRESS")?4:1;
#endif
int order(int id,int round,int at){
    const int seed=(id+1)%count;
    return (seed+(round&1?count-1-at:at)+round/2+count)%count;
}
void compare(Engines& set,int id,int round,int pair,int start,int factor,const Frame& a,const Frame& b){
    upload(a,b,start/factor+1);
    const auto crcA=crc(a),crcB=crc(b);
    const bool abort=round==3;
    std::array<Output,count> results;
    for(int at=0;at<count;at++){
        arm=order(id,round,at);
        if(abort)run(set[arm].get(),factor,true,false,false);
        results[arm]=run(set[arm].get(),factor,false,false,false);
    }
    for(int phase=1;phase<factor;++phase) {
        const auto& x=results[0].frames[phase-1];
        auto ref=crc(x);
        for(int at=0;at<count;at++){
            const int i=order(id,round,at);
            const auto& r=results[i];
            MUST(r.ms>0 && !r.blits && int(r.frames.size())==factor-1);
            const auto& y=r.frames[phase-1];
            auto other=crc(y);
            int changed=0,largest=0,high=0;
            if(x!=y)for(uint32_t k=0;k<PIX;++k) {
                if(x[k]==y[k])continue;
                ++changed;
                int d=0;
                for(int u=0;u<32;u+=8)d=std::max(d,std::abs(int((x[k]>>u)&255u)-int((y[k]>>u)&255u)));
                if(d>1)++high;
                largest=std::max(largest,d);
            }
            std::printf("%u,%u,%d,%d,%d,%d,%d,%d,%d,%d,%s,%u,%u,%u,%u,%d,%d,%d,%.8f\n",
                        driver,H,id,round,pair,start,factor,phase,int(abort),at,labels[i],
                        crcA,crcB,ref,other,changed,largest,high,r.ms);
        }
    }
}
void tests(){
    MUST(timestamp && tickmask);
    Engines engines;
    for(arm=0;arm<count;++arm){
        auto& engine=engines[arm];
        engine=zerofg::Interpolator::Create(info);
        MUST(engine);
        MUST(engine->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    }
    std::puts("driver,height,id,round,pair,start,factor,phase,abandon,slot,arm,crcA,crcB,ref,result,changed,maximum,high,ms");
#if KIT_HEIGHT==720
    gzFile file=gzopen("first-nine.gz","rb");
    MUST(file);
    for(int index=0;index<clip_count;++index){
        Clip clip=decode(file);
        if(small && index>0)continue;
        for(int round=0;round<rounds;++round){
            int pair=0;
            for(int n:{2,3,4}){
                reset(engines);
                for(int start=0;start+n<clip_frames;start+=n,++pair){
                    compare(engines,index*8+pair,round,pair,start,n,clip[start],clip[start+n]);
                }
            }
            MUST(pair==8);
        }
        std::fflush(stdout);
    }
    finish(file);
#else
    load();
    const auto suite=cases();
    for(int round=0;round<rounds;++round){
        int id=-1;
        for(const auto& v:suite) {
            ++id;
            if(small && id>1 && (id<15 || id>17))continue;
            if(!v.next())reset(engines);
            const Frame a=picture(v,0).pixel,b=picture(v,v.factor).pixel;
            compare(engines,id,round,v.pair,v.pair*v.factor,v.factor,a,b);
            std::fflush(stdout);
        }
    }
#endif
    for(int i=0;i<count;++i){
        std::fprintf(stderr,"%s stages=%02x\n",labels[i],stages[i]);
        const auto required=(!transfer&&!packed)?42u:21u;
        MUST((stages[i]&required)==required);
    }
}
}
int main(int argc,char** argv){
#ifdef __ANDROID__
    alarm(200);
#else
    alarm(2400);
    if(argc==2 && !std::strcmp(argv[1],"--inputs")){
#if KIT_HEIGHT==720
        gzFile file=gzopen("first-nine.gz","rb");MUST(file);
        for(int i=0;i<clip_count;++i)for(const Frame& frame:decode(file))MUST(std::fwrite(frame.data(),1,BYTES,stdout)==BYTES);
        finish(file);
#else
        load();
        for(const auto& test:cases())for(int p=0;p<=test.factor;++p){
            auto frame=picture(test,p);
            MUST(std::fwrite(frame.pixel.data(),4,PIX,stdout)==PIX);
        }
#endif
        return 0;
    }
    compat=std::getenv("GPU_COMPAT");
    transfer=std::getenv("GPU_TRANSFER");
    packed=std::getenv("GPU_PACKED");
#endif
    if(argc==5 && !std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
    open_gpu(turnip?argv+2:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();
    tests();
    teardown();
    alarm(0);
    return 0;
}
