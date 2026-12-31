"""Reproduce the Finch fit with the staged Cove replay on a software Vulkan host.

Sintel © Blender Foundation | www.sintel.org | CC BY 3.0.
Only training patches are loaded. The probe cannot be used as a release build.
"""

import argparse
import json
import os
import tempfile
from pathlib import Path
from unittest.mock import patch as mock

import numpy as np
import recurrent_finch as finch
import recurrent_skip as sk
import recurrent_subpixel as sub

p = sk.pan
v = finch.flint.base


def patch(f, pairs):
    s = f.read_text()
    for old, new in pairs:
        if s.count(old) != 1:
            raise ValueError((f, old, s.count(old)))
        s = s.replace(old, new)
    f.write_text(s)


def trace(tmp):
    d = tmp / "compositor"
    patch(
        d / "jsr_acc.h",
        [
            (
                "VkDescriptorSetLayoutBinding b[ACC_POST_TAPS];",
                """VkDescriptorSetLayoutBinding b[ACC_POST_TAPS+1];
    b[g_acc_prog.taps]=(VkDescriptorSetLayoutBinding){15, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};""",
            ),
            (
                ".bindingCount = (uint32_t)g_acc_prog.taps,",
                ".bindingCount = 1 + (uint32_t)g_acc_prog.taps,",
            ),
            (
                "VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * (uint32_t)g_acc_prog.taps};",
                """VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * (uint32_t)g_acc_prog.taps}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets}};""",
            ),
            (
                ".poolSizeCount = 1, .pPoolSizes = &ps",
                ".poolSizeCount = 2, .pPoolSizes = ps",
            ),
            (
                "static int jsr_acc_set(",
                "static VkBuffer readout_buffer;\nstatic int jsr_acc_set(",
            ),
            (
                "    g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);",
                """    g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    VkDescriptorBufferInfo db={readout_buffer, 0, VK_WHOLE_SIZE};
    w=(VkWriteDescriptorSet){.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet=*ds, .dstBinding=15,
        .descriptorCount=1, .descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo=&db};
    if (!readout_buffer) return 0;
    g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);""",
            ),
        ],
    )
    patch(
        tmp / "temporal_bench/chain_replay.c",
        [
            (
                ".shaderStorageImageExtendedFormats = VK_TRUE",
                ".fragmentStoresAndAtomics = VK_TRUE, .shaderStorageImageExtendedFormats = VK_TRUE",
            ),
            (
                "    VkBuffer hb = VK_NULL_HANDLE;",
                """    NEED(out == 1920*1080*4);
    FILE *rd_log = NULL; if (getenv("ZSR_READOUT")) NEED(rd_log = fopen(getenv("ZSR_READOUT"), "wbx"));
    size_t rd_bytes = 192u * 40u * 40u * 112u;
    VkDeviceMemory rd_mem;
    uint8_t *rd_data = host_buffer(rd_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &readout_buffer, &rd_mem);
    NEED(rd_data);
    memset(rd_data, 0, rd_bytes);
    VkBuffer hb = VK_NULL_HANDLE;""",
            ),
            (
                ".srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT",
                ".srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT",
            ),
            (
                "vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,",
                "vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,",
            ),
            (
                "        if (voted && history) NEED(fwrite(saved,",
                """        if (voted && rd_log) NEED(fwrite(rd_data, 1, rd_bytes, rd_log)==rd_bytes);
        if (voted && history) NEED(fwrite(saved,""",
            ),
            (
                "    if (history) release_mapped_buffer(hb, hm);",
                """    if (rd_log) NEED(!ferror(rd_log) && fclose(rd_log)==0);
    release_mapped_buffer(readout_buffer, rd_mem);
    if (history) release_mapped_buffer(hb, hm);""",
            ),
        ],
    )


