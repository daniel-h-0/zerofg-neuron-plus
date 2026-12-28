struct Score {
    long long area=0,changed=0,worse=0,outside=0,err0=0,err1=0,severe0=0,severe1=0,fixed=0,added=0;
    long long bar0=0,bar1=0,bar=0,hud=0,other=0,hud_worse=0,hud_added=0,alpha=0,peak=0;
};
Score evaluate(const Frame& x,const Frame& y,const Clip& clip,const Frame& truth){
    Score s;
    for(unsigned j=0;j<H;++j)for(unsigned i=0;i<W;++i){
        uint32_t p=j*W+i;
        const auto m=x[p],n=y[p];
        const bool moved=m!=n;
        s.changed+=moved;
        s.alpha+=channel(m,3)!=255 || channel(n,3)!=255;
        if(i<clip.x0||i>=clip.x1||j<clip.y0||j>=clip.y1){s.outside+=moved;continue;}
        const auto r=truth[(j-clip.y0)*(clip.x1-clip.x0)+i-clip.x0];
        const auto tag=channel(r,3);
        int before=0,after=0,peak0=0,peak1=0;
        for(int k=0;k<3;++k){
            int c=channel(m,k),d=channel(n,k),t=channel(r,k);
            int l=std::abs(c-t),u=std::abs(d-t);
            before+=l;after+=u;peak0=std::max(peak0,l);peak1=std::max(peak1,u);
        }
        s.area++;s.worse+=after>before;
        s.err0+=before;s.err1+=after;
        s.severe0+=peak0>=64;s.severe1+=peak1>=64;
        s.fixed+=peak0>=64&&peak1<64;s.added+=peak0<64&&peak1>=64;
        s.bar0+=tag==2&&peak0>=64;s.bar1+=tag==2&&peak1>=64;
        s.bar+=moved&&tag==2;s.hud+=moved&&tag==6;s.other+=moved&&tag!=2&&tag!=6;
        s.hud_worse+=tag==6&&after>before;s.hud_added+=tag==6&&peak0<64&&peak1>=64;
        s.peak=std::max(s.peak,(long long)(after-before));
    }
    return s;
}
struct Proof {uint32_t crc0,crc1,crcA,crcB,crcGT;Score s;};
void tests(int rounds){
    MUST(timestamp&&tickmask);
    auto baseline=zerofg::Interpolator::Create(info);
    auto option=trial::Interpolator::Create(std::bit_cast<trial::CreateInfo>(info));
    MUST(baseline&&option);
    MUST(baseline->Resize(W,H,images[0].im.format,images[2].im.format)==zerofg::Status::kSuccess);
    MUST(option->Resize(W,H,images[0].im.format,images[2].im.format)==trial::Status::kSuccess);
    auto all=cases();
    std::map<std::pair<int,int>,Proof> proof;
    std::puts("driver,height,round,id,case,broken,start,gap,factor,phase,tick,first,discarded,crcA,crcB,crcGT,crc0,crc1,ms0,ms1,area,changed,worse,outside,rgb0,rgb1,severe0,severe1,fixed,added,bar0,bar1,bars,hud,other,hud_worse,hud_added,alpha,peak");
    for(int round=0;round<rounds;++round){
        uint32_t previous=0;
        for(int i=0;i<int(all.size());++i){
            const auto& c=all[i];
            const auto& clip=clips[c.clip];
            const auto& a=clip.frames[c.begin];
            const auto& b=clip.frames[c.begin+c.gap];
            auto crcA=fingerprint(a),crcB=fingerprint(b);
            if(c.reset()){
                baseline->ResetReallyZeroHistory();option->ResetReallyZeroHistory();
            }else MUST(crcA==previous);
            previous=crcB;
            upload(a,b,c.broken==2?3*(i+1):i+1);
            if(c.broken==1)images[0].im.sequence=images[1].im.sequence=0;
            const bool trial_first=(round+i)&1,abandon=round==3;
            Output out0,out1;
            auto execute=[&](auto* engine){
                if(abandon)run(engine,c.factor,true,false,false);
                return run(engine,c.factor,false,false,false);
            };
            if(trial_first){out1=execute(option.get());out0=execute(baseline.get());}
            else{out0=execute(baseline.get());out1=execute(option.get());}
            MUST(out0.ms>0&&out1.ms>0);
            for(int p=1;p<c.factor;++p){
                const auto& x=out0.frames[p-1];const auto& y=out1.frames[p-1];
                const auto& gt=clip.expected[c.tick(p)-1];
                const auto crc0=fingerprint(x),crc1=fingerprint(y),crcGT=fingerprint(gt);
                auto& k=proof[{i,p}];
                if(round==0)k={crc0,crc1,crcA,crcB,crcGT,evaluate(x,y,clip,gt)};
                else MUST(crc0==k.crc0&&crc1==k.crc1&&k.crcA==crcA&&k.crcB==crcB&&k.crcGT==crcGT);
                const auto& s=k.s;
                std::printf("%u,%d,%d,%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.7f,%.7f",driver,int(H),round,i,clip.name,c.broken,c.begin+14,c.gap,c.factor,p,c.tick(p)+28,int(trial_first),int(abandon),crcA,crcB,crcGT,crc0,crc1,out0.ms,out1.ms);
                for(long long v:{s.area,s.changed,s.worse,s.outside,s.err0,s.err1,s.severe0,s.severe1,s.fixed,s.added,s.bar0,s.bar1,s.bar,s.hud,s.other,s.hud_worse,s.hud_added,s.alpha,s.peak})std::printf(",%lld",v);
                std::puts("");
            }
            std::fflush(stdout);
        }
    }
}
