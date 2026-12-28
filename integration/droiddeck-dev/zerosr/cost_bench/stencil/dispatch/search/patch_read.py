"""Compare the complete patch vector storage on every level in software replays."""
from rebuild import change


def inject(kit, tree):
    context = tree / 'src/df/df_context.cc'
    source = context.read_text()
    anchor = '#include "vulkan_image.h"'
    source = change(source, anchor, anchor + """
extern "C" void gpu_patches(VkCommandBuffer, VkBuffer, uint32_t, uint32_t);""")
    anchor = '        Dispatch(cmd, Stage::kPatch1, PyramidSet(uint32_t(l)), &patch, sizeof(patch), (L.nx * L.ny + 7) / 8, 1);'
    source = change(source, anchor, anchor + """
        gpu_patches(cmd, patch_flow_.buffer(), L.nx, L.ny);""")
    anchor = '        Dispatch(cmd, Stage::kPatch, PyramidSet(uint32_t(l)), &patch, sizeof(patch), L.nx, L.ny, 2);'
    source = change(source, anchor, anchor + """
        gpu_patches(cmd, patch_flow_.buffer(), L.nx, L.ny);""")
    source = change(source, '{&patch_flow_, VkDeviceSize(max_patches_) * 16},',
                    '{&patch_flow_, VkDeviceSize(max_patches_) * 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT},')
    context.write_text(source)
    main = kit / 'kit.cc'
    source = change(main.read_text(), 'bi.size=DIAG+128;', 'bi.size=DIAG+BYTES;')
    source = change(source, '3*BYTES+128', '4*BYTES')
    source = change(source, 'struct Output {', '''uint32_t flow_size;
uint32_t flow_levels;
struct Output {
    uint32_t levels=0;
    std::vector<uint32_t> flow;''')
    source = change(source, 'sampling=trace && !abort;', 'sampling=!abort;flow_size=flow_levels=0;')
    source = change(source, '    submit(fg);', '''    submit(fg);
    MUST(flow_size && flow_levels);
    result.levels=flow_levels;
    result.flow.assign(data+5*PIX,data+5*PIX+flow_size/4);''')
    main.write_text(source+'''
extern "C" void gpu_patches(VkCommandBuffer c,VkBuffer v,uint32_t nx,uint32_t ny){
    if(!sampling)return;
    const auto bytes=nx*ny*16;
    MUST(c==cmd && v && staging && bytes && flow_size+bytes<=BYTES);
    VkBufferCopy copy{0,DIAG+flow_size,bytes};
    wall(c);
    vkCmdCopyBuffer(c,v,staging,1,&copy);
    wall(c);
    flow_size+=bytes;
    ++flow_levels;
}
''')
    trials = kit / 'trials.h'
    anchor = '    for(int phase=1;phase<factor;++phase) {'
    trials.write_text(change(trials.read_text(), anchor, '''    const auto& ordinary=results[0].flow;
    const auto checksum=crc32(0,reinterpret_cast<const unsigned char*>(ordinary.data()),ordinary.size()*4);
    std::fprintf(stderr,"patch %d %d %u %zu %lu",id,round,results[0].levels,ordinary.size()/2,checksum);
    for(int k=1;k<count;++k){
        const auto& trial=results[k].flow;
        MUST(results[k].levels==results[0].levels && trial.size()==ordinary.size());
        unsigned changed=0;
        for(size_t i=0;i<trial.size();i+=2)
            changed+=ordinary[i]!=trial[i] || ordinary[i+1]!=trial[i+1];
        std::fprintf(stderr," %u",changed);
    }
    std::fprintf(stderr,"\\n");
'''+anchor))