def stage(output, tools, *, direction=False):
    """Instrument Cove in a private replay directory. Reserve one SSBO binding."""
    finch.cove.stage(output, tools)
    trace(output)
    c = output / "compositor"
    if direction:
        import finch_direction

        files = finch_direction.sources()
    else:
        files = finch.cove.sources(finch.cove.profile())
    files[v.PASS] = (c / v.PASS).read_text()
    f = files[v.r.FRAGMENT].replace(
        '#include "zsr_temporal_weights.glsl"',
        """#include "zsr_temporal_weights.glsl"
    layout(set=0,binding=15,std430) writeonly buffer ZsrStats {uint words[];} zz_data;
    void zz_store(uint idx, vec4 x) {
      zz_data.words[idx]=packHalf2x16(x.xy);
      zz_data.words[idx+1u]=packHalf2x16(x.zw);
    }""",
    )
    a = finch.ANCHOR
    files[v.r.FRAGMENT] = v.r.once(
        f,
        a,
        a
        + "\n"
        + """
        uvec2 rel = uvec2(gl_FragCoord.xy)-uvec2(192,36);
        uvec2 tile = rel / uvec2(96,84), loc = rel % uvec2(96,84) - uvec2(28,22);
        if (tile.x<16u && tile.y<12u && loc.x<40u && loc.y<40u){
        uint idx=28u*((tile.x+16u*tile.y)*1600u+loc.y*40u+loc.x);
        zz_store(idx,vec4(arcGate,shown.x,range,travel.z));
        zz_store(idx+2u,tap0);
        zz_store(idx+4u,tap1);
        zz_store(idx+6u,tap2);
        zz_store(idx+8u,tap3);
        zz_store(idx+10u,tap4);
        zz_store(idx+12u,tap5);
        zz_store(idx+14u,state0);
        zz_store(idx+16u,state1);
        zz_store(idx+18u,state2);
        zz_store(idx+20u,loose);
        zz_store(idx+22u,vote);
        zz_store(idx+24u,vec4(travel.xy,pc.cfg.w,travel.w));
        zz_store(idx+26u,vec4(move,pc.jit.xy));}""",
    )
    if direction:
        # Record only fresh samples, with the true gate. Keep the fitted basis
        # but disable its final correction for a zero-detail reference.
        files[v.r.FRAGMENT] = v.r.once(
            files[v.r.FRAGMENT],
            "vec4(arcGate,shown.x",
            "vec4(arcGate*detailGain,shown.x",
        )
        files[v.r.FRAGMENT] = v.r.once(
            files[v.r.FRAGMENT], "0.47 * detail", "0.0 * detail"
        )
        write = (
            "if (voted && rd_log) NEED(fwrite(rd_data, 1, rd_bytes, rd_log)==rd_bytes);"
        )
        patch(
            output / "temporal_bench/chain_replay.c",
            [(write, write + "\n        memset(rd_data, 0, rd_bytes);")],
        )
    v.compile_files("wren-probe" if direction else "finch-probe", c, tools, files)


def tiles(imgs):
    # Rank the 2,520 candidates by high frequency energy. Shuffle the top 768.
    order = sk.tile_order()[210:420].ravel()
    energy = []
    for ids in np.split(order, 21):
        tile = imgs[ids, 0].astype("f4").reshape(-1, 96, 2, 96, 2).mean((2, 4))
        fine = tile[:, 1:-1, 1:-1] - 0.25 * (
            tile[:, 2:, 1:-1]
            + tile[:, :-2, 1:-1]
            + tile[:, 1:-1, 2:]
            + tile[:, 1:-1, :-2]
        )
        energy.extend(fine.std((1, 2)))
    ids = order[np.argsort(-np.array(energy))[:768]]
    np.random.default_rng(862511).shuffle(ids)
    return ids.reshape(4, 192)


def capture(j, imgs, selected, exe, worker, *, direction=False):
    step = [
        (1.25, -0.5),
        (-1.25, 0.5),
        (-1.25, 0.5),
        (1.25, -0.5),
        (1.25, -0.75),
        (-1.25, 0.75),
        (-1.25, 0.5),
        (1.25, -0.5),
    ][j % 8]
    cov = j >= 8
    xy = sub.positions(step)
    ids = selected[j % 4]
    idx = (
        imgs[ids, 0, 12:-12, :]
        .reshape(12, 16, 168, 192)
        .transpose(0, 2, 1, 3)
        .reshape(2016, 3072)
    )
    img = np.pad(idx, ((72, 72), (384, 384)), mode="symmetric")
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        p.paint(img, j, 3, cov, True, path, worker, trajectory=xy)
        with mock.dict(os.environ, {"ZSR_READOUT": str(path / "dump")}):
            phase = p.run(
                exe, path, 3, True, "gpu" if j % 2 == 0 else "worker", history=True
            )
        if phase != "0" * 25:
            raise ValueError("unexpected projection slip")
        raw = np.memmap(
            path / "dump", dtype="f2", mode="r", shape=(25, 192, 40, 40, 56)
        )[-12:]
        out = np.memmap(
            path / "output", dtype="u1", mode="r", shape=(32, 1080, 1920, 4)
        )[-12:, ..., :3]
        pos = np.floor(xy[-12:]).astype(int)
        off = np.floor(pos.mean(0)).astype(int)

        def cut(arr, x, y):
            return arr[:, 12 + y : 28 + y, 12 + x : 28 + x]

        targets = []
        tr = []
        display = []
        for f, ((x, y), (u, v)) in enumerate(zip(xy[-12:], pos - off)):
            target = p.patches(p.sample(img, 2, 2, x * 2, y * 2), 0).reshape(
                -1, 84, 96
            )[:, 22:62, 28:68]
            luma = (
                out[f].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4")
                if direction
                else out[f, ..., 0]
            )
            obs = p.patches(luma, 0).reshape(-1, 84, 96)[:, 22:62, 28:68]
            targets.append(cut(target, u, v))
            display.append(cut(obs, u, v))
            tr.append(cut(raw[f], u, v))
        raw, out, target = [np.stack(t, axis=1) for t in [tr, display, targets]]
        return {
            "raw": raw,
            "out": out,
            "target": target,
            "step": np.array(step),
            "pos": pos,
        }


