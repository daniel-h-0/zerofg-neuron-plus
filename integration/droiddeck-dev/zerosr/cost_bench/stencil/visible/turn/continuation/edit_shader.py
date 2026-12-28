"""Replay the measured continuous-output edit hypothesis in a private CPU-only tree."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import tempfile

from telemetry import HERE, instrument, require, signed
from device_build import ECO
from probe import build, change, compile_stage, compile_shaders, shader, stages

TREE = 'f8a9463822e74872c65fcaa912114845a2c5b0d68066736299af85ea74d3a067'
MODULES = 'e3c165967c83817f771593d76809418f84d708db4c5fd15523450230598f74ba'


def cut(src):
    src = change(src, '  bool possible_edit = false;', '''  bool possible_edit = false;
  bool warm = false, soften = false;''')
    src = change(src, '    possible_edit = last_word', '''    warm = last_word != 0u;
    possible_edit = last_word''')
    src = change(src, '    bool inspect_rim =', '''    // An abrupt loss of round-trip support is ambiguous. With
    // prior context and substantial changes in both directions,
    // keep part of each unwarped endpoint. A real cut still wins.
    soften = warm && possible_edit && balanced && float(c_words[7]) * 3.0 < max(1.0, n-dark);
    bool inspect_rim =''')
    return change(src, '  if (pc.b.w != 0) c_cut = 1;', '''  if (pc.b.w != 0) c_cut = 1;
  // The flow sum has no later readers. Preserve one word across
  // the whole phase group. The next source flow clears the header.
  c_pad2 = c_cut == 0 && soften ? 1u : 0u;''')


def common(src):
    src = change(src, 'vec3 B) {\n  if (word == 0) return X;', '''vec3 B) {
  if ((DF_PRODUCT_OPTS & 1024) != 0 && c_pad2 == 1u)
    X = 0.5 * X + 0.25 * (A + B);
  if (word == 0) return X;''')
    return change(src, 'vec3 hud_rule_blend(int x, int y, vec3 X, int word) {', '''vec3 hud_rule_blend(int x, int y, vec3 X, int word) {
  if ((DF_PRODUCT_OPTS & 1024) != 0 && c_pad2 == 1u) {
    vec3 A = texelFetch(realA, ivec2(x, y), 0).rgb, B = texelFetch(realB, ivec2(x, y), 0).rgb;
    return hud_rule_blend_ab(x, y, X, word, A, B);
  }''')


def variants(src, trial, tmp):
    opt = trial / 'src/df/dispatch'
    c = opt / 'df_context.cc'
    c.write_text(change(c.read_text(), '#include "df_cut.h"', 'namespace {\n#include "df_cut.h"\n}'))
    shutil.copytree(src, tmp)
    folder = tmp / 'shaders/df'
    report = {}
    for name, stage, defs in [('df_cut', 'df_cut', ['ZFG_DF_CLIST_COUNT']), *stages()]:
        if name == 'df_cut':
            orig = shader(src, name)
        else:
            orig = opt / (name + '.h')
            for path in (stage + '.comp', 'df_common.glsl'):
                shutil.copyfile(opt / path, folder / path)
        compile_stage(tmp, name, stage, defs)
        before = build.binary(shader(tmp, name).read_bytes())
        require(before == build.binary(orig.read_bytes()), name + ' source mismatch')
        if name == 'df_cut':
            path = folder / 'df_cut.comp'
            path.write_text(cut(path.read_text()))
            shutil.copyfile(path, opt / 'df_cut.comp')
        else:
            path = folder / 'df_common.glsl'
            path.write_text(common(path.read_text()))
        compile_stage(tmp, name, stage, defs)
        after = build.binary(shader(tmp, name).read_bytes())
        require(before != after, name + ' unchanged')
        report[name] = [hashlib.sha256(o).hexdigest() for o in (before, after)]
        shutil.copyfile(shader(tmp, name), opt / (name + '.h'))
    shutil.copyfile(folder / 'df_common.glsl', opt / 'df_common.glsl')
    return report


def kit_sources(kit):
    instrument(kit)
    p = kit / 'telemetry.h'
    src = change(p.read_text(), '{history_slot*4,DIAG+29*4,4}',
                 '{history_slot*4,DIAG+29*4,4},{15*4,DIAG+30*4,4}')
    src = change(src, 'staging,2,slices', 'staging,3,slices')
    log = '    std::fprintf(stderr,"decision=");'
    p.write_text(change(src, log, '    std::fprintf(stderr,"soft=%u\\n",q[30]);\n' + log))


def make(src, dd, out):
    require(not any(out.is_relative_to(p) for p in (src, dd, HERE)), 'use separate private output')
    require(build.tree_digest(src) == ECO, 'unexpected dispatch tree')
    out.mkdir()
    trial = out / 'trial'
    shutil.copytree(src, trial)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        report = variants(src, trial, Path(tmp) / 'compile')
    data = out / 'modules.json'
    data.write_text(json.dumps(report, indent=2) + '\n')
    signed(data, MODULES)
    require(build.tree_digest(trial) == TREE, 'different trial')
    kit = out / 'kit'
    kit_sources(kit)
    compile_shaders(trial, dd, out, kit, None)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('src', 'dd', 'out'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    make(**vars(parser.parse_args()))
