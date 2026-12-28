// Host-only failure injection for the production selector. Only the
// requested camera module can be refused, by word count and CRC.
VkShaderModule pending;
bool refused;
VKAPI_ATTR VkResult VKAPI_CALL reject_shader(VkDevice d,const VkShaderModuleCreateInfo* req,
                                               const VkAllocationCallbacks* alloc,VkShaderModule* out){
    char key[64];
    const auto crc=crc32(0,reinterpret_cast<const Bytef*>(req->pCode),unsigned(req->codeSize));
    std::snprintf(key,sizeof(key),"%zu/%08x",req->codeSize,unsigned(crc));
    const char* mask=std::getenv("TURN_FAIL");
    const bool deny=mask && !std::strcmp(mask,key);
    if(deny && !std::getenv("TURN_PIPELINE")){
        MUST(!refused);
        refused=true;
        *out=VK_NULL_HANDLE;
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    auto status=observed(d,req,alloc,out);
    if(deny && status==VK_SUCCESS)pending=*out;
    return status;
}
VKAPI_ATTR VkResult VKAPI_CALL reject_pipeline(VkDevice d,VkPipelineCache cache,uint32_t n,
                                               const VkComputePipelineCreateInfo* req,
                                               const VkAllocationCallbacks* alloc,VkPipeline* out){
    auto create=PFN_vkCreateComputePipelines(vkGetDeviceProcAddr(d,"vkCreateComputePipelines"));
    MUST(create && req);
    for(unsigned i=0;i<n;++i)if(pending && req[i].stage.module==pending){
        MUST(!refused && n==1);
        refused=true;
        pending=VK_NULL_HANDLE;
        *out=VK_NULL_HANDLE;
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    return create(d,cache,n,req,alloc,out);
}
