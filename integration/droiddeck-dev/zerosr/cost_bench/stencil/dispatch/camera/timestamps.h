// Private replay only. These hooks sit at the engine's profiler call sites.
constexpr uint32_t max_queries = 192;
struct Mark {
    uint32_t phase, stage, x, y, z;
};
Mark marks[max_queries];
uint32_t written, phase_index;
bool collecting;
int scope_id, scope_round;

void write_stage(VkCommandBuffer c,uint32_t stage,uint32_t x,uint32_t y,uint32_t z){
    if(!collecting)return;
    MUST(c==cmd && stage<15 && written+2<max_queries && phase_index>0);
    ++written;
    marks[written]={phase_index,stage,x,y,z};
    vkCmdWriteTimestamp(c,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamp,written);
}

void observations(uint64_t* values){
    MUST(written>0 && collecting && arm>=2);
    const uint64_t all=(values[written+1]-values[0])&tickmask;
    std::fprintf(stderr,"span %d %d %s %.17g %llu",scope_id,scope_round,labels[arm],tick,
                 static_cast<unsigned long long>(all));
    uint64_t total=0;
    for(uint32_t j=1;j<=written;++j){
        const auto& s=marks[j];
        const uint64_t ticks=(values[j]-values[j-1])&tickmask;
        total+=ticks;
        std::fprintf(stderr," %u:%u:%u:%u:%u:%llu",s.phase,s.stage,s.x,s.y,s.z,static_cast<unsigned long long>(ticks));
    }
    const uint64_t tail=(values[written+1]-values[written])&tickmask;
    MUST(total+tail==all);
    std::fprintf(stderr," %llu\n",static_cast<unsigned long long>(tail));
}
