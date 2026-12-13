// A private native window from AImageReader. No physical surface, app window,
// overlay or SurfaceFlinger transaction. The reader owns each acquired image.
#pragma once
#include "../producer.hpp"
#include <android/native_window.h>
#include <media/NdkImageReader.h>
#include <cstdio>
#include <memory>
#include <vector>

namespace zr::present::surface {
inline void media(media_status_t s,const char* what){
    if(s!=AMEDIA_OK)throw std::runtime_error(std::string(what)+" media="+std::to_string(s));
}
struct Sample {
    static constexpr int sx=32,sy=32;
    std::array<uint8_t,nx*ny*3> rgb{};
    void take(const uint8_t* ptr,int stride){
        int i=0;
        for(int y=0;y<H;y+=sy)for(int x=0;x<W;x+=sx){
            // Visit every motion cell at a different interior offset.
            const int a=std::min(W-1,x+3+((x/32+7*y/32)*13)%27);
            const int b=std::min(H-1,y+1+((y/32+3*x/32)*7)%29);
            for(int c=0;c<3;c++)rgb[i++]=ptr[b*stride+4*a+c];
        }
    }
};
struct Arrival {
    uint64_t ns{};
    int64_t timestamp{};
    uint32_t token{};
    Sample sample{};
};
struct Window {
    Gpu& gpu;
    AImageReader* reader{};
    ANativeWindow* window{};
    VkSurfaceKHR surface{};
    std::vector<Arrival> received;
    std::atomic<bool> stop{false};
    std::thread consumer;
    PFN_vkDestroySurfaceKHR destroy{};
    int error{};
    explicit Window(Gpu& g):gpu(g){}
    void open(){
        media(AImageReader_newWithUsage(W,H,AIMAGE_FORMAT_RGBA_8888,
             AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,6,&reader),"reader");
        media(AImageReader_getWindow(reader,&window),"get window");
        auto create=reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
            gpu.vkGetInstanceProcAddr(gpu.instance,"vkCreateAndroidSurfaceKHR"));
        destroy=reinterpret_cast<PFN_vkDestroySurfaceKHR>(
            gpu.vkGetInstanceProcAddr(gpu.instance,"vkDestroySurfaceKHR"));
        check(create && destroy,"Android surface functions");
        VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        info.window=window;
        VK(create(gpu.instance,&info,nullptr,&surface));
        received.reserve(4096);
        consumer=std::thread([this]{
            // Once egress has stopped, consume any final queued images before
            // joining. A failed reader must also be able to terminate.
            while(!stop || !error){
                try{
                    AImage* im=nullptr;
                    auto rc=AImageReader_acquireNextImage(reader,&im);
                    if(rc==AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE){
                        if(stop)break;
                        std::this_thread::sleep_for(std::chrono::microseconds(250));continue;
                    }
                    media(rc,"private image acquire");
                    std::unique_ptr<AImage,decltype(&AImage_delete)> release(im,AImage_delete);
                    if(error)continue; // Keep draining until egress retires.
                    const auto t=now();
                    int length=0,w=0,h=0,row=0,pixel=0,format=0;
                    uint8_t* ptr=nullptr;
                    media(AImage_getWidth(im,&w),"width");
                    media(AImage_getHeight(im,&h),"height");
                    media(AImage_getFormat(im,&format),"format");
                    media(AImage_getPlaneRowStride(im,0,&row),"row");
                    media(AImage_getPlanePixelStride(im,0,&pixel),"pixel stride");
                    media(AImage_getPlaneData(im,0,&ptr,&length),"pixels");
                    check(w==W && h==H && pixel==4 && format==AIMAGE_FORMAT_RGBA_8888 &&
                          ptr && row>=pitch && int64_t(row)*(H-1)+pitch<=length,"output geometry");
                    auto& a=received.emplace_back();
                    a.ns=t;
                    media(AImage_getTimestamp(im,&a.timestamp),"timestamp");
                    a.token=ptr[0]|(uint32_t(ptr[1])<<8)|(uint32_t(ptr[2])<<16);
                    a.sample.take(ptr,row);
                }catch(const std::exception& ex){
                    if(!error)fprintf(stderr,"reader exception %s\n",ex.what());
                    error=1;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
        });
    }
    void drain(){
        stop=true;
        if(consumer.joinable())consumer.join();
    }
    ~Window(){
        drain();
        if(surface)destroy(gpu.instance,surface,nullptr);
        if(reader)AImageReader_delete(reader);
    }
};
} // namespace zr::present::surface
