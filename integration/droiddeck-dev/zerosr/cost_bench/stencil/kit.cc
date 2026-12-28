// Standalone offscreen control. Link against the project's shell loader.
#define VK_NO_PROTOTYPES
#include <zlib.h>
#include <array>
#include <bit>
#include <map>
#include "zerofg/zerofg.h"
#include "trial/zerofg.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>
extern "C" int vk_loader_open(const char*,const char*,const char*);
extern "C" PFN_vkGetInstanceProcAddr vk_loader_gipa();
extern "C" void vk_loader_close();
#define MUST(expr) do { if(!(expr)){ std::fprintf(stderr,"failure %d: %s\n",__LINE__,#expr);std::exit(1); } } while (0)
#define OK(expr) do { VkResult r_=(expr); if(r_!=VK_SUCCESS){std::fprintf(stderr,"failure %d: %s = %d\n",__LINE__,#expr,int(r_));std::exit(1);} } while (0)
namespace {
constexpr uint32_t H=KIT_HEIGHT,W=H*16/9,PIX=W*H;
constexpr VkDeviceSize BYTES=PIX*4,DIAG=5*BYTES;
using Frame=std::vector<uint32_t>;

bool rc7,trace,compat,transfer,packed,turnip,sampling,captured;

uint32_t driver,family,fills,blits;
VkInstance instance;
VkDevice device;
VkQueue queue;
VkPhysicalDevice gpu;
VkPhysicalDeviceMemoryProperties memory;
VkCommandPool pool;
VkCommandBuffer cmd;
VkFence fence;
VkQueryPool timestamp;
double tick;
uint64_t tickmask;
zerofg::CreateInfo info;
VkBuffer cleanup,staging;
VkDeviceMemory host;
uint32_t* data;
VkBufferImageCopy region{};
struct Pic {zerofg::Image im;VkDeviceMemory mem;};
Pic images[5]{};

#define IFNS(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceProperties2) X(GetPhysicalDeviceFeatures2) X(CreateDevice) X(GetDeviceProcAddr) X(GetPhysicalDeviceMemoryProperties) X(DestroyInstance)
#define DFNS(X) X(GetDeviceQueue) X(CreateCommandPool) X(AllocateCommandBuffers) X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) X(CreateQueryPool) X(CmdResetQueryPool) X(CmdWriteTimestamp) X(GetQueryPoolResults) X(DestroyQueryPool) X(CreateFence) X(ResetFences) X(QueueSubmit) X(WaitForFences) X(DestroyFence) X(CreateBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(CreateImage) X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateImageView) X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdCopyBuffer) X(CmdPushConstants) X(CmdFillBuffer) X(CmdBlitImage) X(DestroyCommandPool) X(DestroyImageView) X(DestroyImage) X(DestroyBuffer) X(FreeMemory) X(DestroyDevice)
#define DECL(n) PFN_vk##n vk##n;
IFNS(DECL)
DFNS(DECL)
#undef DECL
void wall(VkCommandBuffer c) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask=b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&b,0,nullptr,0,nullptr);
}
VKAPI_ATTR void VKAPI_CALL fill(VkCommandBuffer c,VkBuffer b,VkDeviceSize offset,VkDeviceSize s,uint32_t value){
    ++fills;
    vkCmdFillBuffer(c,b,offset,s,value);
}
VKAPI_ATTR void VKAPI_CALL blit(VkCommandBuffer c,VkImage i,VkImageLayout a,VkImage out,VkImageLayout b,uint32_t n,const VkImageBlit* r,VkFilter f){
    ++blits;
    vkCmdBlitImage(c,i,a,out,b,n,r,f);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_fn(VkDevice d,const char* name){
    if(!std::strcmp(name,"vkCmdFillBuffer"))return PFN_vkVoidFunction(fill);
    if(!std::strcmp(name,"vkCmdBlitImage"))return PFN_vkVoidFunction(blit);
    return vkGetDeviceProcAddr(d,name);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL instance_fn(VkInstance i,const char* name){
    if(!std::strcmp(name,"vkGetDeviceProcAddr"))return PFN_vkVoidFunction(device_fn);
    return vk_loader_gipa()(i,name);
}
void open_gpu(char** profile){
    MUST(!vk_loader_open(profile?profile[0]:nullptr,profile?profile[1]:nullptr,profile?profile[2]:nullptr));
    auto resolve=vk_loader_gipa();
    auto create=PFN_vkCreateInstance(resolve(nullptr,"vkCreateInstance"));
    MUST(create);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion=VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo=&app;
    OK(create(&ii,nullptr,&instance));
#define LOAD_I(n) vk##n=PFN_vk##n(resolve(instance,"vk"#n)); MUST(vk##n);
    IFNS(LOAD_I)
#undef LOAD_I
    uint32_t count=1;
    MUST(vkEnumeratePhysicalDevices(instance,&count,&gpu)>=0 && count);
    VkPhysicalDeviceVulkan13Properties v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES};
    VkPhysicalDeviceSubgroupProperties sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES,&v13};
    VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,&sg};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&drv};
    vkGetPhysicalDeviceProperties2(gpu,&props);
    MUST(props.properties.apiVersion>=VK_API_VERSION_1_3);
    driver=drv.driverID;
    MUST(!turnip || driver==VK_DRIVER_ID_MESA_TURNIP);
