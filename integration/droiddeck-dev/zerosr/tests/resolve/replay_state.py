"""Verify frame validity in the host accumulator replay, including reacquisition."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
W, H, OW, OH = 641, 353, 960, 540
HW, HH = (W + 1) // 2, (H + 1) // 2
TILES = ((HW + 7) // 8) * ((HH + 7) // 8) * 32
STRIDE = TILES + HW * HH * 12
JITTER = ((-1, -3), (3, -1), (-3, 1), (1, 3))


def instrument(source):
    # Give CPU Vulkan enough time on its first submit. Poison only the host
    # staging buffer and change the real compositor setting during the replay.
    source = source.replace("VK_TRUE, 5000000000ull", "VK_TRUE, 60000000000ull")
    edits = {
        "    while (!drain) {": """    if (fstate) memset(believe, 0xa5, at[7]);
    while (!drain) {""",
        "        sim_ns += (uint64_t)ms * 1000000;": r"""        static int previous = -1;
        if (f != previous) sim_ns += (uint64_t)ms * 1000000;
        previous = f;
        if (getenv("REPLAY_STATE_SWITCH") && (f == 12 || f == 24)) {
            FILE *cfg = fopen(JSR_CONF_PATH, "a");
            NEED(cfg);
            fprintf(cfg, "\nmode=%d\n", f == 12 ? 2 : 1);
            NEED(fclose(cfg) == 0);
            g_jsr_last_poll_ns = 0;
            g_jsr_conf_size = -1;
        }""",
    }
    for original, modified in edits.items():
        if source.count(original) != 1:
            raise ValueError("unexpected replay source")
        source = source.replace(original, modified)
    return source


def chart(folder, ids):
    y, x = np.ogrid[:H, :W]
    frame = np.full((H, W, 4), 255, np.uint8)
    with (folder / "input").open("wb") as data, (folder / "labels").open("w") as labels:
        for f in ids:
            jx, jy = JITTER[f % 4]
            u, v = x - jx / 8 - .25 * f, y - jy / 8
            z = 125 + 57 * np.sin(.59 * u - .13 * v) + 41 * np.cos(.11 * u + .47 * v)
            frame[..., :3] = np.rint(z)[..., None]
            frame.tofile(data)
            print(f, f % 4, jx / 8, jy / 8, file=labels)


def replay(folder, exe, case, history):
    count = 38 if case == "switch" else 16
    ids = list(range(count))
    if case == "repaint":
        ids[12] = 11
    chart(folder, ids)
    env = os.environ.copy()
    env.pop("REPLAY_STATE_SWITCH", None)
    if case == "switch":
        env["REPLAY_STATE_SWITCH"] = "1"
    args = [exe, "input", "labels", "screen", f"size={W}x{H}", f"out={OW}x{OH}",
            "temporal=" + str(int(case != "spatial")), "grid=any", "mode=1", "sharp=0.2", "post_motion=1"]
    trace = case != "control"
    if trace:
        args.append("state=state")
        if case != "drop":
            args.append("evidence=1")
    history = history and trace and case not in ("drop", "spatial")
    if history:
        args.append("history=history")
    if case == "drop":
        args.append("drop=12")
    proc = subprocess.run(args, cwd=folder, env=env, text=True, capture_output=True)
    if proc.returncode or re.search(r"VUID-|SYNC-HAZARD|Validation Error", proc.stdout + proc.stderr):
        raise RuntimeError(proc.stderr[-1200:] + proc.stdout[-300:])
    picture = (folder / "screen").read_bytes()
    if len(picture) != count * OW * OH * 4:
        raise ValueError("missing output frames")
    meta = [list(map(int, line.split()[1:])) for line in proc.stderr.splitlines() if line.startswith("state_frame ")]
    if not trace:
        if meta:
            raise ValueError("unexpected metadata without a state capture")
        return picture
    if len(meta) != count or any(len(r) != 7 for r in meta):
        raise ValueError("incorrect state metadata length")
    state = np.fromfile(folder / "state", np.uint8).reshape(count, STRIDE)
    votes = iter(proc.stdout.splitlines())
    posts = [int(r.split()[1]) for r in proc.stderr.splitlines() if r.startswith("post_evidence ")]
    used = [r[1] for r in meta if r[6]]
    if posts != ([] if case == "drop" else used):
        raise ValueError("post evidence includes a stale draw")
    if re.findall(r"^post_motion_sources=([0-9]+)$", proc.stderr, re.M) != [str(len(used))]:
        raise ValueError("post draw count differs from the compositor")
    for i, row in enumerate(meta):
        index, f, pid, submit, vote, pair, post = row
        if (index, f, pid) != (i, ids[i], ids[i] % 4) or not (0 <= post <= pair <= vote <= submit <= 1):
            raise ValueError(f"invalid state flags at {i}: {row}")
        if submit:
            fields = next(votes).split()
            if list(map(int, fields[:2])) != [f, pid] or len(fields) != 5 + 3 * vote:
                raise ValueError(f"incorrect vote association at {i}")
        if not vote and state[i].any():
            raise ValueError(f"state present without new draw at {i}")
        if not pair and state[i, :TILES].any():
            raise ValueError(f"motion tiles without a predecessor at {i}")
        if vote and not state[i, TILES:].any():
            raise ValueError(f"missing half-resolution data at {i}")
        if submit != (case != "drop" or i != 12):
            raise ValueError(f"submission indexing error at {i}")
    if next(votes, None) is not None:
        raise ValueError("unexpected extra submission")
    if history and (folder / "history").stat().st_size != sum(r[4] for r in meta) * OW * OH * 4:
        raise ValueError("history count differs from fresh vote count")
    if case in ("steady", "switch"):
        starts = (7, 19, 31) if case == "switch" else (7,)
        stops = (12, 24, 38) if case == "switch" else (16,)
        for i, row in enumerate(meta):
            active = [a for a, b in zip(starts, stops) if a <= i < b]
            age = i - active[0] if active else -1
            if row[4:] != [int(age >= 0), int(age > 0), int(age >= 3 and active[0] != 19)]:
                raise ValueError(f"incorrect fresh state after lock change at {i}: {row}")
        if not state[8:12, :TILES].any():
            raise ValueError("no motion in moving chart")
    if case in ("drop", "repaint") and (not meta[11][6] or any(meta[12][4:])):
        raise ValueError(f"repeated source exposed an old vote {meta[11:13]}")
    if case == "drop":
        image = np.frombuffer(picture, np.uint8).reshape(count, -1)
        if not np.array_equal(image[11], image[12]):
            raise ValueError("drop did not preserve the previous display")
    if case == "spatial" and any(r[4] for r in meta):
        raise ValueError("spatial run contains a phase vote")
    print(case, count, "records", sum(r[4] for r in meta), "new votes", len(used), "post draws", flush=True)
    return picture


def run(cpp):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        bench = root / "temporal_bench"
        bench.mkdir()
        for name in ("compositor", "npu_sr"):
            (root / name).symlink_to(ROOT / name, target_is_directory=True)
        shutil.copy(ROOT / "temporal_bench/build_chain.sh", bench)
        source = (ROOT / "temporal_bench/chain_replay.c").read_text()
        (bench / "chain_replay.c").write_text(instrument(source))
        exe = root / "replay"
        subprocess.run(["sh", bench / "build_chain.sh", cpp, exe],
                       env=dict(os.environ, ZERO_POST_MOTION="1", LIVE_REPLAY="0", REPLAY_DRIVER="0"), check=True)
        for case in ("control", "steady", "repaint", "drop", "spatial", "switch"):
            with tempfile.TemporaryDirectory(dir=root) as folder:
                picture = replay(Path(folder), exe, case, "history=FILE" in source)
            if case == "control":
                baseline = picture
            if case == "steady" and picture != baseline:
                raise ValueError("state readback changed display pixels")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("cpp", type=Path, help="patched DroidDeck app/src/main/cpp")
    run(cli.parse_args().cpp.resolve())
