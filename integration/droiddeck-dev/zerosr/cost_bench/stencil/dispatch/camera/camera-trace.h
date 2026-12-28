// Software replay only. Keep the cost readback out of timing builds.
constexpr uint32_t shifts = 25u * 25u;
constexpr uint32_t flags = ((W + 15u) / 16u) * ((H + 15u) / 16u);
using Votes=std::array<uint32_t, shifts + 1u>;
std::array<VkBuffer, count> camera_buffers{};
bool camera_full;
VKAPI_ATTR VkResult VKAPI_CALL camera_create(VkDevice d,const VkBufferCreateInfo* info,
                                            const VkAllocationCallbacks* alloc,VkBuffer* out){
    auto ci=*info;
    const bool scratch=ci.usage&VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if(scratch)ci.usage|=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    const auto result=vkCreateBuffer(d,&ci,alloc,out);
    if(scratch && result==VK_SUCCESS){
        MUST(unsigned(arm)<unsigned(count));
        camera_buffers[arm]=*out;
    }
    return result;
}
VKAPI_ATTR void VKAPI_CALL camera_push(VkCommandBuffer c,VkPipelineLayout layout,VkShaderStageFlags stages,
                                       uint32_t offset,uint32_t size,const void* contents){
    uint32_t p[16]{};
    if(offset==0 && size==sizeof p)std::memcpy(p,contents,sizeof p);
    // Just before the cut decision. Its first dispatch has consumed
    // the costs. The tile list has yet to overwrite the same words.
    if(sampling && p[2]==1 && p[4]==300 && p[6]==400 && p[8]==400){
        MUST(!captured && camera_buffers[arm] && staging);
        captured=true;
        camera_full=p[3]!=0;
        MUST(!camera_full || (p[3]==flags && flags>=shifts));
        VkBufferCopy copies[2]={{5*4,DIAG,4},{(16+flags)*4,DIAG+4,shifts*4}};
        wall(c);
        vkCmdCopyBuffer(c,camera_buffers[arm],staging,camera_full?2:1,copies);
        wall(c);
    }
    vkCmdPushConstants(c,layout,stages,offset,size,contents);
}
void camera_check(int id,int round,const Votes& votes,bool full){
    int w=W,h=H;
    while(std::min(w,h)>24){
        w=(w+1)/2;
        h=(h+1)/2;
    }
    unsigned zero=0;
    if(full){
        MUST(votes[0]==*std::max_element(votes.begin()+1,votes.end()));
        for(int i=0;i<int(shifts);++i){
            const int dx=i%25-12,dy=i/25-12;
            const auto value=votes[i+1];
            MUST(!value || ((~value&1023u)==unsigned(i)));
            if(2*std::max(0,w-std::abs(dx))*std::max(0,h-std::abs(dy))<w*h){
                MUST(!value);
                ++zero;
            }
        }
    }
    auto crc=crc32(0,reinterpret_cast<const unsigned char*>(votes.data()),sizeof votes);
    std::fprintf(stderr,"camera %d %d %u %u %u %lu\n",id,round,unsigned(full),votes[0],zero,crc);
}
