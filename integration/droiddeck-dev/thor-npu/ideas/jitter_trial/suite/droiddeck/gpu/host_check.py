"""Exercise the offscreen probe against a known Vulkan ICD and validation layer."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

FIELDS = set("v code turnip api driver grid fg backend samples changed mid left right ms".split())


def run(binary, args, expected, validation):
    env=dict(os.environ)
    if validation:
        env.update(VK_LOADER_DEBUG='layer', VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                   VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT')
    child=subprocess.run([binary, *args],env=env,capture_output=True,text=True,timeout=20)
    if validation:
        log=child.stdout+'\n'+child.stderr
        if 'Inserted device layer "VK_LAYER_KHRONOS_validation"' not in log:
            raise ValueError('Vulkan validation layer was not active')
        issue=re.search('VUID-|SYNC-HAZARD|Validation Error|UNASSIGNED-|error:',log,re.I)
        if issue:
            raise ValueError(f"{binary.name} {args}\n{log[issue.start():issue.start()+2800]}")
    assert child.returncode==expected, (binary,args,child.returncode,child.stdout,child.stderr[-1200:])
    return child.stdout


def check(binary, args, expected, *, validation=False):
    stdout=run(binary,args,expected,validation)
    assert stdout.count('\n')==1 and len(stdout)<=384
    report=json.loads(stdout)
    assert set(report)==FIELDS and all(type(x) is int and 0<=x<2**32 for x in report.values())
    assert report['code']==expected and report['v']==1
    print(binary.name, ' '.join(args[:1]),stdout.rstrip())
    return report


def check_engines(folder, repo):
    """Run the upstream test against this build's pinned headers and static library."""
    cache=(folder/'CMakeCache.txt').read_text()
    paths=dict(re.findall(r'^([A-Z_]+):(?:FILEPATH|PATH)=(.+)$',cache,re.M))
    fg=Path(paths['FG_DIR'])
    # Only the fixture comes from this revision. Never fetch or compile its engine.
    fixture=subprocess.check_output(
        ['git','--no-lazy-fetch','--no-replace-objects','-C',repo,'cat-file','blob',
         '6d1be02364d1bf5a2e7cd3c405f25303a92a5e13:tools/df_check.cc'],text=True)
    # Upstream tests ReallyZero. Select each public mode explicitly and adapt
    # the last pair's fill count for the layered engine. Keep all other checks.
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        src=Path(tmp)/'check.cc'
        for mode in ('ReallyZero','RC7'):
            code=fixture.replace('info.vulkan =',f'info.mode = zerofg::Mode::k{mode}; info.vulkan =')
            if mode=='RC7':
                code=code.replace('picture_fills == 1','picture_fills == (source ? 1u : 6u)')
            src.write_text(code)
            binary=Path(tmp)/mode
            subprocess.run([paths['CMAKE_CXX_COMPILER'],'-std=c++17','-O2','-I',fg/'include',
                            '-I',paths['ZEROFG_VULKAN_HEADERS_DIR'],src,folder/'zerofg/libzerofg.a',
                            '-lvulkan','-o',binary],check=True)
        for name in ('ReallyZero','RC7','DenseFlowSource'):
            binary=Path(tmp)/('RC7' if name=='DenseFlowSource' else name)
            for backend in ('Auto','Compat'):
                output=folder/f'{name}-{backend}.bin'
                args=[output]
                if backend=='Compat': args.append('--compat')
                if name=='DenseFlowSource': args.append('--source')
                run(binary,args,0,validation=True)
                print('PASS',output)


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
    parser.add_argument('--engines',type=Path,metavar='ZEROFG_REPO',
                        help='also test both pinned modes and DenseFlowSource with the 6d1be02 fixture')
    parser.add_argument('build',type=Path,nargs='+')
    args=parser.parse_args()
    for build in args.build:
        verify(build.resolve(),args.grid15)
        if args.engines: check_engines(build.resolve(),args.engines)
    print('PASS: Vulkan synchronization, content, memory guards, errors and timeout')
