"""One fixed chronological sequence for full-adapter x4 delivery and planner recovery."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import zlib

import cases
from worker import HERE, assemble, change, link, require

YAW = (-2.25, -1.25, -.5, .5, 1.375, 2.5, 3.25)
ROLL = (90, 50, 0, 0, -35, -5, 15)
HEIGHT = 1080
WIDTH = HEIGHT * 16 // 9
SIZE = 4 * WIDTH * HEIGHT


def generate(study, folder):
    cases.fixture(study)
    src = (study / 'turns/render.cpp').read_text()
    # Keep the central interval exactly equal to the signed 1080p yaw control.
    src = change(src, 'static void render(', 'static float angle;\nstatic void render(')
    src = change(src, 'roll * (time / float(W)),', 'roll * (time / float(W)) + angle / float(W),')
    tail = src[src.index('    // Send both observable'):]
    src = change(src, 'auto emit = [&](int k) {', 'auto emit = [&](float offset) {')
    src = change(src, 'k / float(gap) - .5f,', 'offset,')
    yaw = ','.join(f'{float(x)}f' for x in YAW)
    roll = ','.join(str(x) for x in ROLL)
    src = change(src, tail, '''    const float offsets[] = {''' + yaw + '''};
    const float spin[] = {''' + roll + '''};
    for(int interval=0; interval<6; ++interval) {
        for(int k=0; k<4; ++k) {
            auto mix=[&](const float* p){return p[interval]+(p[interval+1]-p[interval])*(k*.25f);};
            angle=mix(spin);
            emit(mix(offsets));
        }
    }
    angle=spin[6];
    emit(offsets[6]);
}
''')
    file = folder / 'sweep.cpp'
    file.write_text(src)
    program = file.with_suffix('')
    subprocess.run([os.environ.get('TURNS_CXX', 'g++'), '-std=c++17', '-O3', '-Wall', '-Wextra',
                    '-Werror', '-DRESIDENT_HEIGHT=1080', file, '-o', program], check=True)
    target = folder / 'clip-1080.gz'
    digest, frames = hashlib.sha256(), []
    with subprocess.Popen([program, '217', '96', '0', '0', '4'], stdout=subprocess.PIPE) as proc, \
            target.open('xb') as file, gzip.GzipFile('', 'wb', fileobj=file, compresslevel=2, mtime=0) as stream:
        for _ in range(25):
            raw = proc.stdout.read(SIZE)
            require(len(raw) == SIZE, 'short exposure')
            frames.append(f'{zlib.crc32(raw):08x}')
            digest.update(raw)
            stream.write(raw)
        require(not proc.stdout.read(1) and proc.wait() == 0, 'unexpected trailing frames')
    require(frames[8:13] == ['d5c2cad4', '63f3c84a', '164cf432', '2b18daee', '8fd2153e'], 'yaw anchor')
    receipt = dict(frames=frames, raw=digest.hexdigest(), source=hashlib.sha256(target.read_bytes()).hexdigest())
    (folder / 'sweep.json').write_text(json.dumps(receipt, indent=2) + '\n')


def prepare(study, dd, paired, out, existing):
    require(not any(out.is_relative_to(x) for x in (study, dd, paired, HERE.parents[1])), 'fresh external output')
    out.mkdir()
    kit = assemble(out, dd)
    src = (kit / 'kit.cc').read_text()
    src = change(src, 'Pic images[5]', 'Pic images[10]')
    src = change(src, 'for(int i=0;i<5;i++)', 'for(int i=0;i<10;i++)')
    src = change(src, 'if(i>=2)a.usage', 'if(i>=2 && i<5)a.usage')
    src = change(src, '    VkDeviceMemory result;', """    if(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        const auto bits=memory.memoryTypes[a.memoryTypeIndex].propertyFlags;
        std::fprintf(stderr,"staging_type=%u flags=%u cached=%d\\n",a.memoryTypeIndex,bits,
                     int(bool(bits & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)));
    }
    VkDeviceMemory result;""")
    (kit / 'kit.cc').write_text(src)
    shutil.copyfile(HERE / 'sweep.h', kit / 'worker.h')
    if existing:
        for name in ('clip-1080.gz', 'sweep.json'):
            shutil.copyfile(existing / name, out / name)
    else:
        generate(study, out)
    pins = json.loads((HERE / 'sweep.json').read_bytes())
    require((out / 'sweep.json').read_bytes() == (HERE / 'sweep.json').read_bytes(), 'angle or source drift')
    digest = hashlib.sha256((out / 'clip-1080.gz').read_bytes()).hexdigest()
    require(digest == pins['source'], 'changed source packet')
    return kit


def build(study, dd, paired, out, ndk, existing):
    kit = prepare(study, dd, paired, out, existing)
    link(dd, paired, kit, out, ndk)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('study', 'dd', 'paired', 'out', '--ndk', '--existing'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    build(**vars(parser.parse_args()))
