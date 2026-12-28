"""Stream signed histories through the actual camera-enabled two-context library on CPU."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from device_build import HERE, change, harness, require
from device_score import FILTERED_MODULES, signed


def history(stream):
    """Exercise both kinds of canceled command buffer before committing the real pair."""
    select = '    MUST(!std::strcmp(argv[1],"control"));'
    stream = change(stream, select, """    retry = !std::strcmp(argv[1],"retry");
    abandon = !std::strcmp(argv[1],"abandon");
    MUST(retry || abandon || !std::strcmp(argv[1],"control"));""")
    site = '        upload(a,b,sequence++);'
    return 'bool retry=false, abandon=false;\n' + change(stream, site, """        if(abandon){
            // Neither the source identity nor the recorded group length is retained.
            upload(b,a,sequence+1000);
            run(fg.get(),args[0]==3 ? 2 : 4,true,false,false);
        }
        upload(a,b,sequence++);
        if(retry)run(fg.get(),args[0]+1,true,false,false);""")


def build(host, dd, out, *, branch='camera'):
    require(not out.is_relative_to(host) and not out.is_relative_to(dd), 'fresh replay tree')
    pin = FILTERED_MODULES
    if branch != 'camera':
        from sweep_score import FOLLOW_MODULES, FOLD_MODULES
        pin = {'follow': FOLLOW_MODULES, 'fold': FOLD_MODULES}[branch]
    modules = json.loads(signed(host / 'modules.json', pin))
    out.mkdir()
    kit = out / 'kit'
    harness(kit)
    hook = kit / 'observe.h'
    source = 'unsigned active=0;\n' + hook.read_text()
    expected = [*modules['arc'].values(), modules['base']['df_cam']]
    lines = []
    for i, entry in enumerate(expected):
        size, crc = entry.split('/')
        lines.append(f'    if(req->codeSize=={size}U && value==0x{crc}U)active|={1<<i}U;')
    site = '    return create(d,req,alloc,out);'
    hook.write_text(change(source, site, '\n'.join([*lines, site])))
    stream = (HERE.parent / 'stream.h').read_text()
    stream = change(stream, '''        const auto stage=args[0]==1?2u:8u;
        MUST(stages[arm]&stage);''', f'        MUST(active=={(1 << len(expected)) - 1}U);')
    stream = change(stream, '''    for(arm=0;arm<count && std::strcmp(argv[1],labels[arm]);++arm){}
    MUST(arm<count);''', '    MUST(!std::strcmp(argv[1],"control"));')
    (kit / 'compare.h').write_text(history(stream) if branch != 'camera' else stream)
    flags = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DSTENCIL_SOURCE={kit}', f'-DDD_DIR={dd}',
             f'-DFG_DIR={host}/trial', f'-DFAST_LIB={host}/arc/plain/libzerofg.a']
    for cmd in (['-S', HERE.parents[1], '-B', out / 'replay', *flags],
                ['--build', out / 'replay', '--parallel', os.environ.get('THOR_JOBS', '1')]):
        subprocess.run(['cmake', *cmd], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('host', 'dd', 'out'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--branch', choices=('camera', 'follow', 'fold'), default='camera')
    build(**vars(parser.parse_args()))
