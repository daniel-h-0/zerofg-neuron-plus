"""Rebuild the combined A740 camera and startup comparison without device access."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from quiet_probe import HERE, LEAN, build, compile_shaders, control, fg_probe, measured_program
from quiet_probe import pins as prior_pins
from quiet_probe import require, shader
from cache_probe import ECO, ROOT

MANIFEST = '975adcdb4618280b893552bd187067014490ae66e8fbc8bccbc268614794016a'
NOTES = {'lean-1080': 'bd7484257014cf8ff6a7142b2b5eae2c568402bc',
         'lean-720': '1721dd066d8e6e33973caad1fbe90391e36ef919'}


def pins():
    prior = prior_pins()
    packet = HERE / 'eco.sha256'
    require(build.digest(packet) == MANIFEST, 'combined packet')
    hashes = dict(line.split()[::-1] for line in packet.read_text().splitlines())
    require(hashes.keys() == prior.keys() and {k for k in hashes if hashes[k] != prior[k]} == NOTES.keys(),
            'only candidate programs can change')
    selected = ROOT / 'app/gpu/dispatch.json'
    require(build.digest(selected) == '11759a917c2a5dafb13cecc31918a183a83a59b444a55f7807c78718b49cd1b8',
            'combined source receipt')
    info = json.loads(selected.read_text())
    require(info['after'] == ECO and info['lean'] == LEAN, 'source or dormant control')
    return hashes


def prepare(export, out):
    require(build.tree_digest(export) == ECO, 'combined export')
    original = control(export, out)
    kit = fg_probe.source_tree(original, out)
    cases = kit / 'reload-cases.h'
    text = cases.read_text()
    start = text.index('        MUST(out.call==uint32_t(driver==VK_DRIVER_ID_MESA_LLVMPIPE?')
    stop = text.index('        MUST(cache_calls==', start)
    check = '        MUST(out.call==uint32_t(6*(factor-1)+2) && cost.built==12);\n'
    cases.write_text(text[:start] + check + text[stop:])
    return kit


def linked(export, binary):
    modules = set()
    for path in (export / 'src/df/dispatch').glob('df_*.h'):
        for header in (path, shader(export, path.stem)):
            data = build.binary(header.read_bytes())
            require(binary.count(data) == 1, 'missing or duplicate module ' + header.name)
            modules.add(data)
    require(len(modules) == 14, 'ordinary and measured shader copies')


def replay(export, dd, out, ndk):
    hashes = pins()
    require(not out.is_relative_to(dd), 'fresh directory outside build inputs')
    kit = prepare(export, out)
    compile_shaders(export, dd, out, kit, ndk)
    strip = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
    with tempfile.TemporaryDirectory() as temp:
        for name in NOTES:
            program = out / 'replay' / name.replace('lean-', 'fg-')
            path = Path(temp) / name
            subprocess.run([strip, '--strip-unneeded', program, '-o', path], check=True)
            data = path.read_bytes()
            linked(export, data)
            print(name, build.digest(path), measured_program(name, data, hashes[name], NOTES))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('export', 'dd', 'out', 'ndk'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    replay(**vars(parser.parse_args()))
