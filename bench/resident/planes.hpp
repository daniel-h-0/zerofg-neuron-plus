// Private, linear, one-layer RGBA8 buffers for producer/consumer replay.
// Only the owning process can register buffers with this FastRPC handle.
#pragma once
#include "../dma_handle.hpp"
#include "adaptive/modes.h"
#ifndef RESIDENT_HOST_ONLY
#include "engine.h"
#include "remote.h"
#include "resident.h"
#endif
#include <array>
#include <cerrno>
#include <cstdio>
#include <linux/dma-buf.h>
#include <string>
#include <memory>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace zr {
#ifdef RESIDENT_HOST_ONLY
// An opaque context token on the host. Only the owner has FastRPC.
using remote_handle64=uint64_t;
#endif
inline void require_ok(int rc,const char* what) {
    if(rc) throw std::runtime_error(std::string(what)+" rc="+std::to_string(rc));
}

// The DSP binary and the owner are specialized. One portable client
// archive can connect to either size and validates the actual handles.
struct Geometry {
    int width{},height{};
    static constexpr bool supported(uint32_t w,uint32_t h){
        return (w==1280 && h==720) || (w==1920 && h==1080);
    }
    constexpr bool supported()const{return supported(width,height);}
    constexpr int stride()const{return 4*width;}
    constexpr int length()const{return stride()*height;}
};

struct Plane {
    AHardwareBuffer* buffer{};
    int fd=-1,size=0;
    void* ptr=MAP_FAILED;
#ifndef RESIDENT_HOST_ONLY
    bool mapped=false;
#endif
    Plane()=default;
    Plane(const Plane&)=delete;
    Plane& operator=(const Plane&)=delete;
    ~Plane(){close();}

    int close(){
        int rc=0;
#ifndef RESIDENT_HOST_ONLY
        if(mapped)rc=fastrpc_munmap(3,fd,ptr,size);
        mapped=false;
#endif
        if(ptr!=MAP_FAILED)rc|=munmap(ptr,size);
        ptr=MAP_FAILED;
        if(fd!=-1)rc|=::close(fd);
        fd=-1;
        if(buffer)AHardwareBuffer_release(buffer);
        buffer=nullptr;
        return rc;
    }
#ifndef RESIDENT_HOST_ONLY
    void transfer(uint8_t* image,bool write){
        // Used only for qualification or readback, never while timing.
        void* access=nullptr;
        auto flags=write?AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY:AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
        require_ok(AHardwareBuffer_lock(buffer,flags,-1,nullptr,&access),"lock plane");
        if(access){
            if(write)memcpy(access,image,bytes);
            else memcpy(image,access,bytes);
        }
        require_ok(AHardwareBuffer_unlock(buffer,nullptr),"unlock plane");
        if(!access)throw std::runtime_error("null AHB lock");
    }
    void sync(uint64_t how){
        dma_buf_sync val{how};
        int rc;
        do rc=ioctl(fd,DMA_BUF_IOCTL_SYNC,&val);while(rc<0 && errno==EINTR);
        require_ok(rc,"plane coherence");
    }
    void allocate(uint8_t* pattern){
        // Match the linear frame pool's Android usage. Check the actual
        // plane layout before the accelerator is allowed to touch it.
        AHardwareBuffer_Desc d{};
        d.width=W;d.height=H;d.layers=1;
        d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        d.usage=AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_CPU_READ_RARELY |
                AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY;
        require_ok(AHardwareBuffer_allocate(&d,&buffer),"allocate plane");
        AHardwareBuffer_Desc got{};
        AHardwareBuffer_describe(buffer,&got);
        if(got.width!=W || got.height!=H || got.layers!=1 || got.format!=d.format || got.stride!=W)
            throw std::runtime_error("requires tight RGBA plane");
        fd=allocationFd(buffer,bytes,bytes+pitch*128);
        struct stat st{};
        if(fstat(fd,&st) || st.st_size<bytes || st.st_size>bytes+pitch*128)
            throw std::runtime_error("plane size");
        size=int(st.st_size);
        ptr=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        if(ptr==MAP_FAILED)throw std::runtime_error("plane mmap");
        transfer(pattern,true);
        sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ);
        bool linear=!memcmp(ptr,pattern,bytes);
        sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ);
        if(!linear)throw std::runtime_error("plane padding, compression or offset");
        fprintf(stderr,"plane %dx%d stride=%u size=%d linear=1\n",W,H,got.stride,size);
    }
    void map(){
        require_ok(fastrpc_mmap(3,fd,ptr,0,size,FASTRPC_MAP_FD),"plane registration");
        mapped=true;
    }
#endif
};

// Three input slots and two distinct sets of generated images exercise
// rotation beyond a two-buffer ping pong. Synchronous ownership in this
// harness stands in for waiting on the actual presentation release fence.
struct Planes {
    static constexpr int sources=3,total=sources+2*outputs;
    Plane buffers[total];
#ifdef RESIDENT_HOST_ONLY
    const Geometry geometry;
    explicit Planes(Geometry dims):geometry(dims){}
#else
    const Geometry geometry{W,H};
#endif
#ifndef RESIDENT_HOST_ONLY
    void bind(remote_handle64 h,int workers,int corner){
        int fds[total],sizes[total];
        std::unique_ptr<uint8_t[]> pattern(new uint8_t[bytes]);
        unsigned seed=1;
        struct stat st[total];
        for(int i=0;i<total;i++){
            for(int j=0;j<bytes;j++){
                seed=seed*1664525u+1013904223u;
                pattern[j]=uint8_t(seed>>24);
            }
            auto& p=buffers[i];
            p.allocate(pattern.get());
            fds[i]=p.fd;
            sizes[i]=p.size;
            require_ok(fstat(p.fd,st+i),"fstat plane");
            for(int k=0;k<i;k++)
                if(st[i].st_dev==st[k].st_dev && st[i].st_ino==st[k].st_ino)
                    throw std::runtime_error("aliased slots");
            p.map();
        }
        require_ok(resident_attach(h,fds,total,sizes,total,workers,corner),"attach");
    }
#endif
    int close(){
        int rc=0;
        for(auto& p:buffers)rc|=p.close();
        return rc;
    }
    using Order=std::array<int,2+outputs>;
    static Order order(int slot){
        int start=sources+(slot%2)*outputs;
        // Vary physical output order independently of timestamp.
        return {slot%sources,(slot+1)%sources,start+(slot%3),
                start+((slot%3+1)%3),start+((slot%3+2)%3)};
    }
};
} // namespace zr