def boxes(z):
    return z[..., 2:-2, 2:-2, :]


def lap(z):
    return z[..., 1:-1, 1:-1, :] - 0.25 * (
        z[..., :-2, 1:-1, :]
        + z[..., 2:, 1:-1, :]
        + z[..., 1:-1, :-2, :]
        + z[..., 1:-1, 2:, :]
    )


def adj(z, pos, step):
    a = z[:, :-1]
    for ax, h in enumerate(step):
        t = (h - np.diff(pos[:, ax])).astype("f4")
        b = np.roll(a, 1, 3 - ax)
        c = np.roll(a, -1, 3 - ax)
        a = (
            a
            + (b - a) * t.clip(0)[None, :, None, None, None]
            + (c - a) * (-t).clip(0)[None, :, None, None, None]
        )
    return z[:, 1:] - a


def sm(a, b, x):
    u = np.clip((x - a) / (b - a), 0, 1)
    return u * u * (3 - 2 * u)


def gram(z, *, direction=False):
    """Form one matrix for each of image, adjacent, cycle and high-pass error.

    The direction probe reads the exact gate and resets every frame.
    The original readout holds the last observation at each screen location. Reject
    observations inconsistent with current display luma. Fit with soft gates.
    The staged shader independently requires two motion observations.
    """
    raw = z["raw"].astype("f4")
    if not np.isfinite(raw).all():
        raise ValueError("nonfinite readout")
    y = z["target"].astype("f4")
    out = z["out"].astype("f4")
    base = raw[..., 4:28]
    ctx = raw[..., 28:40]
    if direction:
        gate = raw[..., 0].copy()
    else:
        speed = np.abs(raw[..., 48:50])
        gate = (
            raw[..., 0] * sm(0.86, 1.17, speed.max(-1)) * sm(0.13, 0.34, speed.min(-1))
        )
        gate[abs(raw[..., 1] * 255 - out) > 9] = 0
    base *= 255.0 * gate[..., None]

    def moments(s):
        X = (base[s, ..., None] * ctx[s, ..., None, :]).reshape(*y[s].shape, -1)
        V = np.concatenate([X, (out - y)[s, ..., None], y[s, ..., None]], axis=-1)

        def cov(z):
            a = boxes(z).reshape(-1, z.shape[-1])
            return (a.T @ a) / len(a)

        return np.stack(
            [
                cov(plane)
                for plane in (
                    V,
                    adj(V, z["pos"], z["step"]),
                    V[:, 4:] - V[:, :-4],
                    lap(V),
                )
            ]
        )

    G = np.mean([moments(slice(j, j + 24)) for j in range(0, len(base), 24)], axis=0)
    if not np.isfinite(G).all():
        raise ValueError("nonfinite moments")
    return G


