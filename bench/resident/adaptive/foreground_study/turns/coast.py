"""Score hidden exposures on one fixed chronology at three cadences."""
import argparse
import csv
import hashlib
import struct
import subprocess
import zlib
from pathlib import Path

PINS = {
    "clear": ("cbd0cfc8bedf02cd9acb98b99c2d55c75c4977e5b012d97bc9aebba6d8963498",
              "145ea43d026de06789e3453506378e8ea15b83e66d7881aa03289ea6a2224eb5"),
    "block": ("b403921aeb8513d23a09bfb387bf9dfe6d6144c4f9e652be4b1c025df08158da",
              "49312b15cad3a420f0fc5b39b1250f683a5a605ca1e775d75a88c0e4f458e0c5"),
    "slats": ("f01837857d02c014419a49e8c061a934eefee16b987babd9faaeaf557d44353a",
              "4b2472278bb98530ae93e2b2562d627a20090abb71e40f86f8395de5bb2dc302"),
    "rails": ("b8bd1afdad0619bf660c3ef546be22b0433c358bb7e8346e9ab65e9ab32e7352",
              "03693ff35dd031e8a92db765d61893426f8c844868538f7755c674454d2d5efd"),
}
STATE = ("flags valid continuous guide twist shape accelerated depth reliable ratio relative "
         "crc_a crc_b p0 p1 p2 p3 p4 p5 p6 p7").split()
METRICS = "rgb severe temporal flicker gradient edges".split()
COLUMNS = ("scene height clock pair gap fps slot elapsed_ns left right phase tick crc_pred "
           "crc_truth sha_pred").split()


def sha(data):
    return hashlib.sha256(data).hexdigest()


def crc(data):
    return f"{zlib.crc32(data):08x}"


def frames(renderer, height, scene):
    raw = subprocess.check_output([renderer.with_name(renderer.name + "-" + scene)])
    size = height * (height * 16 // 9) * 4
    if len(raw) != 25*size or sha(raw) != PINS[scene][(720, 1080).index(height)]:
        raise ValueError("Wrong sequence or renderer arithmetic")
    return [memoryview(raw)[i:i+size] for i in range(0, len(raw), size)]


def pairs():
    index = 0
    for gap in (2, 3, 4):
        for slot in range(24 // gap):
            left = slot*gap
            yield dict(pair=f"pair_{index}_{gap}", gap=gap, fps=120//gap, slot=slot,
                       left=left, right=left+gap)
            index += 1


def ask(proc, fields):
    return dict(zip(fields, proc.stdout.readline().decode("ascii").strip().split(","), strict=True))


def score(generator, scorer, images, scene, height, clock):
    for pair in pairs():
        slot, gap, fps = (pair[k] for k in ("slot", "gap", "fps"))
        time = (1_000_000_000 + fps // 2) // fps if clock else 0
        left, right = (images[pair[k]] for k in ("left", "right"))
        generator.stdin.write(struct.pack("<3I", slot, gap, time))
        if not slot:
            generator.stdin.write(left)
        generator.stdin.write(right)
        generator.stdin.flush()
        state = ask(generator, STATE)
        if (crc(left), crc(right)) != (state["crc_a"], state["crc_b"]):
            raise ValueError("Wrong endpoints")
        scorer.stdin.write(bytes([gap]))
        for phase in range(1, gap):
            tick = pair["left"]+phase
            pred = generator.stdout.read(len(left))
            if len(pred) != len(left):
                raise ValueError("Truncated output")
            if int(state["flags"]) & 8 and pred != (left if 2*phase <= gap else right):
                raise ValueError("Cut did not select nearer endpoint")
            truth = images[tick]
            scorer.stdin.write(pred)
            scorer.stdin.write(truth)
            scorer.stdin.flush()
            yield dict(scene=scene, height=height, clock=int(clock), **pair, elapsed_ns=time,
                       phase=phase, tick=tick, crc_pred=crc(pred), crc_truth=crc(truth),
                       sha_pred=sha(pred), **state, **ask(scorer, METRICS))


def run(directory, output, scenes, clocks, heights):
    with output.open("x", newline="") as stream:
        table = csv.DictWriter(stream, fieldnames=COLUMNS+STATE+METRICS)
        table.writeheader()
        for height in heights:
            def launch(name):
                exe = directory/f"{name}-{height}"
                return subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
            with launch("generate") as solver, launch("coast-score") as scorer:
                for scene in scenes:
                    images = frames(directory/f"coast-{height}", height, scene)
                    for clock in clocks:
                        table.writerows(score(solver, scorer, images, scene, height, clock))
                        print(scene, height, clock, flush=True)
                    del images
                for proc in solver, scorer:
                    proc.stdin.close()
                    if proc.stdout.read() or proc.wait():
                        raise RuntimeError("Replay failed")
    print(sha(output.read_bytes()), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tools", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--scenes", nargs="+", choices=PINS, default=list(PINS))
    parser.add_argument("--clocks", nargs="+", choices=(0, 1), type=int, default=(0, 1))
    parser.add_argument("--heights", nargs="+", choices=(720, 1080), type=int, default=(720, 1080))
    args = parser.parse_args()
    run(args.tools.resolve(), args.output, args.scenes, args.clocks, args.heights)
