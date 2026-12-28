"""Build the live FG-only policy with the first-renderer harness and a second driver's file present."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from cache_probe import HERE, ROOT, change, compile_shaders, control, require
from reload_probe import prepare


def provider():
    source = (ROOT / 'compositor/jitter_sr_hook.h').read_text()

    def block(start, stop):
        require(source.count(start) == 1 and source.count(stop) == 1, 'callback boundaries')
        return source[source.index(start):source.index(stop)]

    return (block('enum { JSR_CACHE_FG', 'struct jsr_conf {') +
            block('static struct jsr_pipeline_store g_jsr_pipelines;', '#else\n#define jsr_pipelines() VK_NULL_HANDLE'))


def source_tree(original, out):
    kit = prepare(original, out, policy=True)
    (kit / 'provider.h').write_text(provider())
    path = kit / 'reload-cases.h'
    body = path.read_text()
    helper = (HERE / 'fg-file.h').read_text()
    before = body[body.index('long cache_bytes()'):body.index('void check_policy(')]
    body = change(body, before, helper + '\n')
    body = change(body, 'empty shared cache and a shared cache', 'empty driver cache and a driver cache')
    body = change(body, 'g_vk={properties,lookup,', 'g_vk={cache_props,cache_driver,')
    body = change(body, 'mode?"1":"0"', 'mode?"fg":"0"')
    body = change(body, '''    if(mode==1)MUST(!mkdir("cache",0700));
    const long before=cache_bytes();''', '''    if(mode==1)MUST(!mkdir("cache",0700) || errno==EEXIST);
    MUST(access("cache/" JSR_PIPELINE_FILE,F_OK) && errno==ENOENT);
    const File original=inspect(is_turnip()),peer=inspect(!is_turnip());
    const long before=original.bytes;''')
    body = change(body, 'g_jsr_pipelines.loaded', 'g_jsr_fg_pipelines.loaded', 2)
    body = change(body, '''    MUST(bool(g_jsr_pipelines.cache)==(mode!=0) && jsr_pipelines()==g_jsr_pipelines.cache);
    MUST(!g_jsr_system_checked && !g_jsr_system_pipelines.tried);''', '''    MUST(bool(g_jsr_fg_pipelines.cache)==(mode!=0) && !jsr_pipelines());
    MUST(g_jsr_fg_checked==int(mode!=0) && !g_jsr_pipelines.tried);''')
    body = change(body, '    fg.reset();', '''    MUST(!jsr_pipelines() && !g_jsr_pipelines.tried);
    fg.reset();''')
    old = body[body.index('    MUST(!g_jsr_pipelines.cache'):body.index('\n}\n}\nint main(')]
    body = change(body, old, '''    MUST(!g_jsr_pipelines.cache && !g_jsr_fg_checked && !g_jsr_fg_pipelines.tried);
    verify_files(mode,original,peer,close.elapsed);''')
    path.write_text(body)
    return kit


def check(out, ndk, whole=False):
    from cache_report import digest
    from check_startup import measured_program
    from fg_report import MANIFEST, CENTER
    notes = {'fg-720': '19f9155d27b4e415dfe39040dfda705b7aa32c8e',
             'fg-1080': '57a8055ea18df9e75cf012803b29da100fdcd356'}
    manifest = HERE / 'fg.sha256'
    if whole:
        manifest = HERE / 'center.sha256'
        notes = {'fg-720': 'e2101ed6741ebe4ce65981e0999abf65213b436d',
                 'fg-1080': '6899499c00f82e8b43a4aea0a57d07d3b530d32f'}
    require(digest(manifest) == (CENTER if whole else MANIFEST), 'packet identity')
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
    for arg in ('export', 'dd', 'out'):
        parser.add_argument(arg, type=lambda p: Path(p).resolve())
    parser.add_argument('--ndk', type=lambda p: Path(p).resolve())
    parser.add_argument('--check', action='store_true', help='check the measured Android app')
    parser.add_argument('--whole', action='store_true', help='use the verified integer-center modules')
    args = parser.parse_args()
    if args.check and not args.ndk:
        parser.error('--check requires --ndk')
    original = control(args.export, args.out)
    kit = source_tree(original, args.out)
    # Keep both measurements on precisely the same first-renderer harness.
    # Only the linked ZeroFG library changes for the follow-up.
    if args.whole:
        from cache_probe import build, WHOLE
        require(build.tree_digest(args.export) == WHOLE, 'integer-center export')
    compile_shaders(args.export if args.whole else original, args.dd, args.out, kit, args.ndk)
    if args.check:
        check(args.out, args.ndk, args.whole)
