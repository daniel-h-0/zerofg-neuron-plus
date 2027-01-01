"""Capture the Kestrel training observations on the software Vulkan replay.

Only the training split of Sintel is read. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0. The instrumented program is for training only.
"""

import argparse
import hashlib
import json
import os
import tempfile
from pathlib import Path
from unittest.mock import patch

import finch_fit as finch
import kestrel_core as core
import numpy as np

pan, sub, v = finch.p, finch.sub, core.v
WIDTH = 32
CHANNELS = 44
STATIC = pan.STATIC
MOVING = pan.FRAMES - STATIC
CROP = 16
TILES = 192
PROFILE = Path(__file__).with_name("kestrel_fit.json")


def profile():
    data = json.loads(PROFILE.read_bytes())
    if data["format"] != "kestrel-fit-v2" or len(data["records"]) != 32:
        raise ValueError("invalid training record")
    return data


def order_digest(tiles):
    x = np.asarray(tiles)
    if (
        x.shape != (8, TILES)
        or x.dtype.kind not in "iu"
        or np.unique(x).size != x.size
        or not np.isin(x, finch.sk.tile_order()[210:420]).all()
    ):
        raise ValueError("incorrect training split")
    return hashlib.sha256(x.astype("<i4").tobytes()).hexdigest()


def validate(meta):
    # Toolchains and host launchers may differ. Validate exact input and
    # output pixels and every training tensor independently of ELF bytes.
    ref = profile()
    if order_digest(meta["tiles"]) != ref["order"]:
        raise ValueError("training patch selection changed")
    if len(meta["records"]) != 32:
        raise ValueError("incomplete training set")
    for i, (row, expected) in enumerate(
        zip(meta["records"], ref["records"], strict=True)
    ):
        if row != expected:
            raise ValueError(f"training observations changed at {i}")
    for key in ("probe", "worker"):
        if len(meta[key]) != 64 or not all(c in "0123456789abcdef" for c in meta[key]):
            raise ValueError("invalid program digest")
    return {key: meta[key] == ref[key] for key in ("probe", "worker")}


def instrument(output, files, *, oriented=False):
    comp = output / "compositor"
    (comp / v.PASS).write_text(files[v.PASS])
    finch.trace(output)
    files[v.PASS] = (comp / v.PASS).read_text()
    # On the integer route f is already the next request. Index the frame
    # being displayed, including the final drain. Clear every skipped store.
    write = "if (voted && rd_log) NEED(fwrite(rd_data, 1, rd_bytes, rd_log)==rd_bytes);"
    finch.patch(
        output / "temporal_bench/chain_replay.c",
        [
            ("40u * 40u * 112u;", f"{WIDTH}u * {WIDTH}u * {2 * CHANNELS}u;"),
            (
                write,
                f"""if (voted && rd_log && (answers ? owner : f)>={STATIC})
            NEED(fwrite(rd_data, 1, rd_bytes, rd_log)==rd_bytes);
        memset(rd_data, 0, rd_bytes);""",
            ),
        ],
    )
    f = core.FRAG
    key = '#include "zsr_temporal_weights.glsl"'
    src = core.once(
        files[f],
        key,
        key
        + """
    layout(set=0,binding=15,std430) writeonly buffer ZsrStats {uint words[];} zz_data;
    void zz_store(uint idx,vec4 x) {
        zz_data.words[idx]=packHalf2x16(x.xy);
        zz_data.words[idx+1u]=packHalf2x16(x.zw);
    }""",
    )
    gate = "response" if oriented else "detailGain"
    features = [
        f"vec4(arcGate,shown.x,range,{gate})",
        "loose",
        "tight",
        core.SAMPLES,
        "tap3",
        "tap4",
        "state0",
        "state1",
        "vec4(fract(a0),fract(a1))",
        "vec4(fract(a2),fract(a3))",
        "vec4(travel.xy, portion, state2.z)",
    ]
    if len(features) * 4 != CHANNELS:
        raise ValueError("incorrect descriptor width")
    stores = "\n".join(
        f"                    zz_store(idx+{2 * i}u,{x});"
        for i, x in enumerate(features)
    )
    tag = "    float band = smoothstep(.40,.432,area)"
    src = core.once(
        src,
        tag,
        f"""
    uvec2 rel=uvec2(gl_FragCoord.xy)-uvec2(192,36);
    uvec2 tile=rel/uvec2(96,84);
    uvec2 loc=rel%uvec2(96,84)-uvec2({48 - WIDTH // 2},{42 - WIDTH // 2});
    uint idx={CHANNELS // 2}u*((tile.x+16u*tile.y)*{WIDTH * WIDTH}u+loc.y*{WIDTH}u+loc.x);
    bool tracing=tile.x<16u && tile.y<12u && loc.x<{WIDTH}u && loc.y<{WIDTH}u;
    if (tracing) zz_store(idx,vec4(0.,0.,range,{gate}));
"""
        + tag,
    )
    src = core.once(
        src,
        core.ANCHOR,
        core.ANCHOR
        + f"""
            if (tracing) {{
{stores}
            }}
""",
    )
    files[f] = src


