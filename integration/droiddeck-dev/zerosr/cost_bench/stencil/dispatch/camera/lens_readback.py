"""Inject an isolated, host-only copy before the tile list reuses the camera cost array."""
from pathlib import Path
import shutil

from rebuild import change

HERE = Path(__file__).resolve().parent


def inject(kit):
    src = kit / 'kit.cc'
    main = change(src.read_text(), '#include "switch.h"', '#include "switch.h"\n#include "camera-trace.h"')
    anchor = '    if(!std::strcmp(name,"vkCreateShaderModule"))return PFN_vkVoidFunction(create_shader);'
    main = change(main, anchor, anchor + '''
    if(!std::strcmp(name,"vkCreateBuffer"))return PFN_vkVoidFunction(camera_create);
    if(!std::strcmp(name,"vkCmdPushConstants"))return PFN_vkVoidFunction(camera_push);''')
    main = change(main, 'bi.size=DIAG+128;', 'bi.size=DIAG+sizeof(Votes);')
    main = change(main, '3*BYTES+128', '3*BYTES+sizeof(Votes)')
    main = change(main, 'struct Output {', '''struct Output {
    Votes votes{};
    bool full=false;''')
    main = change(main, 'sampling=trace && !abort;', 'sampling=!abort;')
    main = change(main, '    submit(fg);', '''    submit(fg);
    MUST(captured);
    result.full=camera_full;
    std::memcpy(result.votes.data(),data+5*PIX,camera_full?sizeof(Votes):4);''')
    src.write_text(main)
    shutil.copyfile(HERE / 'camera-trace.h', kit / 'camera-trace.h')
    trials = kit / 'trials.h'
    anchor = '    for(int phase=1;phase<factor;++phase) {'
    code = change(trials.read_text(), anchor, '''    for(int k=1;k<count;++k){
        MUST(results[k].full==results[0].full && results[k].votes==results[0].votes);
    }
    camera_check(id,round,results[0].votes,results[0].full);
''' + anchor)
    trials.write_text(code)
