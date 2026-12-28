struct Module{const uint32_t* code;size_t bytes;};
#include "variants.h"
int arm;
uint32_t stages[count]{};
VKAPI_ATTR VkResult VKAPI_CALL create_shader(VkDevice d,const VkShaderModuleCreateInfo* orig,
                                              const VkAllocationCallbacks* alloc,VkShaderModule* output) {
    auto create=PFN_vkCreateShaderModule(vkGetDeviceProcAddr(d,"vkCreateShaderModule"));
    MUST(create && unsigned(arm)<unsigned(count));
    VkShaderModuleCreateInfo req=*orig;
    for(int k=0;k<nstages;++k) {
        const auto& key=variants[0][k];
        if(req.codeSize==key.bytes && !std::memcmp(req.pCode,key.code,key.bytes)) {
            const auto& trial=variants[arm][k];
            stages[arm]|=1U<<k;
            req.codeSize=trial.bytes;
            req.pCode=trial.code;
            break;
        }
    }
    return create(d,&req,alloc,output);
}
