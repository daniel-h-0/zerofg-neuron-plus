"""Rebuild the four-way shader sweep and the two-way whole-pixel holdout in an isolated worktree."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from cache_report import digest, require
from check_startup import measured_program
from dispatch_option import HERE, build, compile_stage, shader, stages
from joined import TREE, inputs
from rebuild import change, compile_shaders, prepare_shaders

ARMS = ('joined', 'ballot', 'motion', 'whole')
PAIR = ('joined', 'whole')
WHOLE_TREE = '9458f0f253e5779a917259449ab85d997eb4e7751775f4c6305d8972007d0b1e'
FILES = {
    'whole-cases.h': '3e456013f22bc1eb001bb329f558cbce8ad6f578918b8f621916e96f12cadcc6',
    'vote-ballot.patch': 'fc56eda8633f47d129a0359825b9b10a51e42b96bbbd1f9aaf2f8ccdfa674dc7',
    'vote-motion.patch': 'd0d948d30426ae5ea89ee7e2a2881e7fc18fe0b6b71bfbe5229f71d9b9ab70ad',
    'vote-whole.patch': 'db26945f38d1c6433c4a9858d63f3b109fd9c1748c55d91a61b9dd6d67d9e25f',
    'vote-modules.json': 'fbf56248443e0216ef8c883c6f291dce5eec39a1d1abdae8f40cdfc32caec0b0',
    'halo-edges.h': 'aea74470b6f1965b8810047d0028b91d5762248b7fab4060be1c8a4f7fe92453',
    '../ink/ink-clips.h': 'b6cbc1400ce87bcf99e89eb2616677c3cfe430c6700e5047fef030b64e439ef4',
    '../ink/clip-1080.json': '7db7b14f940e67d1f23127f4ceefff676aacf7fc685cdfc07b8c71c8e416f7f5',
}
MANIFEST = '77f4a0479deb4ed621d10967e35bbbdce68e44b5d1a2407e6fcbe9603550e057'
HOLDOUT = '2cc3f7591df31bfa30351c75b656e19db487f80a2a43ed296d8819c2c3f778e7'
HOLDOUT_NOTES = {'fg-720': 'f1d2cab6c0ce24a4702547b7b8536a4dfb8347ce',
                 'fg-1080': '250ab144d08793e19c6e50a6075ed2a7ea82d387'}
NOTES = {'fg-720': 'bda2e2776d2907ac3dab6900d27390f925d58f7a',
         'fg-1080': 'f3ad5db21fd130c08470ad51e511f755b708fd3c'}


def verify():
    inputs()
    for name, expected in FILES.items():
        require(digest(HERE / name) == expected, name)
    return json.loads((HERE / 'vote-modules.json').read_text())


def option(tree, out, arm):
    expected = verify()
    require(arm in ARMS, 'unknown configuration')
    require(not out.is_relative_to(tree) and not out.is_relative_to(HERE.parent), 'isolated directory')
    require(build.tree_digest(tree) == TREE, 'use the joined lab export')
    shutil.copytree(tree, out)
    if arm != 'joined':
        subprocess.run(['git', 'apply', '--no-index', HERE / f'vote-{arm}.patch'], cwd=out, check=True)
    modules = {}
    for name, src, flags in stages():
        if src != 'df_final':
            continue
        compile_stage(out, name, src, flags)
        header = shader(out, name)
        code = build.binary(header.read_bytes())
        require(hashlib.sha256(code).hexdigest() == expected[arm][name], 'SPIR-V ' + name)
        require((code == build.binary(shader(tree, name).read_bytes())) == (arm == 'joined'), 'control')
        modules[name] = (header, code)
    require(set(modules) == set(expected[arm]), 'missing stage')
    if arm == 'whole':
        require(build.tree_digest(out) == WHOLE_TREE, 'whole export')
    return modules


def table(tree, work, target, arms, *, variant=option, nstages=4):
    data, lines = [], []
    for arm in arms:
        entries = []
        modules = variant(tree, work / arm, arm)
        require(len(modules) == nstages, 'missing stage')
        for name, (path, code) in modules.items():
            data.append(code)
            key = arm + '_' + name
            lines.append('static const uint32_t ' + key + '[] = ' + path.read_text().split('[] = ', 1)[1])
            entries.append('{' + key + ',sizeof ' + key + '}')
        lines.append('static const Module table_' + arm + '[] = {' + ','.join(entries) + '};\n')
    require(len(set(data)) == len(arms) * nstages, 'duplicate stage')
    lines.append('static const Module* const variants[] = {' + ','.join('table_' + k for k in arms) + '};\n')
    lines.append('static const char* const labels[] = {' + ''.join('"' + k + '",' for k in arms) + '};\n')
    lines.append(f'constexpr int count = {len(arms)};\nconstexpr int nstages = {nstages};\n')
    target.write_text(''.join(lines))
    return data


def holdout(text, kit):
    shutil.copyfile(HERE.parent / 'ink/ink-clips.h', kit / 'ink-clips.h')
    text = change(text, '#include "scenes.h"', '#include "ink-clips.h"')
    text = change(text, 'const Frame& a,const Frame& b){', 'const Frame& a,const Frame& b,int broken=0){')
    text = change(text, '    upload(a,b,start/factor+1);', '''#if KIT_HEIGHT==720
    upload(a,b,start/factor+1);
#else
    upload(a,b,broken==2?3*(id+1):id+1);
    if(broken==1)images[0].im.sequence=images[1].im.sequence=0;
#endif''')
    i = text.index('    load();')
    text = text[:i] + (HERE / 'whole-cases.h').read_text() + text[text.index('#endif', i):]
    i = text.index('        load();')
    return text[:i] + '''        load();
        for(const auto& clip:clips)for(const auto& frame:clip.frames)
            MUST(std::fwrite(frame.data(),4,PIX,stdout)==PIX);
''' + text[text.index('#endif', i):]


def prepare(tree, out, mode, ndk):
    require(not out.is_relative_to(tree) and not out.is_relative_to(HERE.parent), 'isolated directory')
    require(not ndk or mode in ('synthetic', 'holdout'), 'host-only workload')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    arms = PAIR if mode in ('edge', 'holdout') else ARMS
    modules = prepare_shaders(tree, out, kit, not ndk, table=lambda *args: table(*args, arms))
    trials, main = kit / 'trials.h', kit / 'kit.cc'
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;',
                  'const auto required=(!transfer&&!packed)?10u:5u;')
    if mode in ('synthetic', 'edge'):
        text = change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if arms == PAIR:
        # With two arms the middle passes must still reverse order.
        text = change(text, '+round/2+count', '+count')
        if mode == 'holdout':
            text = holdout(text, kit)
        else:
            main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9',
                                   'H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97'))
            i = text.index('    load();')
            text = text[:i] + (HERE / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    else:
        anchor = '    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);'
        before = '''    constexpr unsigned ops=VK_SUBGROUP_FEATURE_BASIC_BIT|VK_SUBGROUP_FEATURE_BALLOT_BIT;
    MUST((sg.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) && (sg.supportedOperations & ops)==ops);
'''
        main.write_text(change(main.read_text(), anchor, before + anchor))
    trials.write_text(text)
    return kit, modules


def verify_link(out, ndk, modules, mode):
    for h in (720, 1080):
        data = (out / f'replay/fg-{h}').read_bytes()
        require(all(code in data for code in modules), 'missing linked stage')
    if not ndk:
        return
    hold = mode == 'holdout'
    manifest = HERE / ('whole.sha256' if hold else 'vote.sha256')
    notes = HOLDOUT_NOTES if hold else NOTES
    require(digest(manifest) == (HOLDOUT if hold else MANIFEST), 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in notes:
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-unneeded', out / 'replay' / name, '-o', path], check=True)
            identity = measured_program(name, path.read_bytes(), hashes[name], notes)
            print(digest(path), name, identity)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('joined', 'output', 'dd'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--mode', choices=('synthetic', 'real', 'edge', 'holdout'), default='synthetic')
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    source, data = prepare(args.joined, args.output, args.mode, args.ndk)
    compile_shaders(args.joined, args.dd, args.output, source, args.ndk)
    verify_link(args.output, args.ndk, data, args.mode)
