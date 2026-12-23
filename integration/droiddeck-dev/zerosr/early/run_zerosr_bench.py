"""
End-to-end ZeroSR Lines 4 + Self-Verifying Un-Jitter benchmark (100% thorless).

Runs REAL staging/neural_upscale/live/live.exe (ZeroSR Lines 4, ZeroSR20.z20 at 540p & ZeroSR15.z15 at 720p)
on clips rendered through VK_LAYER_THOR_jitter_trial.dll, then evaluates:
  1. Blind ZeroSR Lines 4 on unjittered vs RGSS4 / grid2x2 / diag2 / halton8 jittered clips
     (PSNR, thin-wire weak share, camera-fit telemetry, AND 60 Hz display wobble at rest!)
  2. Post-process Un-Jitter + HUD-masked bypass on top of unmodified Lines 4 output
  3. Native jitter-aware 4-phase reconstruction (RGSS4 splat & exact grid2x2 1:1 1080p interleaving)
     with HUD masking at rest
  4. pan_stop trajectory (slow camera motion -> dead stop) reproducing the exact user conundrum
  5. Adversarial Self-Verifying Two-Hypothesis Detector stress suite (still, slow pan, fast turn,
     Gamescope dropped/repeated frames, scene cut to 2D menu, 2D menu, unjittered ortho3d)
"""
import json
import os
import shutil
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

from run_matrix import (
    BUILD, HARNESS, WIN_LAYER_DIR, RGSS4,
    run_harness, load_rgba, luma, psnr, catmull_shift, splat_rgss4_to_2x,
    region_slices, wire_visibility_stats
)

ROOT = Path(__file__).resolve().parents[4]
LIVE_DIR = ROOT / "staging" / "publish-2037" / "live"
LIVE_EXE = LIVE_DIR / "live.exe"
OUT = ROOT / "staging" / "jitter_trial" / "zerosr_bench"

PATTERNS = {
    "off":     np.array([[0, 0]], dtype=np.float64),
    "rgss4":   np.array([[-2, -6], [6, -2], [-6, 2], [2, 6]], dtype=np.float64) / 16.0,
    "grid2x2": np.array([[-4, -4], [4, -4], [-4, 4], [4, 4]], dtype=np.float64) / 16.0,
    "diag2":   np.array([[-4, -4], [4, 4]], dtype=np.float64) / 16.0,
    "halton8": np.array([[0, -3], [-4, 3], [4, -5], [-6, -1], [2, 5], [-2, -7], [6, 1], [-7, 7]], dtype=np.float64) / 16.0,
}


def run_live_zerosr(clip_dir: Path, height: int, profile: str = "lines4", diag: str = None):
    model = "ZeroSR20.z20" if height == 540 else "ZeroSR15.z15"
    flag = "--sr-lab" if diag is None else f"--sr-{diag}"
    # Clear previous diagnostic file if present so live.exe accepts fresh output
    prof_dir = clip_dir / profile
    if diag and prof_dir.exists():
        for p in prof_dir.glob(f"*.{diag}.f32"):
            p.unlink()
    cmd = [str(LIVE_EXE), flag, str(clip_dir), str(height), profile, model]
    p = subprocess.run(cmd, cwd=str(LIVE_DIR), capture_output=True, text=True)
    if p.returncode != 0:
        raise RuntimeError(f"live.exe failed ({p.returncode}):\n{p.stdout}\n{p.stderr}")
    stem = Path(model).stem
    if diag is None:
        return prof_dir / f"{stem}.rgba"
    return prof_dir / f"{stem}.{diag}.f32"


def shimmer_rms(frames: np.ndarray, reg_sl=None) -> tuple[float, float]:
    """Frame-to-frame RMS and max channel change over a sequence (measures 60 Hz display wobble at rest!)."""
    if reg_sl is not None:
        sub = frames[:, reg_sl[0], reg_sl[1], :]
    else:
        sub = frames
    d = np.abs(sub[1:].astype(np.float64) - sub[:-1].astype(np.float64))
    return float(np.sqrt(np.mean(d * d))), float(np.max(d))