#ifdef __ANDROID__
    MUST(turnip || driver==VK_DRIVER_ID_QUALCOMM_PROPRIETARY);
#endif
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,families.data());
    while(family<count && !(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT))++family;
    MUST(family<count);
    auto bits=families[family].timestampValidBits;
    tickmask=bits==64?~uint64_t(0):(uint64_t(1)<<bits)-1;
    tick=props.properties.limits.timestampPeriod*1e-6;
    VkPhysicalDeviceVulkan13Features caps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&caps};
    vkGetPhysicalDeviceFeatures2(gpu,&features);
    MUST(caps.synchronization2 && features.features.shaderStorageImageExtendedFormats);
    float priority=1.f;
    VkDeviceQueueCreateInfo qs{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qs.queueFamilyIndex=family;qs.queueCount=1;qs.pQueuePriorities=&priority;
    VkPhysicalDeviceVulkan13Features enable{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    enable.synchronization2=VK_TRUE;enable.maintenance4=caps.maintenance4;
    VkPhysicalDeviceFeatures f{};
    f.shaderStorageImageExtendedFormats=VK_TRUE;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&enable};
    ci.pQueueCreateInfos=&qs;ci.queueCreateInfoCount=1;ci.pEnabledFeatures=&f;
    OK(vkCreateDevice(gpu,&ci,nullptr,&device));
#define LOAD_D(n) vk##n=PFN_vk##n(vkGetDeviceProcAddr(device,"vk"#n)); MUST(vk##n);
    DFNS(LOAD_D)
#undef LOAD_D
    vkGetDeviceQueue(device,family,0,&queue);
    vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
    info.vulkan={instance,gpu,device,instance_fn};
    info.mode=rc7?zerofg::Mode::kZero:zerofg::Mode::kReallyZero;
    info.frame_context_count=5;
    if(compat)info.backend=zerofg::Backend::kCompat;
    auto& a=info.capabilities;
    a.effective_api_version=app.apiVersion;
    a.synchronization2_enabled=a.shader_storage_image_extended_formats_enabled=true;
    a.subgroup_size=sg.subgroupSize;
    a.subgroup_supported_stages=sg.supportedStages;
    a.subgroup_supported_operations=sg.supportedOperations;
    a.subgroup_min_size=v13.minSubgroupSize;
    a.subgroup_max_size=v13.maxSubgroupSize;
    std::fprintf(stderr,"driver=%u version=%u subgroup=%u range=%u-%u bits=%u trace=%d\n",driver,props.properties.driverVersion,sg.subgroupSize,v13.minSubgroupSize,v13.maxSubgroupSize,bits,trace);
}
void begin(){
    OK(vkResetCommandPool(device,pool,0));
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    b.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    OK(vkBeginCommandBuffer(cmd,&b));
}
template<class Engine=zerofg::Interpolator> void submit(Engine* fg=nullptr){
    OK(vkEndCommandBuffer(cmd));
    OK(vkResetFences(device,1,&fence));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&cmd;
    VkResult status=vkQueueSubmit(queue,1,&si,fence);
    if(fg && !rc7)fg->EndReallyZeroBatch(status==VK_SUCCESS);
    OK(status);
#ifdef __ANDROID__
    constexpr uint64_t timeout_ns=3000000000ULL;
#else
    constexpr uint64_t timeout_ns=30000000000ULL;
#endif
    OK(vkWaitForFences(device,1,&fence,VK_TRUE,timeout_ns));
}
VkDeviceMemory allocate(const VkMemoryRequirements& r,VkMemoryPropertyFlags flags){
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    a.allocationSize=r.size;
    while(a.memoryTypeIndex<memory.memoryTypeCount && (!(r.memoryTypeBits&(1u<<a.memoryTypeIndex)) || (memory.memoryTypes[a.memoryTypeIndex].propertyFlags&flags)!=flags))++a.memoryTypeIndex;
    MUST(a.memoryTypeIndex<memory.memoryTypeCount);
    VkDeviceMemory result;
    OK(vkAllocateMemory(device,&a,nullptr,&result));
    return result;
}
void setup(){
    VkCommandPoolCreateInfo p{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    p.queueFamilyIndex=family;
    OK(vkCreateCommandPool(device,&p,nullptr,&pool));
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool=pool;alloc.commandBufferCount=1;
    OK(vkAllocateCommandBuffers(device,&alloc,&cmd));
    VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    OK(vkCreateFence(device,&f,nullptr,&fence));
    if(tickmask){
        VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        q.queryCount=2;q.queryType=VK_QUERY_TYPE_TIMESTAMP;
        OK(vkCreateQueryPool(device,&q,nullptr,&timestamp));
    }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=DIAG+128;bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    OK(vkCreateBuffer(device,&bi,nullptr,&staging));
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(device,staging,&r);
    host=allocate(r,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    OK(vkBindBufferMemory(device,staging,host,0));
    void* ptr;
    OK(vkMapMemory(device,host,0,VK_WHOLE_SIZE,0,&ptr));data=static_cast<uint32_t*>(ptr);
    begin();
    for(int i=0;i<5;i++){
        auto& image=images[i];
        auto& a=image.im;
        a.width=W;a.height=H;a.layout=VK_IMAGE_LAYOUT_GENERAL;
        a.format=packed && i>=2?VK_FORMAT_A2B10G10R10_UNORM_PACK32:VK_FORMAT_R8G8B8A8_UNORM;
        a.creation_facts_known=true;
        a.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if(i<2 || transfer)a.usage|=VK_IMAGE_USAGE_SAMPLED_BIT;
        else a.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        VkImageCreateInfo create{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        create.imageType=VK_IMAGE_TYPE_2D;create.format=a.format;
        create.extent={W,H,1};create.mipLevels=create.arrayLayers=1;create.samples=VK_SAMPLE_COUNT_1_BIT;
        create.usage=a.usage;
        OK(vkCreateImage(device,&create,nullptr,&a.image));
        vkGetImageMemoryRequirements(device,a.image,&r);
        image.mem=allocate(r,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        OK(vkBindImageMemory(device,a.image,image.mem,0));
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image=a.image;v.viewType=VK_IMAGE_VIEW_TYPE_2D;v.format=a.format;
        v.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        OK(vkCreateImageView(device,&v,nullptr,&a.view));
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image=a.image;b.newLayout=a.layout;b.dstAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.subresourceRange=v.subresourceRange;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
    }
    submit();
    region.imageExtent={W,H,1};
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
}
void teardown(){
    vkDestroyCommandPool(device,pool,nullptr);
    for(auto& p:images){
        vkDestroyImageView(device,p.im.view,nullptr);
        vkDestroyImage(device,p.im.image,nullptr);
        vkFreeMemory(device,p.mem,nullptr);
    }
    vkUnmapMemory(device,host);
    vkDestroyBuffer(device,staging,nullptr);
    vkFreeMemory(device,host,nullptr);
    if(timestamp)vkDestroyQueryPool(device,timestamp,nullptr);
    vkDestroyFence(device,fence,nullptr);vkDestroyDevice(device,nullptr);vkDestroyInstance(instance,nullptr);
    vk_loader_close();
}

void upload(const Frame& a,const Frame& b,uint64_t sequence){
    begin();
    std::memcpy(data,a.data(),BYTES);
    std::memcpy(data+PIX,b.data(),BYTES);
    std::memset(data+2*PIX,0,3*BYTES+128);
    wall(cmd);
    for(int i=0;i<2;++i){
        images[i].im.sequence=sequence+i;
        region.bufferOffset=i*BYTES;
        vkCmdCopyBufferToImage(cmd,staging,images[i].im.image,images[i].im.layout,1,&region);
    }
    wall(cmd);
    submit();
}
struct Output {
    std::vector<Frame> frames;
    uint32_t fills=0,blits=0,cut=2,support=0,matched=0,ambiguous=0;
    double ms=-1.0;
};
Output run(zerofg::Interpolator* fg,int factor,bool abort,bool declared,bool nearest){
    Output result;
    begin();
    if(!rc7){

        (void)declared;(void)nearest;
        fg->BeginReallyZeroBatch();

    }
    if(timestamp)vkCmdResetQueryPool(cmd,timestamp,0,2);
    wall(cmd);
    if(timestamp)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,0);
    captured=false;
    sampling=trace && !abort;
    fills=blits=0;
    for(int i=0;i<factor-1;++i){
        MUST(fg->Interpolate(cmd,i,images[0].im,images[1].im,float(i+1)/factor,images[i+2].im)==zerofg::Status::kSuccess);
    }
    result.fills=fills;result.blits=blits;
    if(!rc7)MUST(blits==uint32_t(transfer?factor-1:0));
    if(abort){
        OK(vkEndCommandBuffer(cmd));
        OK(vkResetCommandPool(device,pool,0));
        fg->EndReallyZeroBatch(false);
        return result;
    }
    if(timestamp)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,1);
    wall(cmd);
    for(int i=0;i<factor-1;++i){
        region.bufferOffset=(2+i)*BYTES;
        vkCmdCopyImageToBuffer(cmd,images[2+i].im.image,images[2+i].im.layout,staging,1,&region);
    }

    wall(cmd);
    submit(fg);
    if(timestamp){
        uint64_t counts[2];
        OK(vkGetQueryPoolResults(device,timestamp,0,2,sizeof counts,counts,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
        result.ms=double((counts[1]-counts[0])&tickmask)*tick;
    }
    for(int i=0;i<factor-1;++i)result.frames.emplace_back(data+(i+2)*PIX,data+(i+3)*PIX);

    return result;
}
Output run(trial::Interpolator* fg,int factor,bool abort,bool declared,bool nearest){
    Output result;
    begin();
    if(!rc7){

        (void)declared;(void)nearest;
        fg->BeginReallyZeroBatch();

    }
    if(timestamp)vkCmdResetQueryPool(cmd,timestamp,0,2);
    wall(cmd);
    if(timestamp)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,0);
    captured=false;
    sampling=trace && !abort;
    fills=blits=0;
    for(int i=0;i<factor-1;++i){
        MUST(fg->Interpolate(cmd,i,std::bit_cast<trial::Image>(images[0].im),std::bit_cast<trial::Image>(images[1].im),float(i+1)/factor,std::bit_cast<trial::Image>(images[i+2].im))==trial::Status::kSuccess);
    }
    result.fills=fills;result.blits=blits;
    if(!rc7)MUST(blits==uint32_t(transfer?factor-1:0));
    if(abort){
        OK(vkEndCommandBuffer(cmd));
        OK(vkResetCommandPool(device,pool,0));
        fg->EndReallyZeroBatch(false);
        return result;
    }
    if(timestamp)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,1);
    wall(cmd);
    for(int i=0;i<factor-1;++i){
        region.bufferOffset=(2+i)*BYTES;
        vkCmdCopyImageToBuffer(cmd,images[2+i].im.image,images[2+i].im.layout,staging,1,&region);
    }

    wall(cmd);
    submit(fg);
    if(timestamp){
        uint64_t counts[2];
        OK(vkGetQueryPoolResults(device,timestamp,0,2,sizeof counts,counts,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
        result.ms=double((counts[1]-counts[0])&tickmask)*tick;
    }
    for(int i=0;i<factor-1;++i)result.frames.emplace_back(data+(i+2)*PIX,data+(i+3)*PIX);

    return result;
}
#include "scenes.h"
#include "compare.h"
}
#include "main.h"
