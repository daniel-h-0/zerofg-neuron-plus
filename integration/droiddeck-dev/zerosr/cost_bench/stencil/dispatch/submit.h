uint32_t updates,writes;
PFN_vkUpdateDescriptorSets underlying_updates;
VKAPI_ATTR void VKAPI_CALL observe_updates(VkDevice d, uint32_t n, const VkWriteDescriptorSet *r, uint32_t m, const VkCopyDescriptorSet *c) {
    ++updates;
    writes+=n;
    underlying_updates(d,n,r,m,c);
}
uint64_t clocks(){
    timespec t{};
    MUST(!clock_gettime(CLOCK_MONOTONIC,&t));
    return uint64_t(t.tv_sec)*1000000000u+t.tv_nsec;
}