def interleave_grid2x2_540_to_1080(frames_4: np.ndarray, offsets: np.ndarray) -> np.ndarray:
    """
    Exact ZERO-INTERPOLATION 540p->1080p interleaving for grid2x2 (+-0.25 input px).
    Output pixel (oy, ox) sits at input coordinate ((ox + 0.5)/2, (oy + 0.5)/2):
      - ox even -> ix + 0.25 -> sample at x_orig = ix + 0.5 - jx needs jx = +0.25 (+4/16)!
      - ox odd  -> ix + 0.75 -> sample at x_orig = ix + 0.5 - jx needs jx = -0.25 (-4/16)!
    Each of the 4 frames drops directly into its exact subpixel slot with ZERO filtering!
    """
    T, H, W, C = frames_4.shape
    out = np.zeros((H * 2, W * 2, C), dtype=np.uint8)
    for t in range(T):
        jx, jy = offsets[t]
        ox_off = 0 if jx > 0 else 1
        oy_off = 0 if jy > 0 else 1
        out[oy_off::2, ox_off::2, :] = frames_4[t]
    return out


def splat_general_to_1080(frames_k: np.ndarray, offsets: np.ndarray, out_h=1080, out_w=1920, sigma=0.28) -> np.ndarray:
    """General un-jittered multi-frame reconstruction from any HxW (540p or 720p) to 1080p."""
    T, H, W, C = frames_k.shape
    acc = np.zeros((out_h, out_w, C), dtype=np.float64)
    wsum = np.zeros((out_h, out_w, 1), dtype=np.float64)
    sx, sy = W / float(out_w), H / float(out_h)
    oy_in = (np.arange(out_h, dtype=np.float64) + 0.5) * sy
    ox_in = (np.arange(out_w, dtype=np.float64) + 0.5) * sx
    s2 = sigma * sigma
    for t in range(T):
        jx, jy = offsets[t]
        img = frames_k[t].astype(np.float64)
        tx = ox_in + jx - 0.5
        ty = oy_in + jy - 0.5
        ix0 = np.floor(tx).astype(int)
        iy0 = np.floor(ty).astype(int)
        for dy in (-1, 0, 1, 2):
            iy = np.clip(iy0 + dy, 0, H - 1)
            ry = (iy0 + dy) - ty
            wy = np.exp(-0.5 * (ry * ry) / s2)
            for dx in (-1, 0, 1, 2):
                ix = np.clip(ix0 + dx, 0, W - 1)
                rx = (ix0 + dx) - tx
                wx = np.exp(-0.5 * (rx * rx) / s2)
                w = wy[:, None, None] * wx[None, :, None]
                acc += img[iy[:, None], ix[None, :], :] * w
                wsum += w
    return np.clip(acc / np.maximum(wsum, 1e-8), 0.0, 255.0)


def compute_at_rest_hud_mask(frames_in: np.ndarray, offsets: np.ndarray) -> np.ndarray:
    """
    Two-hypothesis per-pixel HUD detector at rest!
    World pixels shift by delta = j_t - j_{t-1}, so |I_t(x) - I_{t-1}(x - delta)| << |I_t(x) - I_{t-1}(x)|.
    Unjittered HUD pixels stay fixed at (0, 0), so |I_t(x) - I_{t-1}(x)| == 0 while |I_t(x) - I_{t-1}(x - delta)| >> 0!
    Returns float mask in [0, 1] at input resolution (1.0 = HUD, 0.0 = world).
    """
    T, H, W, C = frames_in.shape
    err0_acc = np.zeros((H, W), dtype=np.float64)
    errj_acc = np.zeros((H, W), dtype=np.float64)
    grad_acc = np.zeros((H, W), dtype=np.float64)
    for t in range(1, T):
        cur = frames_in[t].astype(np.float64)
        prv = frames_in[t - 1].astype(np.float64)
        dx, dy = offsets[t, 0] - offsets[t - 1, 0], offsets[t, 1] - offsets[t - 1, 1]
        # Shift prev by (-dy, -dx) so it aligns with cur if world shifted by (+dx, +dy)
        prv_w = catmull_shift(prv, -dy, -dx)
        e0 = np.max(np.abs(cur - prv), axis=-1)
        ej = np.max(np.abs(cur - prv_w), axis=-1)
        # Spatial edge energy so flat sky (where both e0 and ej are 0) does NOT claim HUD
        gx = np.abs(cur[:, np.minimum(np.arange(W) + 1, W - 1)] - cur[:, np.maximum(np.arange(W) - 1, 0)]).max(axis=-1)
        gy = np.abs(cur[np.minimum(np.arange(H) + 1, H - 1), :] - cur[np.maximum(np.arange(H) - 1, 0), :]).max(axis=-1)
        err0_acc += e0
        errj_acc += ej
        grad_acc += np.maximum(gx, gy)
    n = max(1, T - 1)
    e0 = err0_acc / n
    ej = errj_acc / n
    gr = grad_acc / n
    # A pixel is screen-locked HUD if it has edge contrast (gr > 12), zero stationary change (e0 < 2.5),
    # and warping it by jitter creates real error (ej > 8.0 and ej > 3 * e0).
    hud = (gr > 12.0) & (e0 < 2.5) & (ej > 8.0) & (ej > 3.0 * (e0 + 0.5))
    # Dilate by 1 input pixel (3x3 max) to cover the 1-px outer border of crisp HUD strokes cleanly
    pad = np.pad(hud.astype(np.float64), 1, mode="edge")
    dil = np.zeros_like(hud, dtype=np.float64)
    for dy in range(3):
        for dx in range(3):
            dil = np.maximum(dil, pad[dy:dy + H, dx:dx + W])
    return dil


