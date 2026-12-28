"""Count actual dispatches of the optional halo stage in the old benchmark recipes."""
import argparse
from pathlib import Path
import shutil

from scope_probe import change, compile_shaders, instrument, require, verify
import halo_probe


def rebuild(tree, dd, out, mode, enabled):
    verify()
    require(not out.is_relative_to(dd), 'use a separate build folder')
    kit, modules = halo_probe.prepare(tree, out, mode, None)
    source = out / 'profile'
    shutil.copytree(tree, source)
    context = source / 'src/df/df_context.cc'
    defaults = context.read_text()
    anchor = '#define ZFG_DF_PRODUCT_DROP 512 '
    require(defaults.count(anchor) == 1 and 'if (cleanup && (ProductOpts() & 512) != 0)' in defaults,
            'changed optional halo gate')
    if enabled:
        context.write_text(change(defaults, anchor, '#define ZFG_DF_PRODUCT_DROP 0 '))
    instrument(kit, source)
    for path in (kit / 'kit.cc', kit / 'timestamps.h'):
        path.write_text(change(path.read_text(), ' && arm>=2', ''))
    compile_shaders(source, dd, out, kit, None)
    for h in (720, 1080):
        program = (out / f'replay/fg-{h}').read_bytes()
        require(all(code in program for code in modules), 'missing halo module')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('tree', 'dd', 'out'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument('--mode', choices=('edge', 'synthetic', 'real'), required=True)
    parser.add_argument('--enable', action='store_true')
    args = parser.parse_args()
    rebuild(args.tree, args.dd, args.out, args.mode, args.enable)
