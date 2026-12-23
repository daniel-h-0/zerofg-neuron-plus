// Host check at the size the slot does not serve. The 1080p worker has
// the new session fields and the refusal, and nothing else of the slot.
// It must refuse to arm, leave the offered buffer alone and draw what
// the worker from before the slot draws. The doubles are those of
// publish_test.cpp. Build and run with publish_test.sh. Scalar code only.
#define PUBLISH_SIZE_TEST 1
#include "publish_test.cpp"

namespace {
int slot_cleans;
uint64_t digest(const uint8_t* p,size_t n){
    uint64_t h=1469598103934665603ull;
    for(size_t i=0;i<n;i++)h=(h^p[i])*1099511628211ull;
    return h;
}
uint8_t* image(int i){return static_cast<uint8_t*>(test::planes[i]);}
}
void test::cleaned(uintptr_t p,int){
    auto base=uintptr_t(planes[slot_fd]);
    if(p>=base && p<base+slot_bytes)++slot_cleans;
}

int main(int argc,char** argv){
    if(argc!=7){
        fprintf(stderr,"usage: test STREAM_720P.rgba MODE COUNT timed|clocked|split CACHE off|on\n");
        return 2;
    }
    const int mode=atoi(argv[2]),count=atoi(argv[3]),cache=atoi(argv[5]);
    const std::string entry=argv[4];
    const bool on=!strcmp(argv[6],"on");
    REQUIRE(count>=1 && count<=3 && (on || !strcmp(argv[6],"off")));
    REQUIRE(entry=="timed" || entry=="clocked" || entry=="split");
    const unsigned schedule=count==1?0x102u:count==2?0x020103u:0x03020104u;
#ifdef PUBLISH_BASE
    REQUIRE(!on);
#endif
    // The 1280x720 test stream, enlarged to this size by repeating pixels.
    constexpr int sw=1280,sh=720;
    constexpr size_t small=size_t(sw)*sh*4;
    std::vector<uint8_t> stream;
    {
        FILE* f=fopen(argv[1],"rb");REQUIRE(f);
        REQUIRE(!fseek(f,0,SEEK_END));
        long size=ftell(f);
        REQUIRE(size>=5*long(small) && size%long(small)==0 && !fseek(f,0,SEEK_SET));
        stream.resize(size);
        REQUIRE(fread(stream.data(),1,size,f)==size_t(size));
        fclose(f);
    }
    const int frames=int(stream.size()/small);
    for(int i=0;i<6;i++)test::planes[i]=tf_alloc(zr::bytes);
    test::planes[test::slot_fd]=memalign(128,test::slot_bytes);
    memset(test::planes[test::slot_fd],0xee,test::slot_bytes);

    remote_handle64 h=0;
    REQUIRE(!resident_open(nullptr,&h));
    int fds[6],lengths[6],shape[4];
    for(int i=0;i<6;i++){fds[i]=i;lengths[i]=zr::bytes;}
    REQUIRE(!resident_shape(h,shape,4) && shape[0]==zr::W && shape[1]==zr::H && shape[2]==zr::pitch);
    REQUIRE(zr::H==1080);
    REQUIRE(!resident_attach(h,fds,6,lengths,6,4,1));
    if(cache)REQUIRE(!resident_cache(h,cache));
#ifndef PUBLISH_BASE
    if(on){
        REQUIRE(resident_publish(h,test::slot_fd,test::slot_bytes,0x5a5a0001)==AEE_EBADPARM);
        REQUIRE(resident_publish(h,-1,0,0)==AEE_EBADPARM);
        REQUIRE(test::maps==6);
    }
#endif
    auto load=[&](int frame,int plane){
        const uint8_t* from=stream.data()+size_t(frame)*small;
        uint8_t* to=image(plane);
        for(int y=0;y<zr::H;y++){
            const uint8_t* row=from+size_t(y*sh/zr::H)*sw*4;
            for(int x=0;x<zr::W;x++)memcpy(to+(size_t(y)*zr::W+x)*4,row+size_t(x*sw/zr::W)*4,4);
        }
    };
    // One real pair: its first frame is already in plane slot%3.
    auto pair=[&](int chain,int slot,int second){
        load(second,(slot+1)%3);
        for(int k=0;k<count;k++)memset(image(3+k),0xa5,zr::bytes);
        int order[5]={slot%3,(slot+1)%3,3,4,5},ticks[11];
        int rc;
        if(entry=="timed")rc=resident_timed(h,slot,mode,schedule,order,count+2,ticks,11);
        else rc=resident_clocked(h,slot,mode,schedule,16666667u,entry=="split",order,count+2,ticks,11);
        REQUIRE(!rc);
        if(entry=="split"){
            int later[11];
            REQUIRE(!resident_remaining(h,later,11));
        }
        printf("pair %d.%d cut %d",chain,slot,ticks[10]);
        for(int k=0;k<count;k++)printf(" %016llx",(unsigned long long)digest(image(3+k),zr::bytes));
        printf("\n");
    };
    load(0,0);
    for(int i=0;i+1<frames;i++)pair(0,i,i+1);
    // The client starts a new source sequence at slot zero.
    load(0,0);
    pair(1,0,2);
    pair(1,1,3);
    // Nothing of the offered buffer was written or cleaned.
    const uint8_t* slot=image(test::slot_fd);
    REQUIRE(!slot_cleans && slot[0]==0xee && !memcmp(slot,slot+1,test::slot_bytes-1));
    REQUIRE(!resident_close(h));
    REQUIRE(!test::maps && !test::pools && !test::leases && !test::votes);
    if(on)fprintf(stderr,"arming refused and the buffer untouched\n");
    return 0;
}
