// Destructive filtering is excluded. RGB deltas are unsigned modular bytes.
static_assert(W==1280 && H==720);
constexpr int clip_count=20,clip_frames=9;

uint32_t crc(const Frame& frame){
    MUST(frame.size()==PIX);
    return crc32(0,reinterpret_cast<const unsigned char*>(frame.data()),unsigned(frame.size()*4));
}

using Clip=std::array<Frame,clip_frames>;

Clip decode(gzFile file){
    Clip frames;
    std::vector<uint8_t> plane(3*PIX);
    for(Frame& frame:frames){
        MUST(gzread(file,plane.data(),unsigned(plane.size()))==int(plane.size()));
        frame.resize(PIX);
        for(int y=0;y<int(H);++y){
            uint8_t r=0,g=0,b=0;
            for(int x=0;x<int(W);++x){
                int i=y*W+x;
                r+=plane[i];g+=plane[i+PIX];b+=plane[i+2*PIX];
                frame[i]=uint32_t(uint8_t(g+r))|(uint32_t(g)<<8)|(uint32_t(uint8_t(g+b))<<16)|0xff000000u;
            }
        }
    }
    return frames;
}

void finish(gzFile file){
    uint8_t end=0;
    MUST(gzread(file,&end,1)==0 && gzeof(file));
    MUST(gzclose(file)==Z_OK);
}
