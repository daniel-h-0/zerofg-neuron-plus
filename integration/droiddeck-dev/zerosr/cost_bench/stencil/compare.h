uint32_t fingerprint(const Frame& v){
    MUST(v.size()==PIX);
    return crc32(0,reinterpret_cast<const unsigned char*>(v.data()),unsigned(v.size()*4));
}
struct Score {
    long long body=0,changed=0,worse=0,stray=0,err0=0,err1=0,heavy0=0,heavy1=0,fixed=0,added=0;
    long long bar0=0,bar1=0,alpha=0,late=0,early=0,mismatch=0,off=0,delta0=0,delta1=0;
    uint32_t gt=0;
};
Score evaluate(const Frame& x,const Frame& y,const Image& a,const Image& b,const Image& truth){
    Score s;
    s.gt=fingerprint(truth.pixel);
    for(int i=0;i<int(PIX);++i){
        const bool bar=truth.owner[i]==2;
        const auto m=x[i],n=y[i],r=truth.pixel[i];
        const bool moved=m!=n;
        s.body+=bar;s.alpha+=channel(m,3)!=255 || channel(n,3)!=255;
        int before=0,after=0,peak0=0,peak1=0;
        int diff0=0,diff1=0;
        for(int k=0;k<3;++k){
            int c=channel(m,k),d=channel(n,k),t=channel(r,k);
            int l=std::abs(c-t),u=std::abs(d-t);
            before+=l;after+=u;peak0=std::max(peak0,l);peak1=std::max(peak1,u);
            if(moved){
                int prev=channel(a.pixel[i],k),next=channel(b.pixel[i],k);
                diff0+=std::abs(d-prev)-std::abs(c-prev);
                diff1+=std::abs(d-next)-std::abs(c-next);
            }
        }
        s.changed+=moved;s.worse+=before<after;s.stray+=moved&&!bar;
        s.err0+=before;s.err1+=after;s.heavy0+=peak0>=64;s.heavy1+=peak1>=64;
        s.fixed+=peak0>=64&&peak1<64;s.added+=peak0<64&&peak1>=64;
        s.bar0+=bar && peak0>=64;s.bar1+=bar && peak1>=64;
        s.late+=diff0>0;s.early+=diff1>0;s.delta0+=diff0;s.delta1+=diff1;
        s.mismatch+=moved && n!=r;
        s.off+=moved && a.pixel[i]==b.pixel[i];
    }
    return s;
}
struct Proof {
    uint32_t left,right,a,b;
    Score s;
};
void tests(int rounds){
    MUST(timestamp && tickmask);
    auto baseline=zerofg::Interpolator::Create(info);
    auto option=trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info));
    MUST(baseline && option);
    MUST(baseline->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(option->Resize(W,H,images[0].im.format,images[2].im.format)==trial::Status::kSuccess);
    auto all=cases();
    std::map<std::pair<int,int>,Proof> proof;
    std::puts("driver,height,round,id,case,start,factor,phase,first,discarded,crcA,crcB,crcGT,crc0,crc1,ms0,ms1,body,changed,worse,stray,rgb0,rgb1,severe0,severe1,fixed,added,bar0,bar1,alpha,late,early,mismatch,off,deltaA,deltaB");
    for(int round=0;round<rounds;++round){
        uint32_t previous=0;
        for(int i=0;i<int(all.size());++i){
            const auto& c=all[i];
            const auto a=picture(c,0),b=picture(c,c.factor);
            auto crcA=fingerprint(a.pixel),crcB=fingerprint(b.pixel);
            if(!c.next()){
                baseline->ResetReallyZeroHistory();option->ResetReallyZeroHistory();
            }else{MUST(crcA==previous);}
            previous=crcB;
            upload(a.pixel,b.pixel,i+1);
            const bool trial_first=(round+i)&1,abandon=round==3;
            Output out0,out1;
            auto execute=[&](auto* engine){
                if(abandon)run(engine,c.factor,true,false,false);
                return run(engine,c.factor,false,false,false);
            };
            if(trial_first){out1=execute(option.get());out0=execute(baseline.get());}
            else{out0=execute(baseline.get());out1=execute(option.get());}
            MUST(out0.ms>0 && out1.ms>0 && out0.blits==0 && out1.blits==0);
            for(int p=1;p<c.factor;++p){
                const auto& x=out0.frames[p-1];const auto& y=out1.frames[p-1];
                auto crc0=fingerprint(x),crc1=fingerprint(y);
                auto& k=proof[{i,p}];
                if(round==0){
                    k={crc0,crc1,crcA,crcB,evaluate(x,y,a,b,picture(c,p))};
                }else{
                    MUST(crc0==k.left && crc1==k.right && k.a==crcA && k.b==crcB);
                }
                const auto& s=k.s;
                std::printf("%u,%d,%d,%d,%s,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.7f,%.7f",driver,int(H),round,i,c.name.c_str(),c.matched()?c.pair+17:0,c.factor,p,int(trial_first),int(abandon),crcA,crcB,s.gt,crc0,crc1,out0.ms,out1.ms);
                for(long long v:{s.body,s.changed,s.worse,s.stray,s.err0,s.err1,s.heavy0,s.heavy1,s.fixed,s.added,s.bar0,s.bar1,s.alpha,s.late,s.early,s.mismatch,s.off,s.delta0,s.delta1})std::printf(",%lld",v);
                std::puts("");
            }
            std::fflush(stdout);
        }
    }
}
