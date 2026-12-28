// CPU-only observation of the original production detector. The first copy
// runs before the decision clears its accumulators. The second records the
// decision and history, before the final pass can reuse the tile space.
VkBuffer decision_buffer;
bool decided, fresh;
uint32_t history_slot;
VKAPI_ATTR VkResult VKAPI_CALL observe_buffer(VkDevice d,const VkBufferCreateInfo* request,
                                              const VkAllocationCallbacks* alloc,VkBuffer* out){
    auto ci=*request;
    const bool selected=bool(ci.usage & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    if(selected)ci.usage|=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    auto result=vkCreateBuffer(d,&ci,alloc,out);
    if(selected && result==VK_SUCCESS)decision_buffer=*out;
    return result;
}
VKAPI_ATTR void VKAPI_CALL observe_decision(VkCommandBuffer c,VkPipelineLayout layout,
        VkShaderStageFlags stages,uint32_t offset,uint32_t size,const void* contents){
    uint32_t p[16]{};
    if(offset==0 && size==sizeof p)std::memcpy(p,contents,sizeof p);
    if(p[2]==1 && p[4]==300 && p[6]==400 && p[8]==400){
        MUST(!captured && decision_buffer && staging && p[11]<=1);
        MUST(p[9]==((W+15)/16)*((H+15)/16)*2 && !p[7]);
        captured=true;
        decided=false;
        fresh=p[11]!=0;
        history_slot=16+p[9];
        VkBufferCopy slices[]={{0,DIAG,27*4},{history_slot*4,DIAG+27*4,4}};
        wall(c);
        vkCmdCopyBuffer(c,decision_buffer,staging,fresh?1:2,slices);
        wall(c);
    }else if(captured && !decided && p[0]==W && p[1]==H && p[2]==1){
        VkBufferCopy slices[]={{14*4,DIAG+28*4,4},{history_slot*4,DIAG+29*4,4}};
        wall(c);
        vkCmdCopyBuffer(c,decision_buffer,staging,2,slices);
        wall(c);
        decided=true;
    }
    vkCmdPushConstants(c,layout,stages,offset,size,contents);
}
void record_decision(){
    MUST(captured && decided);
    auto* q=data+5*PIX;
    std::fprintf(stderr,"decision=");
    for(unsigned i=0;i<30;++i)std::fprintf(stderr,"%u,",i==27 && fresh?0:q[i]);
    std::fprintf(stderr,"%d\n",int(fresh));
}
