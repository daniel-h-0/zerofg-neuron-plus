// The cache API and file format are the compositor's. Each process owns
// a new private directory and destroys every renderer before its cache.
struct Timings {
    uint64_t elapsed=0, pipeline=0;
    uint32_t built=0, cached=0;
};
Timings state;
PFN_vkCreateComputePipelines next_create;
VKAPI_ATTR VkResult VKAPI_CALL track_create(
    VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo* src,
    const VkAllocationCallbacks* alloc, VkPipeline* dst){
    state.built+=n;
    if(cache)state.cached+=n;
    const auto start=clocks();
    auto result=next_create(dev,cache,n,src,alloc,dst);
    state.pipeline+=clocks()-start;
    return result;
}
jsr_pipeline_store store{};
VkPhysicalDeviceProperties hw{};
const char* path;
VkPipelineCache provide(VkDevice dev){
    return jsr_pipeline_begin(&store,path,dev,vkGetDeviceProcAddr,&hw);
}
template<class F> Timings measure(F action){
    state={};
    auto start=clocks();
    action();
    state.elapsed=clocks()-start;
    return state;
}