def stage(output, tools):
    files = core.baseline()
    if v.r.pins(files) != profile()["base"]:
        raise ValueError("changed training baseline")
    core.lark.stage(output, tools)
    instrument(output, files)
    hashes = v.compile_files("kestrel-probe", output / "compositor", tools, files)
    if hashes != profile()["shaders"]:
        raise ValueError("changed training program")
    return hashes


def training_tiles(images):
    sharp = finch.tiles(images)
    rest = np.setdiff1d(finch.sk.tile_order()[210:420].ravel(), sharp)
    np.random.default_rng(345259).shuffle(rest)
    return np.concatenate([sharp, rest[: 4 * TILES].reshape(4, TILES)])


def plan(i):
    if type(i) is not int or not 0 <= i < 32:
        raise ValueError("unknown training example")
    group, sheet = divmod(i, 8)
    step = (-1.25, 0.5) if group % 2 else (1.25, -0.5)
    return sheet, step, group >= 2, "worker" if (sheet + group // 2) % 2 else "gpu"


def capture(
    i, images, selected, exe, worker, *, sample=None, size=(1280, 720), positions=None
):
    sheet, step, area, route = plan(i) if sample is None else sample
    xy = (sub.positions if positions is None else positions)(step)
    mosaic = (
        images[selected[sheet], 0, 12:-12, :]
        .reshape(12, 16, 168, 192)
        .transpose(0, 2, 1, 3)
        .reshape(2016, 3072)
    )
    source = np.pad(mosaic, ((72, 72), (384, 384)), mode="symmetric")
    with tempfile.TemporaryDirectory() as name:
        path = Path(name)
        inputs = pan.paint(
            source,
            sheet,
            3,
            area,
            True,
            path,
            worker if route == "worker" else None,
            trajectory=xy,
            area=area,
            input_size=size,
        )
        trace = path / "capture"
        with patch.dict(os.environ, {"ZSR_READOUT": str(trace)}):
            phase = pan.run(exe, path, 3, True, route, input_size=size)
        raw = np.memmap(trace, mode="r", dtype="f2").reshape(
            MOVING, TILES, WIDTH, WIDTH, CHANNELS
        )
        out = np.memmap(path / "output", dtype="u1", mode="r").reshape(
            pan.FRAMES, 1080, 1920, 4
        )[STATIC:, ..., :3]
        anchor = np.floor(xy[STATIC:]).astype(int)
        center = np.floor(anchor.mean(0)).astype(int)
        traces = []
        targets = []
        displays = []

        def tiles(z):
            return pan.patches(z, 0).reshape(-1, 84, 96)[
                :, 42 - WIDTH // 2 : 42 + WIDTH // 2, 48 - WIDTH // 2 : 48 + WIDTH // 2
            ]

        for frame, ((x, y), (u, w)) in enumerate(
            zip(xy[STATIC:], anchor - center, strict=True)
        ):
            if max(abs(u), abs(w)) > (WIDTH - CROP) // 2:
                raise ValueError("trajectory outside training window")
            m = (WIDTH - CROP) // 2
            win = np.s_[:, m + w : m + w + CROP, m + u : m + u + CROP]
            targets.append(tiles(pan.sample(source, 2, 2, x * 2, y * 2))[win])
            displays.append(
                tiles(out[frame].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4"))[win]
            )
            traces.append(raw[frame][win])
        result = {
            k: np.stack(z, axis=1)
            for k, z in (("raw", traces), ("target", targets), ("out", displays))
        }
        if not np.isfinite(result["raw"]).all():
            raise ValueError("nonfinite probe features")
        record = {
            "inputs": inputs,
            "phase": phase,
            "picture": pan.digest(path / "output"),
            "digest": digest(result),
        }
        return result, record


def digest(data):
    h = hashlib.sha256()
    for name in ("raw", "target", "out"):
        h.update(data[name].tobytes())
    return h.hexdigest()


def collect(bank, exe, worker, folder):
    images = finch.sk.load(bank)
    ids = training_tiles(images)
    if order_digest(ids) != profile()["order"]:
        raise ValueError("unexpected training tiles")
    folder.mkdir()
    records = []
    for i in range(32):
        item, pin = capture(i, images, ids, exe, worker)
        records.append(pin)
        np.savez(folder / f"{i:02d}.npz", **item)
        print(i, pin["digest"], flush=True)
    meta = {
        "worker": pan.digest(worker),
        "probe": pan.digest(exe),
        "tiles": ids.tolist(),
        "records": records,
    }
    (folder / "probe.json").write_text(json.dumps(meta, sort_keys=True) + "\n")
    print("Matching executables", validate(meta))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    modes = ap.add_subparsers(required=True, dest="mode")
    build = modes.add_parser("stage")
    build.add_argument("output", type=Path)
    build.add_argument("--tools", type=Path, required=True)
    observe = modes.add_parser("collect")
    for opt in ("bank", "exe", "worker", "folder"):
        observe.add_argument(opt, type=Path)
    a = ap.parse_args()
    if a.mode == "stage":
        print(json.dumps(stage(a.output, a.tools), sort_keys=True))
    else:
        collect(a.bank, a.exe, a.worker, a.folder)