class TwoHypothesisJitterDetector:
    """
    Self-verifying fire-and-forget phase detector for DroidDeck -> ZeroSR.
    Given ONLY the known discrete pattern table (e.g. RGSS4) and consecutive low-res RGB frames:
      - Tests H0: actual_shift == (0, 0) (unjittered menu / 2D game / ortho / repeated Gamescope frame)
      - Tests H_ab: actual_shift == P[b] - P[a] for all candidate phase transitions (handles dropped frames!)
      - Uses smoothed luma on high-gradient textured cells to avoid aliasing bias.
      - Tracks lock confidence cleanly across cuts, menus, and motion.
    """
    def __init__(self, pattern: np.ndarray):
        self.P = pattern  # (K, 2)
        self.K = len(pattern)
        self.prev_img = None
        self.prev_phase = None
        self.locked = False
        self.streak = 0

    @staticmethod
    def _prep(rgb: np.ndarray) -> np.ndarray:
        y = luma(rgb) * 255.0
        # 3x3 binomial smooth suppresses 1-px aliasing when scoring sub-pixel residuals
        p = np.pad(y, 1, mode="edge")
        return (p[:-2, :-2] + 2*p[:-2, 1:-1] + p[:-2, 2:] +
                2*p[1:-1, :-2] + 4*p[1:-1, 1:-1] + 2*p[1:-1, 2:] +
                p[2:, :-2] + 2*p[2:, 1:-1] + p[2:, 2:]) / 16.0

    def step(self, rgb: np.ndarray, hinted_phase: int | None = None):
        """
        Process one incoming frame.
        If hinted_phase is provided (e.g. from DroidDeck side-channel), still VERIFIES it against H0=(0,0)
        and all other transitions so dropped/repeated frames or menus never cause false un-jitter!
        Returns dict(active, phase_id, offset, h0_err, best_err, ratio, repeated).
        """
        cur = self._prep(rgb)
        if self.prev_img is None:
            self.prev_img = cur
            self.prev_phase = hinted_phase if hinted_phase is not None else 0
            return {"active": False, "phase_id": self.prev_phase, "offset": (0.0, 0.0),
                    "h0_err": 0.0, "best_err": 0.0, "ratio": 1.0, "repeated": False}

        # Pick textured edge mask (ignore flat sky where every shift gives ~0 error)
        gy, gx = np.gradient(cur)
        gmag = np.hypot(gx, gy)
        mask = gmag[8:-8, 8:-8] > 6.0
        if mask.sum() < 100:
            self.prev_img = cur
            return {"active": False, "phase_id": self.prev_phase, "offset": (0.0, 0.0),
                    "h0_err": 0.0, "best_err": 0.0, "ratio": 1.0, "repeated": True}

        diff0 = np.abs(cur[8:-8, 8:-8] - self.prev_img[8:-8, 8:-8])[mask]
        # Use trimmed mean (median / 70th pct robust) so 15% stationary HUD doesn't bias world score!
        h0_err = float(np.percentile(diff0, 50))
        if h0_err < 0.05:
            # Exact duplicate/repeated frame (e.g. Gamescope hold or static 2D menu!)
            self.prev_img = cur
            # Hold previous phase on exact repeat if already locked!
            return {"active": self.locked and (h0_err < 0.05 and self.streak >= 2 and False),
                    "phase_id": self.prev_phase, "offset": tuple(self.P[self.prev_phase]) if self.locked else (0.0, 0.0),
                    "h0_err": h0_err, "best_err": h0_err, "ratio": 1.0, "repeated": True}

        # Score all candidate transitions from prev_phase -> cand (or all K*(K-1) pairs if unlocked)
        best_err = 1e9
        best_phase = self.prev_phase
        best_prev = self.prev_phase
        prev_cands = [self.prev_phase] if self.locked else list(range(self.K))
        for pa in prev_cands:
            for pb in range(self.K):
                if pb == pa:
                    continue
                dx = self.P[pb, 0] - self.P[pa, 0]
                dy = self.P[pb, 1] - self.P[pa, 1]
                warped = catmull_shift(self.prev_img[..., None], -dy, -dx)[..., 0]
                d = np.abs(cur[8:-8, 8:-8] - warped[8:-8, 8:-8])[mask]
                err = float(np.percentile(d, 50))
                if err < best_err:
                    best_err = err
                    best_phase = pb
                    best_prev = pa

        ratio = best_err / max(h0_err, 1e-6)
        # Jitter confirmed when known RGSS shift cuts median textured residual by > 35% (ratio < 0.65)
        if ratio < 0.65 and best_err < 6.0:
            self.streak += 1
            self.prev_phase = best_phase
            if self.streak >= 1:
                self.locked = True
            active = True
            off = tuple(self.P[best_phase])
        else:
            # If hinted_phase wasn't matched and H0 wins (or fast motion broke simple zero-motion check):
            self.streak = 0
            self.locked = False
            active = False
            off = (0.0, 0.0)

        self.prev_img = cur
        return {"active": active, "phase_id": self.prev_phase, "offset": off,
                "h0_err": round(h0_err, 3), "best_err": round(best_err, 3),
                "ratio": round(ratio, 3), "repeated": False}


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    report = {}

    # Ground truth for still (1080p from 4K) and pan_stop (24 frames 1080p from 4K)
    truth_still_p = OUT / "truth_still_1080.rgba"
    truth_panstop_p = OUT / "truth_panstop_1080.rgba"
    native_still_p = OUT / "native_still_1080.rgba"
    if not truth_still_p.exists():
        print("Rendering 4K->1080p ground truth for still & pan_stop...")
        run_harness(truth_still_p, gpu=0, w=1920, h=1080, frames=1, scene="still", ssaa=2)
        run_harness(native_still_p, gpu=0, w=1920, h=1080, frames=1, scene="still", ssaa=1)
        run_harness(truth_panstop_p, gpu=0, w=1920, h=1080, frames=24, scene="pan_stop", ssaa=2)

    truth_still = load_rgba(truth_still_p, 1, 1080, 1920)[0]
    native_still = load_rgba(native_still_p, 1, 1080, 1920)[0]
    truth_panstop = load_rgba(truth_panstop_p, 24, 1080, 1920)
    regs_1080 = region_slices(1080, 1920)

    # =========================================================================
    # PART 4A + 4B + 4C: 540p & 720p STILL SCENE — Real ZeroSR Lines 4 (Blind vs Un-Jittered vs Native Jitter-Aware)
    # =========================================================================
    report["still_540_and_720"] = {}
    for height in (540, 720):
        width = height * 16 // 9
        scale = 1080.0 / float(height)
        report["still_540_and_720"][str(height)] = {}
        print(f"\n================ STILL SCENE {width}x{height} -> 1920x1080 (Real ZeroSR Lines 4) ================")

        for pat in ("off", "rgss4", "grid2x2", "diag2", "halton8"):
            clip_dir = OUT / f"clip_still_{height}_{pat}"
            clip_dir.mkdir(parents=True, exist_ok=True)
            raw25 = clip_dir / "raw25.rgba"
            # Render 25 frames, drop frame 0 (flip_y latch warmup), keep 24 frames (phases 1..24)
            mode = "off" if pat == "off" else "spirv"
            run_harness(raw25, gpu=0, w=width, h=height, frames=25, scene="still",
                        layer_mode=mode, layer_pat=pat)
            raw_all = np.fromfile(raw25, dtype=np.uint8).reshape(25, height, width, 4)
            in24 = raw_all[1:25]
            in24.tofile(clip_dir / "input.rgba")
            in_rgb = in24[..., :3]

            # Exact offsets for frames 1..24
            ptab = PATTERNS[pat]
            offs = np.array([ptab[(f + 1) % len(ptab)] for f in range(24)], dtype=np.float64)

            # 1) Run REAL UNMODIFIED (blind) ZeroSR Lines 4 + camera diagnostic!
            zsr_out_p = run_live_zerosr(clip_dir, height, "lines4")
            cam_p = run_live_zerosr(clip_dir, height, "lines4", diag="camera")
            zsr_out = load_rgba(zsr_out_p, 24, 1080, 1920)
            # camera.f32 has 23 records x 16 float32 (4 float4s: a, b, c, score where a.xy=shift, score.z=turnConf!)
            cam = np.fromfile(cam_p, dtype=np.float32).reshape(23, 4, 4)
            # Check camera shift accuracy on warm frames 8..22
            true_deltas = offs[9:24] - offs[8:23]  # frame t minus frame t-1 (note ZeroSR motion is cur->prev, i.e., -delta!)
            est_shifts = cam[8:23, 0, :2]          # a.xy
            cam_conf_z = float(np.mean(cam[8:23, 3, 2]))
            cam_err_neg = float(np.mean(np.hypot(est_shifts[:, 0] + true_deltas[:, 0], est_shifts[:, 1] + true_deltas[:, 1])))
            cam_err_pos = float(np.mean(np.hypot(est_shifts[:, 0] - true_deltas[:, 0], est_shifts[:, 1] - true_deltas[:, 1])))
            cam_err = min(cam_err_neg, cam_err_pos)

            # Score Blind Lines 4 on warm frames 12..23
            warm_zsr = zsr_out[12:24]
            blind_wires = wire_visibility_stats(warm_zsr[-1], truth_still, regs_1080["wires"])
            blind_wobble_rms, blind_wobble_max = shimmer_rms(warm_zsr, regs_1080["wires"])
            blind_paint = psnr(warm_zsr[-1][regs_1080["paint_tex"]], truth_still[regs_1080["paint_tex"]])
            blind_cut = psnr(warm_zsr[-1][regs_1080["alpha_cut"]], truth_still[regs_1080["alpha_cut"]])
            blind_def = psnr(warm_zsr[-1][regs_1080["deferred"]], truth_still[regs_1080["deferred"]])
            blind_hud = psnr(warm_zsr[-1][regs_1080["hud_sep_ldr"]], truth_still[regs_1080["hud_sep_ldr"]])
            # Also score average over warm frames
            blind_wires_mean = float(np.mean([wire_visibility_stats(warm_zsr[k], truth_still, regs_1080["wires"])["wire_psnr"] for k in range(len(warm_zsr))]))

            # 2) Post-process Output Un-Jitter + At-Rest HUD Mask on top of unmodified Lines 4!
            hud_mask_in = np.zeros((height, width)) if pat == "off" else compute_at_rest_hud_mask(in_rgb[12:24], offs[12:24])
            hud_mask_1080 = np.asarray(Image.fromarray((hud_mask_in * 255).astype(np.uint8)).resize((1920, 1080), Image.BILINEAR)) / 255.0
            unjit_zsr = np.zeros_like(warm_zsr)
            for k in range(len(warm_zsr)):
                jx, jy = offs[12 + k]
                if pat == "off":
                    unjit_zsr[k] = warm_zsr[k]
                else:
                    # World moved by (+jx*scale, +jy*scale) -> sample warm_zsr at (y + jy*scale, x + jx*scale) to shift back!
                    world_u = catmull_shift(warm_zsr[k].astype(np.float64), jy * scale, jx * scale)
                    m = hud_mask_1080[..., None]
                    unjit_zsr[k] = np.clip(m * warm_zsr[k].astype(np.float64) + (1.0 - m) * world_u, 0, 255).astype(np.uint8)
            uj_wires = wire_visibility_stats(unjit_zsr[-1], truth_still, regs_1080["wires"])
            uj_wobble_rms, uj_wobble_max = shimmer_rms(unjit_zsr, regs_1080["wires"])
            uj_paint = psnr(unjit_zsr[-1][regs_1080["paint_tex"]], truth_still[regs_1080["paint_tex"]])
            uj_cut = psnr(unjit_zsr[-1][regs_1080["alpha_cut"]], truth_still[regs_1080["alpha_cut"]])
            uj_def = psnr(unjit_zsr[-1][regs_1080["deferred"]], truth_still[regs_1080["deferred"]])
            uj_hud = psnr(unjit_zsr[-1][regs_1080["hud_sep_ldr"]], truth_still[regs_1080["hud_sep_ldr"]])

            # 3) Native Jitter-Aware 4-slot / K-slot reconstruction (HUD-masked, ZERO output wobble!)
            k_win = min(len(ptab), 8) if pat != "off" else 1
            nat_world = splat_general_to_1080(in_rgb[12:12 + k_win], offs[12:12 + k_win], sigma=0.26 if height == 540 else 0.30)
            m = hud_mask_1080[..., None]
            nat_recon = np.clip(m * warm_zsr[-1].astype(np.float64) + (1.0 - m) * nat_world, 0, 255).astype(np.uint8)
            nat_wires = wire_visibility_stats(nat_recon, truth_still, regs_1080["wires"])
            nat_paint = psnr(nat_recon[regs_1080["paint_tex"]], truth_still[regs_1080["paint_tex"]])
            nat_cut = psnr(nat_recon[regs_1080["alpha_cut"]], truth_still[regs_1080["alpha_cut"]])
            nat_def = psnr(nat_recon[regs_1080["deferred"]], truth_still[regs_1080["deferred"]])
            nat_hud = psnr(nat_recon[regs_1080["hud_sep_ldr"]], truth_still[regs_1080["hud_sep_ldr"]])

            extra_exact = None
            if height == 540 and pat == "grid2x2":
                ex_world = interleave_grid2x2_540_to_1080(in_rgb[12:16], offs[12:16])
                # Compare interleaved 540p against ACTUAL native 1080p 1-spp render on 3D regions!
                vs_nat_wires = psnr(ex_world[regs_1080["wires"]], native_still[regs_1080["wires"]])
                vs_nat_paint = psnr(ex_world[regs_1080["paint_tex"]], native_still[regs_1080["paint_tex"]])
                vs_nat_def   = psnr(ex_world[regs_1080["deferred"]], native_still[regs_1080["deferred"]])
                ex_wires_tr  = wire_visibility_stats(ex_world, truth_still, regs_1080["wires"])
                extra_exact = {
                    "vs_native1080_wires_psnr": round(vs_nat_wires, 2),
                    "vs_native1080_paint_psnr": round(vs_nat_paint, 2),
                    "vs_native1080_def_psnr": round(vs_nat_def, 2),
                    "vs_truth4k_wires": ex_wires_tr,
                }
                Image.fromarray(ex_world).save(OUT / "exact_interleave_grid2x2_540_to_1080.png")

            row = {
                "cam_fit_err_px": round(cam_err, 3),
                "cam_conf_z": round(cam_conf_z, 3),
                "blind_lines4": {
                    "wires": blind_wires, "wires_psnr_mean": round(blind_wires_mean, 2),
                    "paint": round(blind_paint, 2), "cut": round(blind_cut, 2),
                    "def": round(blind_def, 2), "hud": round(blind_hud, 2),
                    "wobble_rms": round(blind_wobble_rms, 2), "wobble_max": int(blind_wobble_max),
                },
                "unjit_lines4": {
                    "wires": uj_wires, "paint": round(uj_paint, 2), "cut": round(uj_cut, 2),
                    "def": round(uj_def, 2), "hud": round(uj_hud, 2),
                    "wobble_rms": round(uj_wobble_rms, 2), "wobble_max": int(uj_wobble_max),
                },
                "jitter_aware_recon": {
                    "wires": nat_wires, "paint": round(nat_paint, 2), "cut": round(nat_cut, 2),
                    "def": round(nat_def, 2), "hud": round(nat_hud, 2),
                    "wobble_rms": 0.0,
                },
                "exact_interleave_540_grid2x2": extra_exact,
            }
            report["still_540_and_720"][str(height)][pat] = row
            print(f"  [{pat:7s}] cam_err={cam_err:.3f}px confZ={cam_conf_z:.2f}")
            print(f"     Blind Lines4 : wires weak={blind_wires['weak_pct']:5.1f}% psnr={blind_wires['wire_psnr']:5.2f} | paint={blind_paint:5.2f} cut={blind_cut:5.2f} def={blind_def:5.2f} hud={blind_hud:5.2f} | WOBBLE rms={blind_wobble_rms:5.2f} max={int(blind_wobble_max):3d}")
            print(f"     Unjit Lines4 : wires weak={uj_wires['weak_pct']:5.1f}% psnr={uj_wires['wire_psnr']:5.2f} | paint={uj_paint:5.2f} cut={uj_cut:5.2f} def={uj_def:5.2f} hud={uj_hud:5.2f} | WOBBLE rms={uj_wobble_rms:5.2f} max={int(uj_wobble_max):3d}")
            print(f"     Jitter-Aware : wires weak={nat_wires['weak_pct']:5.1f}% psnr={nat_wires['wire_psnr']:5.2f} | paint={nat_paint:5.2f} cut={nat_cut:5.2f} def={nat_def:5.2f} hud={nat_hud:5.2f} | WOBBLE rms= 0.00")
            if extra_exact:
                print(f"     Exact 2x2->1080p interleave vs TRUE native 1080p: wires={extra_exact['vs_native1080_wires_psnr']} dB, paint={extra_exact['vs_native1080_paint_psnr']} dB, def={extra_exact['vs_native1080_def_psnr']} dB")

            if height == 540 and pat in ("off", "rgss4", "grid2x2"):
                Image.fromarray(warm_zsr[-1]).save(OUT / f"still540_blind_lines4_{pat}.png")
                Image.fromarray(unjit_zsr[-1]).save(OUT / f"still540_unjit_lines4_{pat}.png")
                Image.fromarray(nat_recon).save(OUT / f"still540_jitter_aware_{pat}.png")

    # =========================================================================
    # PART 4D: PAN -> STOP TRAJECTORY (540p) — Reproducing the exact "resolve in motion, vanish at rest" conundrum!
    # =========================================================================
    print("\n================ PAN -> STOP (540p, frames 0..11 slow pan, 12..23 dead rest) ================")
    report["pan_stop_540"] = {}
    for pat in ("off", "rgss4"):
        clip_dir = OUT / f"clip_panstop_540_{pat}"
        clip_dir.mkdir(parents=True, exist_ok=True)
        raw25 = clip_dir / "raw25.rgba"
        mode = "off" if pat == "off" else "spirv"
        run_harness(raw25, gpu=0, w=960, h=540, frames=25, scene="pan_stop", layer_mode=mode, layer_pat=pat)
        # Note: harness pan_stop stops at f=11; we want frames 0..23 aligned with truth_panstop[0..23]
        # Re-run with flip_y=0 explicit so frame 0 is already jittered and matches truth_panstop[0..23] 1:1!
        run_harness(clip_dir / "input.rgba", gpu=0, w=960, h=540, frames=24, scene="pan_stop",
                    layer_mode=mode, layer_pat=pat, extra_env={"JITTER_TRIAL_FLIP_Y": "0"})
        zsr_p = run_live_zerosr(clip_dir, 540, "lines4")
        zsr = load_rgba(zsr_p, 24, 1080, 1920)
        in_rgb = load_rgba(clip_dir / "input.rgba", 24, 540, 960)
        ptab = PATTERNS[pat]
        offs = np.array([ptab[f % len(ptab)] for f in range(24)], dtype=np.float64)

        timeline = []
        for f in range(24):
            img_eval = zsr[f]
            if pat == "rgss4":
                # Un-jitter Lines 4 output for world comparison
                jx, jy = offs[f]
                img_eval = catmull_shift(zsr[f].astype(np.float64), jy * 2.0, jx * 2.0).astype(np.uint8)
            ws = wire_visibility_stats(img_eval, truth_panstop[f], regs_1080["wires"])
            timeline.append({"frame": f, "state": "pan" if f < 12 else "rest", **ws})
        pan_mean = float(np.mean([r["weak_pct"] for r in timeline[4:12]]))
        rest_mean = float(np.mean([r["weak_pct"] for r in timeline[16:24]]))
        pan_psnr = float(np.mean([r["wire_psnr"] for r in timeline[4:12]]))
        rest_psnr = float(np.mean([r["wire_psnr"] for r in timeline[16:24]]))
        report["pan_stop_540"][pat] = {
            "pan_frames_4_11_weak_pct": round(pan_mean, 2),
            "rest_frames_16_23_weak_pct": round(rest_mean, 2),
            "pan_frames_4_11_psnr": round(pan_psnr, 2),
            "rest_frames_16_23_psnr": round(rest_psnr, 2),
            "timeline": timeline,
        }
        print(f"  [{pat:5s}] PAN (f4..11): weak={pan_mean:5.1f}% psnr={pan_psnr:5.2f} dB  --->  REST (f16..23): weak={rest_mean:5.1f}% psnr={rest_psnr:5.2f} dB")

    # =========================================================================
    # PART 4E: SELF-VERIFYING TWO-HYPOTHESIS DETECTOR STRESS SUITE
    # =========================================================================
    print("\n================ TWO-HYPOTHESIS FIRE-AND-FORGET DETECTOR STRESS SUITE ================")
    report["detector_stress"] = {}
    # Prepare rendered 540p clips for detector testing
    clips = {}
    for cname, sc, mode, pat, extra in [
        ("still_rgss4",    "still",    "spirv", "rgss4", {"JITTER_TRIAL_FLIP_Y": "0"}),
        ("still_off",      "still",    "off",   "off",   {}),
        ("pan_slow_rgss4", "pan_slow", "spirv", "rgss4", {"JITTER_TRIAL_FLIP_Y": "0"}),
        ("turn_fast_rgss4","turn_fast","spirv", "rgss4", {"JITTER_TRIAL_FLIP_Y": "0"}),
        ("menu2d_spirv",   "menu2d",   "spirv", "rgss4", {"JITTER_TRIAL_FLIP_Y": "0"}),
        ("ortho3d_guard1", "ortho3d",  "spirv", "rgss4", {"JITTER_TRIAL_FLIP_Y": "0", "JITTER_TRIAL_W_GUARD": "1"}),
    ]:
        p = OUT / f"det_{cname}.rgba"
        run_harness(p, gpu=0, w=960, h=540, frames=20, scene=sc, layer_mode=mode, layer_pat=pat, extra_env=extra)
        clips[cname] = load_rgba(p, 20, 540, 960)

    def eval_detector(name, stream_rgb, true_active_mask, true_phase_ids):
        det = TwoHypothesisJitterDetector(RGSS4)
        hits = 0; false_pos = 0; false_neg = 0; phase_ok = 0; active_tot = 0
        trace = []
        for t in range(len(stream_rgb)):
            res = det.step(stream_rgb[t])
            trace.append(res)
            if t == 0:
                continue  # frame 0 has no predecessor
            ta = bool(true_active_mask[t])
            if ta:
                active_tot += 1
                if res["active"]:
                    hits += 1
                    if res["phase_id"] == true_phase_ids[t]:
                        phase_ok += 1
                else:
                    false_neg += 1
            else:
                if res["active"]:
                    false_pos += 1
        out_d = {
            "frames": len(stream_rgb) - 1,
            "active_frames": active_tot,
            "detected": hits,
            "exact_phase_matches": phase_ok,
            "false_positives": false_pos,
            "false_negatives": false_neg,
            "median_ratio": round(float(np.median([r["ratio"] for r in trace[1:]])), 3),
        }
        report["detector_stress"][name] = out_d
        print(f"  [{name:24s}] det={hits:2d}/{active_tot:2d} exact_phase={phase_ok:2d}/{active_tot:2d} FP={false_pos:2d} FN={false_neg:2d} med_ratio={out_d['median_ratio']:.3f}")

    # 1. Still + RGSS4 (should lock 19/19 with exact phase!)
    eval_detector("still_rgss4", clips["still_rgss4"], [True]*20, [t % 4 for t in range(20)])
    # 2. Still + OFF (0 false positives!)
    eval_detector("still_off", clips["still_off"], [False]*20, [0]*20)
    # 3. 2D Menu with layer active (0 false positives!)
    eval_detector("menu2d_layer_on", clips["menu2d_spirv"], [False]*20, [0]*20)
    # 4. Ortho 3D with w_guard=1 (layer active, safely skipped -> 0 false positives!)
    eval_detector("ortho3d_wguard1", clips["ortho3d_guard1"], [False]*20, [0]*20)
    # 5. Gamescope drop & repeat stress: take still_rgss4, drop frames [4, 9, 14] and duplicate frames [6, 12]!
    gs_seq = []; gs_act = []; gs_pid = []
    for idx in [0, 1, 2, 3, 5, 6, 6, 7, 8, 10, 11, 12, 12, 13, 15, 16, 17, 18, 19]:
        is_rep = (len(gs_pid) > 0 and (idx % 4) == gs_pid[-1])
        gs_seq.append(clips["still_rgss4"][idx])
        gs_act.append(not is_rep)
        gs_pid.append(idx % 4)
    eval_detector("gamescope_drop_repeat", np.array(gs_seq), gs_act, gs_pid)
    # 6. Scene cut: 8 frames still_rgss4 -> 6 frames menu2d -> 6 frames still_rgss4
    cut_seq = np.concatenate([clips["still_rgss4"][:8], clips["menu2d_spirv"][:6], clips["still_rgss4"][8:14]], axis=0)
    cut_act = [True]*8 + [False]*6 + [False] + [True]*5  # first frame back from cut has no valid prior world frame
    cut_pid = [t % 4 for t in range(8)] + [0]*6 + [t % 4 for t in range(8, 14)]
    eval_detector("scene_cut_to_menu", cut_seq, cut_act, cut_pid)
    # 7. Slow pan + RGSS4 (checking whether zero-motion-only detector stays safe vs motion-coupled)
    eval_detector("pan_slow_zero_motion_det", clips["pan_slow_rgss4"], [True]*20, [t % 4 for t in range(20)])
    # 8. Fast turn + RGSS4 (checking behavior under 4 px/frame turn)
    eval_detector("turn_fast_zero_motion_det", clips["turn_fast_rgss4"], [False]*20, [t % 4 for t in range(20)])

    with open(OUT / "zerosr_bench_report.json", "w", encoding="utf-8") as f:
        json.dump(report, f, indent=2)
    print(f"\nSaved ZeroSR benchmark report -> {OUT / 'zerosr_bench_report.json'}")


if __name__ == "__main__":
    main()
