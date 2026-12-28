"""Instrument a private benchmark library at its existing profiler sites."""
from pathlib import Path
import shutil
from rebuild import change

HERE = Path(__file__).resolve().parent


def instrument(kit, whole):
    context = whole / 'src/df/df_context.cc'
    source = context.read_text()
    anchor = '#include "vulkan_image.h"'
    source = change(source, anchor, anchor + """
extern "C" void gpu_stage(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t);""")
    anchor = '    dispatch_.cmd_dispatch(cmd, std::max(1u, gx), std::max(1u, gy), gz);'
    source = change(source, anchor, anchor + """
    gpu_stage(cmd, uint32_t(stage), gx, gy, gz);""")
    anchor = '        cmd_dispatch_indirect_(cmd, clean_.buffer(), 0);'
    source = change(source, anchor, anchor + """
      gpu_stage(cmd, uint32_t(Stage::kClean), 0, 0, 0);""")
    context.write_text(source)
    shutil.copyfile(HERE / 'timestamps.h', kit / 'timestamps.h')
    trials = kit / 'trials.h'
    anchor = '    std::array<Output,count> results;'
    trials.write_text(change(trials.read_text(),anchor,anchor+"""
    scope_id=id;
    scope_round=round;"""))
    file = kit/'kit.cc'
    source = change(file.read_text(), '#include "switch.h"', '#include "switch.h"\n#include "timestamps.h"')
    source = change(source,'q.queryCount=2;', 'q.queryCount=max_queries;')
    source = change(source, '    if(timestamp)vkCmdResetQueryPool(cmd,timestamp,0,2);', '''    written=0;
    collecting=timestamp && !abort && arm>=2;
    if(timestamp)vkCmdResetQueryPool(cmd,timestamp,0,collecting?max_queries:2);''')
    source = change(source, '        MUST(fg->Interpolate(', '''        phase_index=i+1;
        MUST(fg->Interpolate(''')
    source = change(source, 'timestamp,1);', 'timestamp,written+1);')
    source = change(source, 'uint64_t counts[2];', 'uint64_t counts[max_queries];')
    source = change(source, 'timestamp,0,2,sizeof counts', 'timestamp,0,written+2,sizeof counts')
    source = change(source, 'result.ms=double((counts[1]-counts[0])&tickmask)*tick;', '''result.ms=double((counts[written+1]-counts[0])&tickmask)*tick;
        if(collecting)observations(counts);
        collecting=false;''')
    file.write_text(source+'''
extern "C" void gpu_stage(VkCommandBuffer c,uint32_t stage,uint32_t x,uint32_t y,uint32_t z){
    write_stage(c,stage,x,y,z);
}
''')
