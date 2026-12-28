"""Export Astra's ZeroSR Grid15/Grid15Lite/Grid20/Grid20Lite weights into a single
256-byte-aligned UBO blob header (grid_weights.h) for DroidDeck's effects_chain.c,
and verify exact numerical equivalence against direct15/grid.py (both fp32 and fp16).
Outside the workspace, name a folder with grid.py and the four models as the only argument.
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path
import numpy as np

WS = Path(__file__).resolve().parents[4]
# The argument is this script's only when it runs as one: comparison/padding/audit.py imports it with its own.
DIRECT15 = Path(sys.argv[1]).resolve() if __name__ == "__main__" and len(sys.argv) > 1 else WS / "tools/thor-npu/ideas/neural_upscale/direct15"
sys.path.insert(0, str(DIRECT15))
import grid  # noqa: E402

ALIGN = 256


def pad256(buf: bytearray) -> None:
    rem = len(buf) % ALIGN
    if rem:
        buf.extend(b"\x00" * (ALIGN - rem))


def pack_first(w0: np.ndarray, s0: np.ndarray) -> bytes:
    """GridFirstUBO: vec4 slopes[2], vec4 w[9][2] -> 320 bytes."""
    # w0: (8, 1, 3, 3) OIHW; s0: (8,)
    assert w0.shape == (8, 1, 3, 3) and s0.shape == (8,)
    arr = np.zeros((2 + 18, 4), dtype=np.float32)
    arr[0] = s0[0:4]
    arr[1] = s0[4:8]
    for dy in range(3):
        for dx in range(3):
            t = dy * 3 + dx
            arr[2 + t * 2 + 0] = w0[0:4, 0, dy, dx]
            arr[2 + t * 2 + 1] = w0[4:8, 0, dy, dx]
    return arr.tobytes()


def pack_hidden(wk: np.ndarray, sk: np.ndarray) -> bytes:
    """GridHiddenUBO: vec4 slopes[2], mat4 m00[9], m01[9], m10[9], m11[9] -> 2336 bytes.
    In GLSL std140, mat4 is stored column-major: col c holds outputs[0..3] for input c.
    """
    assert wk.shape == (8, 8, 3, 3) and sk.shape == (8,)
    out = bytearray()
    out.extend(sk.astype(np.float32).tobytes())  # 8 floats = 2 vec4s
    for ob, ib in [(0, 0), (0, 4), (4, 0), (4, 4)]:
        for dy in range(3):
            for dx in range(3):
                # 4x4 block M[o, i] = wk[ob+o, ib+i, dy, dx]
                # Column-major => transpose so col i is contiguous 4 floats (o=0..3)
                block = wk[ob : ob + 4, ib : ib + 4, dy, dx]  # (4_out, 4_in)
                out.extend(np.ascontiguousarray(block.T, dtype=np.float32).tobytes())
    assert len(out) == (2 * 16 + 36 * 64)
    return bytes(out)


def pack_head(wlast: np.ndarray, side: int) -> bytes:
    """GridHeadUBO: vec4 w[9][16][2] -> 9*16*2*16 = 4608 bytes (handles both 3:2 and 2:1).
    w[phase][t][0] = weights for f0 (ch 0..3), w[phase][t][1] = weights for f1 (ch 4..7).
    For side==3 (3:2): 9 phases, 4x4 taps (t = dy*4 + dx).
    For side==4 (2:1): 4 phases, 3x3 taps stored in t = dy*3 + dx (0..8).
    """
    arr = np.zeros((9, 16, 2, 4), dtype=np.float32)
    if side == 3:
        assert wlast.shape == (9, 8, 4, 4)
        for ph in range(9):
            for dy in range(4):
                for dx in range(4):
                    t = dy * 4 + dx
                    arr[ph, t, 0] = wlast[ph, 0:4, dy, dx]
                    arr[ph, t, 1] = wlast[ph, 4:8, dy, dx]
    else:
        assert wlast.shape == (4, 8, 3, 3)
        for ph in range(4):
            for dy in range(3):
                for dx in range(3):
                    t = dy * 3 + dx
                    arr[ph, t, 0] = wlast[ph, 0:4, dy, dx]
                    arr[ph, t, 1] = wlast[ph, 4:8, dy, dx]
    assert arr.nbytes == 4608
    return arr.tobytes()


def sim_packed(rgb: np.ndarray, side: int, first_b: bytes, hiddens_b: list[bytes], head_b: bytes, use_fp16: bool) -> np.ndarray:
    """Simulate our exact GLSL shader math (including fp16 RGBA16F ping-pong) directly from packed UBO bytes."""
    h, w = rgb.shape[:2]
    src = rgb.astype(np.float32)
    luma_w = np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)

    # Layer 0 (grid_first.frag)
    u0 = np.frombuffer(first_b, dtype=np.float32).reshape(20, 4)
    s0 = np.concatenate([u0[0], u0[1]])
    pad_s = np.pad(src, ((1, 1), (1, 1), (0, 0)), mode="edge")
    center = src
    f = np.zeros((h, w, 8), dtype=np.float32)
    for dy in range(3):
        for dx in range(3):
            if dx == 1 and dy == 1:
                continue
            t = dy * 3 + dx
            dl = (pad_s[dy : dy + h, dx : dx + w] - center) @ luma_w
            wt = np.concatenate([u0[2 + t * 2], u0[2 + t * 2 + 1]])
            f += dl[..., None] * wt[None, None, :]
    f = np.maximum(f, 0.0) + np.minimum(f, 0.0) * s0[None, None, :]
    if use_fp16:
        f = f.astype(np.float16).astype(np.float32)

    # Hidden layers (grid_hidden.frag)
    for hb in hiddens_b:
        sl = np.frombuffer(hb[:32], dtype=np.float32)
        mats = np.frombuffer(hb[32:], dtype=np.float32).reshape(4, 9, 4, 4)  # (blk, t, col_in, row_out)
        pf = np.pad(f, ((1, 1), (1, 1), (0, 0)), mode="edge")
        out0 = np.zeros((h, w, 4), dtype=np.float32)
        out1 = np.zeros((h, w, 4), dtype=np.float32)
        for dy in range(3):
            for dx in range(3):
                t = dy * 3 + dx
                v0 = pf[dy : dy + h, dx : dx + w, 0:4]
                v1 = pf[dy : dy + h, dx : dx + w, 4:8]
                # GLSL mat4 * vec4 => sum_i col[i] * v[i] = v @ mats[blk, t]
                out0 += v0 @ mats[0, t] + v1 @ mats[1, t]
                out1 += v0 @ mats[2, t] + v1 @ mats[3, t]
        f = np.concatenate([out0, out1], axis=-1)
        f = np.maximum(f, 0.0) + np.minimum(f, 0.0) * sl[None, None, :]
        if use_fp16:
            f = f.astype(np.float16).astype(np.float32)

    # Final head (grid_head15.comp, grid_head20.comp)
    uh = np.frombuffer(head_b, dtype=np.float32).reshape(9, 16, 8)
    if side == 3:
        oh, ow = h * 3 // 2, w * 3 // 2
        pf = np.pad(f, ((1, 2), (1, 2), (0, 0)), mode="edge")
        res = np.zeros((oh, ow), dtype=np.float32)
        for py in range(3):
            for px in range(3):
                ph = py * 3 + px
                acc = np.zeros((h // 2, w // 2), dtype=np.float32)
                for dy in range(4):
                    for dx in range(4):
                        t = dy * 4 + dx
                        acc += np.einsum("hwc,c->hw", pf[dy : dy + h : 2, dx : dx + w : 2], uh[ph, t])
                res[py::3, px::3] = acc
    else:
        oh, ow = h * 2, w * 2
        pf = np.pad(f, ((1, 1), (1, 1), (0, 0)), mode="edge")
        res = np.zeros((oh, ow), dtype=np.float32)
        for py in range(2):
            for px in range(2):
                ph = py * 2 + px
                acc = np.zeros((h, w), dtype=np.float32)
                for dy in range(3):
                    for dx in range(3):
                        t = dy * 3 + dx
                        acc += np.einsum("hwc,c->hw", pf[dy : dy + h, dx : dx + w], uh[ph, t])
                res[py::2, px::2] = acc
    return np.clip(grid.cubic(src, side) + res[..., None], 0.0, 1.0)


def main() -> None:
    models = [
        ("GRID15_FULL", DIRECT15 / "Grid15.g15", 3),
        ("GRID15_LITE", DIRECT15 / "Grid15Lite.g15", 3),
        ("GRID20_FULL", DIRECT15 / "Grid20.g20", 4),
        ("GRID20_LITE", DIRECT15 / "Grid20Lite.g20", 4),
    ]
    rng = np.random.default_rng(42)
    test_rgb = rng.random((24, 32, 3), dtype=np.float32)

    blob = bytearray()
    meta_entries = []

    for name, path, side in models:
        layers, slopes = grid.read(path, side)
        first_b = pack_first(layers[0], slopes[0])
        hiddens_b = [pack_hidden(layers[i], slopes[i]) for i in range(1, len(layers) - 1)]
        head_b = pack_head(layers[-1], side)

        # Verify against Astra's grid.reference() in both fp32 and fp16!
        ref = grid.reference(test_rgb, side, layers, slopes)
        got32 = sim_packed(test_rgb, side, first_b, hiddens_b, head_b, use_fp16=False)
        got16 = sim_packed(test_rgb, side, first_b, hiddens_b, head_b, use_fp16=True)
        err32 = float(np.abs(ref - got32).max())
        err16_u8 = int(np.abs(np.round(ref * 255) - np.round(got16 * 255)).max())
        print(f"{name:12s}: depth={len(layers)} hidden={len(hiddens_b)} fp32_max_err={err32:.2e} fp16_u8_max_diff={err16_u8}/255")
        assert err32 < 1e-5, f"{name} fp32 mismatch: {err32}"
        assert err16_u8 <= 1, f"{name} fp16 u8 mismatch: {err16_u8}"

        pad256(blob)
        off_first = len(blob)
        blob.extend(first_b)
        off_hiddens = []
        for hb in hiddens_b:
            pad256(blob)
            off_hiddens.append(len(blob))
            blob.extend(hb)
        pad256(blob)
        off_head = len(blob)
        blob.extend(head_b)
        meta_entries.append((name, side, len(hiddens_b), off_first, off_hiddens, off_head))

    pad256(blob)
    out_h = Path(__file__).resolve().parent / "grid_weights.h"
    lines = [
        "/* Auto-generated by gen_grid_weights.py from Astra ZeroSR Grid15/Grid20 models. */",
        "#pragma once",
        "#include <stdint.h>",
        "",
        f"#define GRID_UBO_TOTAL_BYTES {len(blob)}u",
        "#define GRID_UBO_FIRST_BYTES 320u",
        "#define GRID_UBO_HIDDEN_BYTES 2336u",
        "#define GRID_UBO_HEAD_BYTES 4608u",
        "#define GRID_MAX_HIDDEN 6",
        "",
        "enum { GRID_MODEL_15_FULL = 0, GRID_MODEL_15_LITE = 1, GRID_MODEL_20_FULL = 2, GRID_MODEL_20_LITE = 3, GRID_MODEL_COUNT = 4 };",
        "",
        "struct grid_model_desc {",
        "    int side;           /* 3 = 1.5x (3:2), 4 = 2.0x (2:1) */",
        "    int num_hidden;     /* number of 8->8 hidden layers */",
        "    uint32_t off_first;",
        "    uint32_t off_hidden[GRID_MAX_HIDDEN];",
        "    uint32_t off_head;",
        "};",
        "",
        "static const struct grid_model_desc kGridModels[GRID_MODEL_COUNT] = {",
    ]
    for name, side, nh, of, oh, ohead in meta_entries:
        oh_pad = oh + [0] * (6 - len(oh))
        oh_str = ", ".join(f"{x}u" for x in oh_pad)
        lines.append(f"    /* {name} */ {{ {side}, {nh}, {of}u, {{ {oh_str} }}, {ohead}u }},")
    lines.append("};")
    lines.append("")
    words = struct.unpack(f"<{len(blob)//4}I", blob)
    lines.append(f"static const uint32_t kGridWeightsBlob[{len(words)}] = {{")
    for i in range(0, len(words), 8):
        lines.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i : i + 8]) + ",")
    lines.append("};")
    out_h.write_text("\n".join(lines) + "\n", encoding="ascii")
    print(f"Wrote {out_h} ({len(blob)} bytes, 4 verified models)")


if __name__ == "__main__":
    main()
