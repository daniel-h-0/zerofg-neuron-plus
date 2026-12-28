"""Reproduce the cleanup and final-pass controls on the exact camera tree."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'search'))
from strike_probe import DUO, build, change, compile_shaders, compile_stage, duo_tree, holdout
from strike_probe import measured_program, prepare_shaders, require, shader
from dispatch_option import stages
from vote_probe import table
from sampling_report import ARMS
import cleanup

MODULES = {
    'shade': '448802407676c61a1838a75d5e74467fd26c5275d9f59796ea19adb58e053899',
    'box': 'cb0f3e6f399906578e6bbb3366e9b8e8fc92c74c5bdc837257d8517f92213898',
    'loop': 'a17692b6bd10f34b91d2235b800cba997a6c64e0b386faaa332774978469d8b5',
}
PACKETS = {
    'loop': 'fff5d1eae9e02bd03feccd8ac6474bc080795b31b0a2ec4ca43a9013a8e92444',
    'shade': '15ab0793833d32aadc40954ed23ad035949a76cb7e29141cc08604fc7f504c0a',
}
NOTES = {
    'loop': {
        'fg-720': '22f9269ccab2757996386f0e9f846209dc200bc9',
        'fg-1080': '47dc1db0b2785ce8c7b02eca3a9e9220b9ff9669',
    },
    'shade': {
        'fg-720': 'a9dec518406082d786129569e6044380a1ce6645',
        'fg-1080': '4ebb87408e6f245497257062fbe3bb35c54b215f',
    },
}


def packet(study):
    require(study in PACKETS, 'only a software control')
    path = HERE / (study + '.sha256')
    require(build.digest(path) == PACKETS[study], 'measured packet')
    return PACKETS[study]


def receipt(study):
    path = HERE / (study + '-modules.json')
    require(study in MODULES and build.digest(path) == MODULES[study], 'shader set')
    manifest = json.loads(path.read_text())
    require(tuple(manifest) == ARMS[study], 'shader order')
    return manifest


def option(tree, out, arm, *, study):
    expected = receipt(study)
    require(build.tree_digest(tree) == DUO and arm in expected, 'camera control')
    final = study == 'shade'
    fixed = study == 'loop' and arm in ('fixed', 'both')
    if arm != 'duo':
        shutil.copytree(tree, out)
        if final:
            import sharp
            sharp.edit(out, arm)
        else:
            if fixed:
                text = (out / 'src/df/df_context.cc').read_text()
                require(text.count('clean.a[2]') == 1 and 'clean.a[2] = 1;' in text,
                        'cleanup no longer always uses the same filter')
            path = out / 'shaders/df/df_clean_t.comp'
            path.write_text(cleanup.edit(path.read_text(), change,
                                         decode=arm in ('rgb', 'stream'),
                                         unroll=arm in ('open', 'stream', 'both'), fixed=fixed))
    modules = {}
    for name, src, flags in stages():
        if src != ('df_final' if final else 'df_clean_t'):
            continue
        compile_stage(out, name, src, flags + (['ZFG_DF_FIXED_FILTER'] if fixed else []))
        path = shader(out, name)
        code = build.binary(path.read_bytes())
        require(hashlib.sha256(code).hexdigest() == expected[arm][name], 'changed shader ' + name)
        modules[name] = (path, code)
    require(modules.keys() == expected[arm].keys(), 'missing shader')
    return modules


def android(out, ndk, study):
    packet(study)
    hashes = dict(line.split()[::-1] for line in (HERE / (study + '.sha256')).read_text().splitlines())
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as tmp:
        for name in ('fg-720', 'fg-1080'):
            path = Path(tmp) / name
            subprocess.run([strip, '--strip-all', out / 'replay' / name, '-o', path], check=True)
            print(name, build.digest(path), measured_program(name, path.read_bytes(), hashes[name], NOTES[study]))


def replay(study, joined, dd, out, ndk=None, mode='audit'):
    require(not any(out.is_relative_to(p) for p in (joined, dd, HERE.parent.parent)), 'isolated build')
    require(not ndk or (mode == 'audit' and study in PACKETS), 'software controls only')
    require(study != 'box' or mode in ('audit', 'real'), 'predecode already changed pixels')
    kit = out / 'kit'
    kit.mkdir(parents=True)
    duo = duo_tree(joined, out)
    final = study == 'shade'

    def variants(tree, work, target):
        return table(tree, work, target, ARMS[study], variant=lambda *args: option(*args, study=study),
                     nstages=4 if final else 2)

    data = prepare_shaders(duo, out, kit, not ndk, table=variants)
    main, trials = kit / 'kit.cc', kit / 'trials.h'
    text = change(trials.read_text(), 'const auto required=(!transfer&&!packed)?42u:21u;',
                  'const auto required=(!transfer&&!packed)?' + ('10u:5u;' if final else '2u:1u;'))
    text = holdout(text, kit) if mode == 'real' else change(text, '#if KIT_HEIGHT==720', '#if 0', 3)
    if mode in ('edge', 'odd'):
        size = ('H=KIT_HEIGHT==720?80:67,W=KIT_HEIGHT==720?66:97' if mode == 'edge' else
                'H=KIT_HEIGHT==720?173:137,W=KIT_HEIGHT==720?811:1609')
        main.write_text(change(main.read_text(), 'H=KIT_HEIGHT,W=H*16/9', size))
        i = text.index('    load();')
        text = text[:i] + (HERE.parent / 'halo-edges.h').read_text() + text[text.index('#endif', i):]
    trials.write_text(text)
    compile_shaders(duo, dd, out, kit, ndk)
    for h in (720, 1080):
        code = (out / f'replay/fg-{h}').read_bytes()
        require(all(module in code for module in data), 'missing linked shader')
    require(build.tree_digest(duo) == DUO, 'changed control')
    if ndk:
        android(out, ndk, study)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('study', choices=ARMS)
    for key in ('joined', 'dd', 'out'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--mode', choices=('edge', 'odd', 'audit', 'real'), default='audit')
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    replay(**vars(parser.parse_args()))
