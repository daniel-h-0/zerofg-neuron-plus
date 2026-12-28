// The owner-run replay receives frozen RGB inputs and cropped RGB+region truth.
// Never present an ownership mask or a reference image to either interpolator.
struct Clip {
    char name[28]{};
    uint32_t x0=0,y0=0,x1=0,y1=0;
    std::array<Frame,7> frames;
    std::array<Frame,11> expected;
};
std::vector<Clip> clips;
int channel(uint32_t c,int k){return (c>>(8*k))&255;}
uint32_t fingerprint(const Frame& v){
    return crc32(0,reinterpret_cast<const unsigned char*>(v.data()),unsigned(v.size()*4));
}
void load(){
    std::string path="clip-"+std::to_string(H)+".gz";
    gzFile input=gzopen(path.c_str(),"rb");
    MUST(input);
    auto read=[&](void* dst,unsigned n){if(n)MUST(gzread(input,dst,n)==int(n));};
    auto word=[&](){uint32_t n;read(&n,sizeof(n));return n;};
    MUST(word()==20261227u && word()==H);
    const auto count=word();
    MUST(count==(H==720?6:3));
    clips.resize(count);
    std::vector<uint8_t> rgb(PIX*3);
    for(auto& c:clips){
        read(c.name,sizeof(c.name));
        MUST(c.name[0] && c.name[sizeof(c.name)-1]==0);
        c.x0=word();c.y0=word();c.x1=word();c.y1=word();
        MUST(c.x0<=c.x1 && c.x1<=W && c.y0<=c.y1 && c.y1<=H);
        for(auto& f:c.frames){
            read(rgb.data(),unsigned(rgb.size()));
            f.resize(PIX);
            for(size_t i=0;i<PIX;++i)
                f[i]=uint32_t(rgb[3*i])|(uint32_t(rgb[3*i+1])<<8u)|(uint32_t(rgb[3*i+2])<<16u)|0xff000000u;
        }
        for(auto& gt:c.expected){
            gt.resize((c.x1-c.x0)*(c.y1-c.y0));
            read(gt.data(),unsigned(gt.size()*4));
        }
    }
    MUST(gzgetc(input)==-1 && gzeof(input) && gzclose(input)==Z_OK);
}
struct Case {
    int clip, factor, begin, gap, broken;
    int tick(int phase) const {return begin*2+2*phase*gap/factor;}
    bool reset() const {return !begin;}
};
std::vector<Case> cases(){
    std::vector<Case> all;
    for(int n=0;n<int(clips.size());++n){
        for(int factor:{2,4,3}){
            const int gap=factor==2?1:factor==4?2:3;
            for(int i=0;i<6;i+=gap)all.push_back({n,factor,i,gap,0});
        }
    }
    // Re-use the positive inputs with either missing sequence numbers or
    // a known break at every step. Neither may predict motion from history.
    for(int mode=1;mode<=2;++mode)
        for(int i=0;i<6;++i)all.push_back({0,2,i,1,mode});
    return all;
}
