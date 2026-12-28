"""Make a reversible, isolated ReallyZero study tree from the measured export."""

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import build  # noqa: E402

OPTIONS = {
    'ref': (),
    'agree': ('agree',),
    'drop': ('drop',),
    'scalar': ('scalar',),
    'packed': ('packed',),
    'combo': ('agree', 'packed'),
    'descriptor': ('descriptor',),
}
RECEIPT = 'dbc2fdcd0e89d139f094ab99cd2324c5be276cd2261ea8e65fd4658d510c3191'


def require(ok, what):
    if not ok:
        raise ValueError('Unexpected ReallyZero dispatch study input or result (' + str(what) + ')')


def verify_inputs():
    build.receipt()
    manifest = HERE / 'inputs.sha256'
    require(build.digest(manifest) == RECEIPT, manifest.name)
    for line in manifest.read_text().splitlines():
        expected, name = line.split('  ')
        require(build.digest(HERE / name) == expected, name)


def verify_export(fast):
    verify_inputs()
    require(build.tree_digest(fast) == build.FAST, 'use the measured ordinary export')
    build.verify_tree(fast, json.loads((build.GPU / 'zerofg.json').read_bytes()), patched=True)


def stages():
    for recipe in build.recipes():
        if recipe[1] == 'df_final':
            yield recipe
    for target in ('', '_rgba8'):
        flags = ['ZFG_DF_IMAGE_OUT'] + (['ZFG_DF_RGBA8'] if target else [])
        yield 'df_clean_t' + target, 'df_clean_t', flags


def shader(tree, name):
    return tree / 'shaders/prebuilt/rc3' / (name + '.h')


def compile_stage(tree, name, source, flags):
    target = shader(tree, name)
    subprocess.run(
        [sys.executable, '-B', 'tools/compile_vulkan13_shader.py', 'shaders/df/' + source + '.comp',
         target, 'zerofg_' + name + '_spv', *['-D' + flag for flag in flags]],
        cwd=tree, check=True,
    )
    subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', '-'],
                   input=build.binary(target.read_bytes()), check=True)


def prepare(fast, out, option):
    require(option in OPTIONS, 'unknown choice')
    require(not out.is_relative_to(fast) and not out.is_relative_to(HERE.parent), 'use a fresh lab folder')
    verify_export(fast)
    shutil.copytree(fast, out)
    for patch in OPTIONS[option]:
        subprocess.run(['git', 'apply', '--no-index', HERE / (patch + '.patch')], cwd=out, check=True)
    pins = json.loads((HERE / 'modules.json').read_text())
    expected = pins['ref' if option == 'descriptor' else option]
    for name, source, flags in stages():
        if option == 'ref' or expected[name] != pins['ref'][name]:
            compile_stage(out, name, source, flags)
        binary = build.binary(shader(out, name).read_bytes())
        require(hashlib.sha256(binary).hexdigest() == expected[name], name)
    require(build.tree_digest(out) == json.loads((HERE / 'trees.json').read_text())[option], option)
    verify_export(fast)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fast', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('option', choices=OPTIONS)
    args = parser.parse_args()
    prepare(args.fast.resolve(), args.out.resolve(), args.option)
    print(build.tree_digest(args.out), args.out)
