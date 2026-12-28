#if KIT_HEIGHT==720
#include "packets.h"
#else
#include "scenes.h"
uint32_t crc(const Frame& f){return crc32(0,reinterpret_cast<const unsigned char*>(f.data()),BYTES);}
#endif
using Interp=decltype(zerofg::Interpolator::Create(info));
using Engines=std::array<Interp,count>;
void compare(Engines& engines,int id,int round,int start,int n,const Frame& a,const Frame& b,const std::vector<Frame>& truth){
    if(!start)for(auto& e:engines)e->ResetReallyZeroHistory();
    upload(a,b,start/n+1);
    std::array<Output,count> results;
    std::array<int,count> order;
    for(int at=0;at<count;++at){
        arm=(id+1+(round%2?count-1-at:at))%count;
        order[arm]=at;
        if(round==3)run(engines[arm].get(),n,true,false,false);
        results[arm]=run(engines[arm].get(),n,false,false,false);
        MUST(results[arm].ms>0 && !results[arm].blits);
    }
    for(int p=0;p<n-1;++p){
        const Frame& x=results[0].frames[p];
        const Frame& gt=truth[p];
        MUST(results[2].frames[p]==x && results[1].frames[p]==results[3].frames[p]);
        const Frame& y=results[1].frames[p];
        int moved=0,fixed=0,added=0,delta=0,adj=0,maximum=0;
        for(unsigned j=0;j<PIX;++j){
            MUST((x[j]>>24)==255 && (y[j]>>24)==255);
            if(x[j]==y[j] && (!p || results[0].frames[p-1][j]==results[1].frames[p-1][j]))continue;
            moved+=x[j]!=y[j];
            int lo=0,hi=0;
            for(int k=0;k<24;k+=8){
                auto value=[&](const Frame& f){return int((f[j]>>k)&255);};
                const int before=value(x)-value(gt),after=value(y)-value(gt);
                lo=std::max(lo,std::abs(before));hi=std::max(hi,std::abs(after));
                delta+=std::abs(after)-std::abs(before);
                maximum=std::max(maximum,std::abs(after-before));
                if(p)adj+=std::abs(after-value(results[1].frames[p-1])+value(truth[p-1]))
                         -std::abs(before-value(results[0].frames[p-1])+value(truth[p-1]));
            }
            fixed+=lo>=64&&hi<64;added+=lo<64&&hi>=64;
        }
        std::printf("%u,%u,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%d,%d,%d,%d,%d,%d",driver,H,id,round,start,n,p+1,
                    crc(a),crc(b),crc(gt),crc(x),crc(y),moved,fixed,added,delta,adj,maximum);
        for(int i=0;i<count;++i)std::printf(",%d,%.8f",order[i],results[i].ms);
        std::puts("");
    }
}
void tests(){
    MUST(timestamp && tickmask);
    Engines engines;
    for(arm=0;arm<count;++arm){
        auto& e=engines[arm];
        e=zerofg::Interpolator::Create(info);
        MUST(e && e->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    }
    std::puts("driver,height,id,round,start,factor,phase,left,right,truth,ordinary,candidate,moved,fixed,added,delta,adj,maximum,pos0,ms0,pos1,ms1,pos2,ms2,pos3,ms3");
#ifdef __ANDROID__
    constexpr int rounds=4;
#else
    constexpr int rounds=1;
#endif
#if KIT_HEIGHT==720
    gzFile file=gzopen("first-nine.gz","rb");MUST(file);
    for(int i=0;i<clip_count;++i){
        Clip frames=decode(file);
        for(int r=0;r<rounds;++r){
            int id=8*i;
            for(int n:{2,3,4})for(int s=0;s+n<clip_frames;s+=n){
                std::vector<Frame> gt(frames.begin()+s+1,frames.begin()+s+n);
                compare(engines,id++,r,s,n,frames[s],frames[s+n],gt);
            }
            MUST(id==8*i+8);
            std::fflush(stdout);
        }
    }
    finish(file);
#else
    load();
    for(int r=0;r<rounds;++r){
        int id=0;
        for(const auto& v:cases()){
            std::vector<Frame> gt;
            for(int p=1;p<v.factor;++p)gt.push_back(picture(v,p).pixel);
            compare(engines,id++,r,v.pair*v.factor,v.factor,picture(v,0).pixel,picture(v,v.factor).pixel,gt);
            std::fflush(stdout);
        }
    }
#endif
    for(int i=0;i<count;++i){
        std::fprintf(stderr,"%s stages=%02x\n",labels[i],stages[i]);
        MUST((stages[i]&10u)==10u);
    }
}
}
int main(int argc,char** argv){
    alarm(300);
    if(argc==5&&!std::strcmp(argv[1],"--turnip"))turnip=true;
    else if(argc!=1)return 2;
    open_gpu(turnip?argv+2:nullptr);
#ifndef __ANDROID__
    MUST(driver==VK_DRIVER_ID_MESA_LLVMPIPE);
#endif
    setup();tests();teardown();
    return 0;
}
