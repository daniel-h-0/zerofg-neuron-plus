"""Build the isolated camera-turn study in a fresh software Vulkan replay tree."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from rim_probe import (build, TREE, change, compile_stage, shader, require, prepare_shaders,
                       compile_shaders, modules, stages)
from vote_probe import table

REFERENCE = ('control', 'mark', 'bypass')
CANDIDATE = ('control', 'failure', 'retry', 'declared', 'nearest', 'packed', 'transfer',
             'failpacked', 'failtransfer')


def marker(tree, folder, arm):
    """Mark every inferred cut in alpha, or suppress only the final hold."""
    if arm == 'control':
        return modules(tree, folder, arm)
    shutil.copytree(tree, folder)
    path = folder / 'shaders/df/df_final.comp'
    text = path.read_text()
    start = 'if ((DF_OPTS & 8192) != 0 && c_cut != 0)'
    i = text.index(start)
    end = text.index('    return;', i)
    section = text[i:end]
    if arm == 'mark':
        section = change(section, 'vec4(vec3(q) / 1023.0, 1.0)', 'vec4(vec3(q) / 1023.0, 0.0)')
        section = change(section, ' | (3u << 30);', ';')
    else:
        require(arm == 'bypass', 'unknown diagnostic')
        section = change(section, start, 'if ((DF_OPTS & 8192) != 0 && c_cut != 0 && W < 0)')
    path.write_text(text[:i] + section + text[end:])
    result = {}
    for name, source, flags in stages():
        if source != 'df_final':
            continue
        compile_stage(folder, name, source, flags)
        header = shader(folder, name)
        data = build.binary(header.read_bytes())
        require(data != build.binary(shader(tree, name).read_bytes()), name)
        result[name] = header, data
    return result


def patch(tree, *, measured=False):
    """Modify only a private copy. All original shader binaries remain intact."""
    context = tree / ('src/df/dispatch/df_context.cc' if measured else 'src/df/df_context.cc')
    body = context.read_text()

    def after(tag, extra):
        nonlocal body
        body = change(body, tag, tag + extra)

    after('struct BatchState {', '\n  bool arc_ready_ = false;')
    after('  void RecordFrame(VkCommandBuffer cmd, const Image* output_or_null, bool write_direct, bool flow) {',
          '\n    if (flow) arc_ready_ = false;')
    after('#include "df_cut.h"', '''
namespace {
#include "df_arc_gate.h"
#include "df_arc_fit.h"
#include "df_arc_check.h"
#include "df_arc_store.h"
#include "df_arc_rgba.h"
}''')
    after('P(Stage::kFinal).stride = P(Stage::kClean).stride = P(Stage::kHalo).stride = 1;',
          '\n    if (ok) BuildArc();')
    after('  void DestroyWorking() {', '\n    DestroyArc();')
    tag = '  // The picture at the record'
    body = change(body, tag, (HERE / 'arc_methods.inc').read_text() + '\n\n' + tag)
    tag = '    Push tiles;'
    body = change(body, tag, '    Arc(cmd, first, write_direct);\n' + tag)
    context.write_text(body)
    shutil.copyfile(HERE / 'df_arc_gate.comp', tree / 'shaders/df/df_arc_gate.comp')
    shutil.copyfile(HERE / 'df_arc.comp', tree / 'shaders/df/df_arc.comp')


def shaders(tree):
    compile_stage(tree, 'df_arc_gate', 'df_arc_gate', [])
    yield 'df_arc_gate', build.binary(shader(tree, 'df_arc_gate').read_bytes())
    for name, options in [('fit', ['ARC_STAGE=0']), ('check', ['ARC_STAGE=1']),
                          ('store', ['ARC_STAGE=2', 'ZFG_DF_IMAGE_OUT']),
                          ('rgba', ['ARC_STAGE=2', 'ZFG_DF_IMAGE_OUT', 'ZFG_DF_RGBA8'])]:
        target = 'df_arc_' + name
        compile_stage(tree, target, 'df_arc', options + ['ARC_SHARP', 'ARC_PATCH'])
        yield target, build.binary(shader(tree, target).read_bytes())


def exercise(tree, kit):
    # The negative control refuses creation of the second new shader.
    # A missing optional pipeline must disable the entire correction.
    main = kit / 'kit.cc'
    main.write_text(change(main.read_text(),
                           '(void)declared;(void)nearest;\n        fg->BeginReallyZeroBatch();',
                           'if(declared)fg->BeginReallyZeroCutBatch();\n'
                           '        else if(nearest)fg->BeginReallyZeroNearestBatch();\n'
                           '        else fg->BeginReallyZeroBatch();'))
    switch = kit / 'switch.h'
    text = change(switch.read_text(), '    VkShaderModuleCreateInfo req=*orig;', '''
    if(force_failure && orig->codeSize==sizeof(zerofg_df_arc_check_spv) &&
       !std::memcmp(orig->pCode,zerofg_df_arc_check_spv,orig->codeSize)){
        failed_as_requested=true;
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkShaderModuleCreateInfo req=*orig;''')
    shutil.copyfile(shader(tree, 'df_arc_check'), kit / 'fail.h')
    switch.write_text('#include "fail.h"\nbool retry,declared_cut,nearest_cut,force_failure,failed_as_requested;\n' + text)
    shutil.copyfile(HERE / 'arc_stream.h', kit / 'stream.h')


def produce(joined, dd, out, candidate):
    require(build.tree_digest(joined) == TREE, 'joined tree')
    require(not out.is_relative_to(joined) and not out.is_relative_to(HERE.parent), 'external scratch')
    pins = json.loads((HERE / 'modules.json').read_text())
    kit = out / 'kit'
    kit.mkdir(parents=True)
    tree, codes = joined, []
    if candidate:
        tree = out / 'tree'
        shutil.copytree(joined, tree)
        patch(tree)
        data = dict(shaders(tree))
        require({k: hashlib.sha256(v).hexdigest() for k, v in data.items()} == pins['candidate'],
                'changed hypothesis')
        codes.extend(data.values())
    arms = ('control',) if candidate else REFERENCE
    control = prepare_shaders(joined, out, kit, True, table=lambda *args: table(*args, arms, variant=marker))
    expected = pins['reference'][:4] if candidate else pins['reference']
    require([hashlib.sha256(v).hexdigest() for v in control] == expected, 'changed controls')
    codes.extend(control)
    main = kit / 'kit.cc'
    main.write_text(change(main.read_text(), '#include "trials.h"', '#include "stream.h"'))
    if candidate:
        exercise(tree, kit)
    else:
        shutil.copyfile(HERE.parent / 'stream.h', kit / 'stream.h')
    compile_shaders(tree, dd, out, kit, None)
    for height in (720, 1080):
        binary = (out / f'replay/fg-{height}').read_bytes()
        require(all(code in binary for code in codes), 'missing linked modules')
    require(build.tree_digest(joined) == TREE, 'changed original tree')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('joined', 'dd', 'out'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--candidate', action='store_true')
    produce(**vars(parser.parse_args()))
