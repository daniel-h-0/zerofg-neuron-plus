// Only the provider sees the simulated driver on software Vulkan.
bool is_turnip(){
#ifdef __ANDROID__
    return driver==VK_DRIVER_ID_MESA_TURNIP;
#else
    return std::getenv("CACHE_TEST_TURNIP")!=nullptr;
#endif
}

VKAPI_ATTR void VKAPI_CALL cache_props(VkPhysicalDevice d,VkPhysicalDeviceProperties* p){
    properties(d,p);
#ifndef __ANDROID__
    if(is_turnip()){
        p->driverVersion=109457507u;
        std::strcpy(p->deviceName,"Turnip Adreno (TM) 740");
    }
#endif
}

VKAPI_ATTR void VKAPI_CALL cache_driver(VkPhysicalDevice d,VkPhysicalDeviceProperties2* p){
    lookup(d,p);
#ifndef __ANDROID__
    if(is_turnip())static_cast<VkPhysicalDeviceDriverProperties*>(p->pNext)->driverID=VK_DRIVER_ID_MESA_TURNIP;
#endif
}

struct File{
    long bytes;
    uint64_t fingerprint;
    bool operator==(const File& b)const{
        return bytes==b.bytes && fingerprint==b.fingerprint;
    }
};

File inspect(bool turnip_file){
    const char* path=turnip_file?"cache/" JSR_TURNIP_FOLDER "/" JSR_PIPELINE_FILE:
                                 "cache/" JSR_SYSTEM_FOLDER "/" JSR_PIPELINE_FILE;
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(fd<0){
        MUST(errno==ENOENT);
        return {};
    }
    struct stat st{};
    MUST(!fstat(fd,&st) && S_ISREG(st.st_mode) && !(st.st_mode&0077));
    MUST(st.st_size>0 && st.st_size<=JSR_PIPELINE_MAX+long(sizeof(jsr_pipeline_blob)));
    std::vector<unsigned char> blob(size_t(st.st_size));
    MUST(jsr_pipeline_io(fd,blob.data(),blob.size(),0) && !close(fd));
    return {long(blob.size()),jsr_pipeline_fingerprint(blob.data(),blob.size())};
}

void verify_files(int mode,const File& original,const File& peer,uint64_t ns){
    const File saved=inspect(is_turnip());
    MUST(saved.bytes>0 && (mode || saved==original));
    MUST(inspect(!is_turnip())==peer);
    MUST(access("cache/" JSR_PIPELINE_FILE,F_OK) && errno==ENOENT);
    std::fprintf(stderr,"saved=%ld ns=%llu prior=%llu digest=%llu peer=%ld peer_digest=%llu turnip=%d\n",
        saved.bytes,(unsigned long long)ns,(unsigned long long)original.fingerprint,
        (unsigned long long)saved.fingerprint,peer.bytes,(unsigned long long)peer.fingerprint,int(is_turnip()));
}
