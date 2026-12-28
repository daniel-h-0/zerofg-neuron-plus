// Report the scope of any repeat discrepancy before the equality
// assertion aborts. No image data leaves the device.
void instability(unsigned id,unsigned phase,unsigned round,const Frame& old,const Frame& next){
    unsigned count=0,peak=0,severe=0,left=W,right=0,top=H,bottom=0;
    for(unsigned i=0;i<PIX;++i){
        if(old[i]==next[i])continue;
        ++count;
        left=std::min(left,i%W);
        right=std::max(right,i%W);
        top=std::min(top,i/W);
        bottom=std::max(bottom,i/W);
        unsigned diff=0;
        for(int c=0;c<4;++c){
            int x=(old[i]>>(8*c))&255u,y=(next[i]>>(8*c))&255u;
            diff=std::max(diff,unsigned(std::abs(x-y)));
        }
        peak=std::max(peak,diff);
        severe+=diff>=64;
    }
    if(count)std::fprintf(stderr,
        "unstable id=%u phase=%u round=%u count=%u severe=%u peak=%u box=%u,%u-%u,%u crc=%08x/%08x\n",
        id,phase,round,count,severe,peak,left,top,right,bottom,crc(old),crc(next));
}
