// Observe the actual module bytes without changing any shader. On CPU only,
// simulate one device ID when the dispatch selector asks for driver identity.
VKAPI_ATTR VkResult VKAPI_CALL observed(VkDevice d,const VkShaderModuleCreateInfo* req,
                                         const VkAllocationCallbacks* alloc,VkShaderModule* out){
    auto create=PFN_vkCreateShaderModule(vkGetDeviceProcAddr(d,"vkCreateShaderModule"));
    MUST(create && req && req->pCode && req->codeSize<=UINT32_MAX);
    const auto value=crc32(0,reinterpret_cast<const Bytef*>(req->pCode),unsigned(req->codeSize));
    std::fprintf(stderr,"module=%zu/%08x\n",req->codeSize,unsigned(value));
    return create(d,req,alloc,out);
}
#ifndef __ANDROID__
VKAPI_ATTR void VKAPI_CALL simulated(VkPhysicalDevice d,VkPhysicalDeviceProperties2* props){
    vkGetPhysicalDeviceProperties2(d,props);
    auto* p=static_cast<VkPhysicalDeviceDriverProperties*>(props->pNext);
    if(p && p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES && !p->pNext){
        p->driverID=VK_DRIVER_ID_MESA_TURNIP;
        props->properties.driverVersion=109457507u;
        std::strcpy(props->properties.deviceName,"Turnip Adreno (TM) 740");
    }
}
#endif
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point before){
    return std::chrono::duration<double,std::milli>(Clock::now()-before).count();
}