def fit(g):
    """Fit a rank-two predictor from eight groups of four error statistics.

    Each Gram matrix has 288 tap/state products, the error and the target.
    The quadratic form gives the change in MSE for a proposed correction.
    Only the first two groups receive an explicit sharp contrast reward.
    """

    w, rank, ridge = 5, 2, 0.002
    if (
        g.shape != (8, 4, 290, 290)
        or not np.isfinite(g).all()
        or (g[:, 3, -1, -1] <= 0).any()
    ):
        raise ValueError("invalid moments")
    from scipy.optimize import minimize

    n = 288
    G = (g / np.maximum(g[:, :, -2, -2, None, None], 0.04)).reshape(-1, 290, 290)
    W = G[:, :n, :n].copy()
    t = G[:, :n, -2].copy()
    corr = g[:, 3, -1, :n] / g[:, 3, -1, -1, None]
    c = corr[:2].mean(0)
    # Penalize missing the per-group improvement targets, especially cycle error.
    rates = np.tile([4.0, 12.0, 45.0, 4.0], (len(g), 1)).ravel()
    caps = np.tile([-0.006, -0.008, -0.022, -0.004], (len(g), 1)).ravel()
    b = np.tile([1.0, 1.4, 3.0, 1.1], (len(g), 1)).ravel() / len(g)
    mat = np.tensordot(b, W, 1) + ridge * np.eye(n)
    full = np.linalg.solve(mat, w * 0.5 * c - b @ t)
    # Initialize with the leading factors of the unconstrained ridge solution.
    u, s, v = np.linalg.svd(full.reshape(24, 12), full_matrices=False)
    init = np.r_[
        (u[:, :rank] * np.sqrt(s[:rank])).ravel(),
        (np.sqrt(s[:rank, None]) * v[:rank]).ravel(),
    ]

    def fun(z):
        left = z[: 24 * rank].reshape(24, rank)
        right = z[24 * rank :].reshape(rank, 12)
        x = (left @ right).ravel()
        q = W @ x
        change = (q + 2 * t) @ x
        slack = np.maximum(change - caps, 0.0)
        val = b @ change - w * c @ x + rates @ (slack**2) + ridge * x @ x
        grad = (
            (b + 2 * rates * slack) @ (2 * (q + t)) - w * c + 2 * ridge * x
        ).reshape(24, 12)
        return val, np.r_[(grad @ right.T).ravel(), (left.T @ grad).ravel()]

    opt = minimize(
        fun,
        init,
        jac=True,
        method="L-BFGS-B",
        options={"ftol": 1.0e-10, "maxiter": 450},
    )

    if not np.isfinite(opt.fun) or not (opt.success or opt.nit == 450):
        raise ValueError(opt.message)
    return {
        "left": opt.x[:48].reshape(24, 2).tolist(),
        "right": opt.x[48:].reshape(2, 12).tolist(),
    }


def groups(folder):
    g = np.array(
        [np.load(folder / f"g{i}.npy", allow_pickle=False) for i in range(16)],
        dtype="f8",
    )
    # Keep the repeated batches. They weight the primary motion in both directions.
    ids = [[0, 3, 7], [1, 2, 6], [4], [5]]
    return np.stack([g[np.array(a) + b].mean(0) for b in [0, 8] for a in ids])


def main(*, direction=False, trainer=fit, model=finch, description=__doc__):
    parser = argparse.ArgumentParser(description=description)
    cmd = parser.add_subparsers(dest="action", required=True)
    probe = cmd.add_parser("stage")
    probe.add_argument("output", type=Path)
    probe.add_argument("--tools", type=Path, required=True)
    draw = cmd.add_parser("capture")
    for k in ["bank", "worker", "probe", "folder"]:
        draw.add_argument(k, type=Path)
    draw.add_argument("index", nargs="*", type=int)
    train = cmd.add_parser("fit")
    train.add_argument("folder", type=Path)
    train.add_argument("output", type=Path)
    a = parser.parse_args()
    if a.action == "stage":
        stage(a.output, a.tools, direction=direction)
    elif a.action == "capture":
        jobs = a.index or list(range(16))
        if len(set(jobs)) != len(jobs) or any(i not in range(16) for i in jobs):
            parser.error("expected distinct indices 0..15")
        a.folder.mkdir(exist_ok=True)
        imgs = sk.load(a.bank)
        selected = tiles(imgs)
        for j in jobs:
            G = gram(
                capture(j, imgs, selected, a.probe, a.worker, direction=direction),
                direction=direction,
            )
            with (a.folder / f"g{j}.npy").open("xb") as f:
                np.save(f, G)
    else:
        weights = trainer(groups(a.folder))
        print(
            "Matches pinned projection",
            finch.project(weights) == finch.project(model.profile()["weights"]),
        )
        with a.output.open("x") as f:
            json.dump(weights, f, allow_nan=False)


if __name__ == "__main__":
    main()
