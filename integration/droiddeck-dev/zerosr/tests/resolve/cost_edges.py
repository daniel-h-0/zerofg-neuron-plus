"""Replay a jittered chart with a flat border and read the accumulator's first cost plane."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
JITTER = ((-1, -3), (3, -1), (-3, 1), (1, 3))


def instrument(source):
    # Reuse the replay's existing readback buffer. Keep all draws and bindings intact.
    # The first CPU Vulkan submit can include a cold shader compilation.
    source = source.replace("VK_TRUE, 5000000000ull", "VK_TRUE, 60000000000ull")
    start = source.index("        if (voted && fstate) {")
    end = source.index("        VkMemoryBarrier mb =", start)
    source = source[:start] + """        if (voted && g_acc.c.warm && fstate) {
            const struct jsr_img *cost = &g_acc.i.cost[0];
            NEED(cost->w == 4*tw && cost->h == 4*th && (size_t)cost->w*cost->h*8 <= at[7]);
            VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                        .imageExtent = {cost->w, cost->h, 1}};
            barrier(cmdb, cost->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdCopyImageToBuffer(cmdb, cost->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sb, 1, &region);
            barrier(cmdb, cost->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        }
""" + source[end:]
    write = "if (fstate) fwrite(believe, 1, at[7], fstate);"
    if source.count(write) != 1:
        raise ValueError("unexpected replay readback")
    return source.replace(write, """if (fstate && voted && g_acc.c.warm) {
            size_t bytes = (size_t)(4*tw) * (4*th) * 8;
            NEED(fwrite(believe, 1, bytes, fstate) == bytes);
        }""")


def replay(folder, worker, w, h):
    y, x = np.ogrid[:h, :w]
    frame = np.full((h, w, 4), 255, np.uint8)
    with (folder / "in.rgba").open("wb") as data, (folder / "labels").open("w") as labels:
        for i in range(16):
            dx, dy = JITTER[i % 4]
            u, v = x - dx / 8, y - dy / 8
            pattern = 124 + 57 * np.sin(.59 * u - .13 * v) + 39 * np.cos(.11 * u + .47 * v)
            frame[..., :3] = np.rint(pattern)[..., None]
            frame[-40:, :, :3] = frame[:, -40:, :3] = 173
            frame.tofile(data)
            labels.write(f"{i} {i % 4} {dx / 8} {dy / 8}\n")
    result = subprocess.run([worker, "in.rgba", "labels", "out.rgba", f"size={w}x{h}", "out=960x540",
                             "grid=any", "temporal=1", "state=cost", "post_motion=1"],
                            cwd=folder, text=True, capture_output=True)
    log = result.stdout + result.stderr
    errors = [line for line in log.splitlines() if re.search("VUID-|SYNC-HAZARD|Validation Error", line)]
    if errors or result.returncode:
        raise RuntimeError(errors[0] if errors else log[-1200:])
    posts = re.search(r"^post_motion_sources=(\d+)$", result.stderr, re.M)
    if not posts or not int(posts[1]):
        raise ValueError(f"{w}x{h} no post-motion source was used")
    lw, lh = ((n + 1) // 4 for n in (w, h))
    cw, ch = (((n + 1) // 2 + 7) // 8 * 4 for n in (w, h))
    cost = np.fromfile(folder / "cost", "<f2").reshape(-1, ch, cw, 4)[..., 0]
    # The no-motion cost is the difference between the two original luma
    # planes. It must vanish on the painted rim, including all padding.
    active = np.any(cost[:, :lh - 12, :lw - 12] > .001)
    if len(cost) < max(4, int(posts[1])) or not np.isfinite(cost).all() or not active:
        raise ValueError(f"{w}x{h} missing valid motion costs")
    rim = (np.arange(ch)[:, None] >= lh - 1) | (np.arange(cw) >= lw - 1)
    if np.any(cost[:, rim]):
        raise ValueError(f"{w}x{h} nonzero cost on uniform edge, peak {cost[:, rim].max()}")
    print(f"{w}x{h} passed {len(cost)} draws, {cw*ch - lw*lh} padding samples per draw")


def run(cpp):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        bench = root / "temporal_bench"
        bench.mkdir()
        for name in ("compositor", "npu_sr"):
            (root / name).symlink_to(ROOT / name, target_is_directory=True)
        shutil.copy(ROOT / "temporal_bench/build_chain.sh", bench)
        source = (ROOT / "temporal_bench/chain_replay.c").read_text()
        (bench / "chain_replay.c").write_text(instrument(source))
        worker = root / "replay"
        subprocess.run(["sh", bench / "build_chain.sh", cpp, worker],
                       env=dict(os.environ, ZERO_POST_MOTION="1", LIVE_REPLAY="0", REPLAY_DRIVER="0"), check=True)
        for w, h in ((640, 352), (641, 352), (640, 353), (641, 353)):
            with tempfile.TemporaryDirectory(dir=root) as folder:
                replay(Path(folder), worker, w, h)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp", type=Path, help="patched DroidDeck app/src/main/cpp")
    run(parser.parse_args().cpp.resolve())
