"""Stage one timing-only comparison using the exact earlier camera arm."""
import argparse
from pathlib import Path
import shutil

from available import change, protect, shorten
from pace import CLIP, FOLD_TREE, FOLD_MODULES, build, check_kit, link, require, signed

HOST = '05f7ad7063297ace64ff4b558b0163ab710babd00b15f49c3d767a953f216532'
ANDROID = '22e3e5b22361c2002b38350a4d7a58487372fe8483db98c690940b90ac4254ea'


def align(kit):
    # Exercise the guarded case on each driver with real fence feedback.
    # Wait only before seeding the transition train. Every issue time
    # and recorded completion remains a fresh monotonic observation.
    worker = kit / 'worker.h'
    worker.write_text(change(worker.read_text(), '        auto origin=Clock::now();', """        if(pass==4){
            const int64_t align=(issue_time()/period_ns+1)*period_ns+1250000;
            std::this_thread::sleep_until(Clock::time_point(std::chrono::nanoseconds(align)));
        }
        auto origin=Clock::now();
        if(pass==4){
            auto stamp=std::chrono::duration_cast<std::chrono::nanoseconds>(origin.time_since_epoch()).count();
            std::fprintf(stderr,"offset_ns=%lld\\n",static_cast<long long>(stamp%period_ns));
        }"""))


def make(adapter, prior, candidate, output, ndk=None, guard=False, aligned=False):
    require(not any(output.is_relative_to(d) for d in (adapter, prior, candidate)), 'separate directory')
    require(build.tree_digest(candidate / 'trial') == FOLD_TREE, 'different engine')
    signed(candidate / 'modules.json', FOLD_MODULES)
    signed(prior / 'arc-1080', ANDROID if ndk else HOST)
    signed(prior / 'clip-1080.gz', CLIP)
    template = check_kit(prior / 'kit')
    output.mkdir()
    kit = output / 'kit'
    shutil.copytree(prior / 'kit', kit)
    (kit / 'CMakeLists.txt').write_text(template)
    header = kit / 'trial.h'
    if aligned:
        align(kit)
        control = output / 'control'
        shutil.copytree(kit, control)
        flags = [f'-DADAPTER={control / "adapter.cpp"}', '-DEVEN_TEST=1']
        link(adapter, candidate, control, output, ndk, recipes={'current': ('arc', flags)})
    else:
        shutil.copy2(prior / 'arc-1080', output / 'current-1080')
    clock = protect if guard or aligned else shorten
    header.write_text(clock(header.read_text()))
    flags = [f'-DADAPTER={kit / "adapter.cpp"}', '-DEVEN_TEST=1']
    link(adapter, candidate, kit, output, ndk, recipes={'arc': ('arc', flags)})
    shutil.copy2(prior / 'clip-1080.gz', output / 'clip-1080.gz')
    for name in ('clip-1080.gz', 'current-1080', 'arc-1080', 'kit/trial.h'):
        print(name, build.digest(output / name))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('adapter', 'prior', 'candidate', 'output', '--ndk'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--guard', action='store_true')
    parser.add_argument('--aligned', action='store_true')
    make(**vars(parser.parse_args()))
