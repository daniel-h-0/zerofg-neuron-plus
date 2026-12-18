"""Exercise the offscreen probe against a known Vulkan ICD and validation layer."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess

FIELDS = set("v code turnip api driver grid fg backend samples changed mid left right ms".split())


def check(binary, args, expected, *, validation=False):
    env=dict(os.environ)
    if validation:
        env.update(VK_LOADER_DEBUG='layer', VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                   VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT')
    child=subprocess.run([binary, *args],env=env,capture_output=True,text=True,timeout=20)
    if validation:
        log=child.stdout+'\n'+child.stderr
        if 'Inserted device layer "VK_LAYER_KHRONOS_validation"' not in log:
            raise ValueError('Vulkan validation layer was not active')
        if re.search('VUID-|SYNC-HAZARD|Validation Error|UNASSIGNED-|error:',log,re.I):
            raise ValueError(log[-2800:])
    assert child.returncode==expected, (binary,args,child.returncode,child.stdout)
    assert child.stdout.count('\n')==1 and len(child.stdout)<=384
    report=json.loads(child.stdout)
    assert set(report)==FIELDS and all(type(x) is int and 0<=x<2**32 for x in report.values())
    assert report['code']==expected and report['v']==1
    print(binary.name, ' '.join(args[:1]),child.stdout.rstrip())
    return report


def verify(folder, grid15=False):
    probe=folder/'zerogpucheck'
    controls=folder/'probe_controls'
    for args,status in ((['--bad'],1),(['--turnip'],1),(['--grid-only']*2,1),
                        (['--turnip','/untrusted','libvulkan_freedreno.so','/untrusted'],5)):
        check(probe,args,status)
    for control,status in (('names',0),('guard',10),('fence',9),('timeout',2),('turnip-timeout',2),
                           ('unwritten',11),('unchanged',11),('endpoint',14)):
        response=check(controls,[control],status)
        assert response['turnip']==int(control=='turnip-timeout')
    first=check(probe,['--grid-only'],0,validation=True)
    second=check(probe,[],0,validation=True)
    for report in (first,second):
        assert report['api']>=13 and not report['turnip'] and report['grid']==3
        assert report['samples']==32400 and 324<=report['changed']<=report['samples']
        assert report['ms']<=15000
    assert all(first[k]==0 for k in ['fg','backend','mid','left','right'])
    assert second['fg']==2 and second['backend'] in [1,2]
    assert second['mid']<min(second['left'],second['right'])
    direct=check(folder/'probe_direct',[],0,validation=True)
    assert direct['grid']==6 and direct['fg']==4
    if grid15:
        windows=check(folder/'probe_grid15',[],0,validation=True)
        assert windows['grid']==8 and windows['fg']==0


if __name__=='__main__':
    if not __debug__:
        raise SystemExit("Run without -O so all checks execute")
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--grid15',action='store_true',help='require the ZERO_TEST_GRID15 checks')
    parser.add_argument('build',type=Path,nargs='+')
    args=parser.parse_args()
    for build in args.build:
        verify(build.resolve(),args.grid15)
    print('PASS: Vulkan synchronization, content, memory guards, errors and timeout')
