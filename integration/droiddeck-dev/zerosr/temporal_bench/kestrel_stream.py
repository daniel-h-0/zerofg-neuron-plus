"""Supply indexed, precomputed integer packets across a resize burst.

This is a test-only adaptation of the simulated-clock replay. Disable
the live worker. Keep the production compositor and the fixed-size
reply injection unchanged. Both the previous and the incoming input
geometry are known to the test, only the latter to the renderer.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np

import kestrel_resize as resize
from recurrent_checks import require

before = resize.trial.core.once
pan = resize.pan

OPEN = """
    // Private to this replay. One tightly packed knot plane for each
    // preceding indexed picture, even if the old queue has closed.
    NEED(resize_npu && !live_rate && !live_worker && !answers);
    FILE *packets = fopen("packets", "rb"), *policy = fopen("delivery", "rb");
    NEED(packets && policy);
    int last_w = 0, last_h = 0;
    uint64_t offered = 0, pending = 0;
"""

INJECT = """
        pending = g_npu_delay.pending.source;
        offered = 0;
        if (sent > 1) {
            const int delivery = getc(policy);
            NEED(delivery == '0' || delivery == '1' || delivery == '-');
            if (delivery != '-' && pending) {
                replay_predictions(packets, last_w, last_h, ow, oh, KNOTS, delivery == '1');
                offered = pending - (delivery != '1');
            } else {
                // Consume even the packets that arrive during bypass.
                const size_t size = zsr_result_bytes(last_w, last_h, ow, oh, 1);
                NEED(size && size <= (size_t)INT32_MAX);
                NEED(!fseeko(packets, (off_t)(size - 1), SEEK_CUR) && getc(packets) != EOF);
            }
        }
        last_w = w; last_h = h;
"""

RESPONSE = r"""            fprintf(live_trace, "response %d %llu %llu %llu %llu %llu\n", f,
                    (unsigned long long)pending, (unsigned long long)offered,
                    (unsigned long long)g_npu_delay.pending.source,
                    (unsigned long long)g_npu_uploaded, (unsigned long long)g_jsr_frames_grid);"""

CLOSE = """
    NEED(getc(policy) == EOF && !ferror(policy) && !fclose(policy));
    NEED(getc(packets) == EOF && !ferror(packets) && !fclose(packets));
"""


def harness(text):
    marker = (
        "    const int resize_npu = simulated && g_jsr_cfg.grid_mode == JSR_GRID_NPU;"
    )
    s = before(text, marker, marker + OPEN)
    # Keep the request and output ownership inside the existing bench.
    anchor = "        if (answers && sent) {"
    s = before(s, anchor, INJECT + anchor)
    s = before(s, "            NEED(!g_jsr_frames_grid && !g_npu_uploaded);", RESPONSE)
    return before(s, "    live_close();", CLOSE + "    live_close();")


def stage(output, tools, trial):
    resize.TRIALS[trial].stage(output, tools)
    file = output / "temporal_bench" / "chain_replay.c"
    file.write_text(harness(file.read_text()))


def packets(path, worker, slots, samples):
    """Pack one answer per submitted image, omitting the undrained tail."""
    offsets = [4 * w * h for w, h in resize.SIZES]
    replies = {}
    with (path / "input").open("rb") as src:
        for j, (w, h) in enumerate(resize.SIZES):
            indices = [i for i, k in enumerate(slots[:-1]) if j == k]
            plane = offsets[j]
            stack = []
            for i in indices:
                src.seek(len(slots) * sum(offsets[:j]) + i * plane)
                raw = src.read(plane)
                require(
                    len(raw) == plane and hashlib.sha256(raw).hexdigest() == samples[i]
                )
                rgba = np.frombuffer(raw, "u1").reshape(h, w, 4)
                stack.append(pan.qualify.luma(rgba))
            with tempfile.TemporaryFile() as out:
                subprocess.run(
                    [worker.resolve(), str(w), str(h), "1920", "1080", "0"],
                    input=np.stack(stack).tobytes(),
                    stdout=out,
                    check=True,
                )
                require(out.tell() == len(indices) * plane)
                out.seek(0)
                for i in indices:
                    replies[i] = out.read(plane)
    with (path / "packets").open("wb") as f:
        for i in range(len(slots) - 1):
            f.write(replies[i])
    return pan.digest(path / "packets")


RECORD = resize.RECORD.with_name("kestrel_stream.json")
POLICIES = ("ready", "stale", "mixed", "missing")
# Index the previous source, not the display. Cover a single loss,
# the final queued picture, rearming, and a burst after relock.
GAPS = frozenset({2, 4, 7, 10, 11, 12, 14, 27, 28, 30, 35, 36, 37, 42, 46})


def delivery(name):
    if name not in POLICIES:
        raise ValueError("unknown delivery policy")
    miss = {"ready": "1", "stale": "0", "mixed": "0", "missing": "-"}[name]
    return "".join(
        miss if name == "stale" or i in GAPS else "1" for i in range(resize.FRAMES - 1)
    )


def replay(images, exe, worker, case, *, debug=False):
    sheet = pan.source(images, 4)
    seq = resize.plan(case)
    slots = seq[0]
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        samples = resize.prepare(sheet, seq, path)
        pin = packets(path, worker, slots, samples)
        records = {}
        for name in POLICIES:
            (path / "delivery").write_text(delivery(name))
            record = resize.draw(
                exe, path, slots, cold=False, integer=True, packets=True, debug=debug
            )
            if name in {"ready", "mixed"}:
                record["quality"] = resize.assess(path, sheet, seq, record, True)
            records[name] = record
    return {"case": case, "samples": samples, "packets": pin, "records": records}


def verify_trace(log, name, owners, slots):
    """Account for each offer and actual upload separately.

    During bypass even a correct reply for the last old image must be
    discarded. An older upload ID may stay cached after a miss. Only a
    fresh counter increment means the renderer actually used a packet.
    """
    mask = "-" + delivery(name)
    pending = used = uploaded = 0
    for i, (entry, owner, bit) in enumerate(zip(log, owners, mask, strict=True)):
        require(len(entry) == 6 and all(type(x) is int for x in entry))
        src, shown = owner[1:]
        offered = pending - int(bit == "0") if pending and bit != "-" else 0
        before = pending
        pending = src if shown else 0
        if not pending:
            uploaded = 0
        if offered and offered == shown == before:
            require(i > 0 and slots[i] == slots[i - 1] and shown == owners[i - 1][1])
            used += 1
            uploaded = shown
        require(entry == [i, before, offered, pending, uploaded, used])
    require(used == {"ready": 31, "stale": 0, "mixed": 19, "missing": 19}[name])


def check(row, case, ref):
    require(set(row) == {"case", "samples", "packets", "records"})
    require(type(row["case"]) is int and row["case"] == case == ref["case"])
    require(ref["integer"] is True and row["samples"] == ref["samples"])
    resize.digest(row["packets"])
    slots = resize.plan(case)[0]
    trace = ref["display"]
    entries = row["records"]
    require(set(entries) == set(POLICIES))
    pictures = {}
    seen = {
        frame: score
        for frame, score in zip(
            trace["display"], ref["quality"]["metrics"], strict=True
        )
    }
    for name, d in entries.items():
        measured = name in ("ready", "mixed")
        require(
            set(d) == set(trace) | {"responses"} | ({"quality"} if measured else set())
        )
        actual = {k: d[k] for k in trace}
        # A spatial correction may change visible pixels without
        # changing which source, lock or camera rotation owns the draw.
        for k in ("owners", "locks", "votes"):
            require(d[k] == trace[k])
        ids = resize.check_trace(actual, slots, True)
        verify_trace(d["responses"], name, d["owners"], slots)
        pictures[name] = d["display"]
        for i, j in enumerate(ids):
            if i == j:
                require(d["display"][i] == trace["display"][i])
        if measured:
            quality = d["quality"]
            resize.check_quality(quality, ids)
            for i, score in enumerate(quality["metrics"]):
                pin = d["display"][i]
                require(seen.setdefault(pin, score) == score)
                require(score[3] == ref["quality"]["metrics"][i][3])
    require(pictures["stale"] == trace["display"])
    require(pictures["mixed"] == pictures["missing"])
    require(pictures["ready"][:3] == pictures["mixed"][:3])
    require(pictures["ready"][3] != pictures["mixed"][3])
    require(pictures["ready"][12:28] == trace["display"][12:28])
    require(pictures["mixed"][12:30] == trace["display"][12:30])
    require(pictures["mixed"][30] != trace["display"][30])
    require(pictures["ready"][28] != trace["display"][28])
    return row


def verify(obj, reference=None):
    if reference is None:
        reference = resize.verify(json.loads(resize.RECORD.read_bytes()))
    require(set(obj) == {"format", "programs", "shaders", "worker", "cases"})
    require(obj["format"] == "kestrel-stream-v1")
    require(set(obj["programs"]) == set(resize.PROGRAMS))
    for pin in obj["programs"].values():
        resize.digest(pin)
    require(len(set(obj["programs"].values())) == len(resize.PROGRAMS))
    require(obj["shaders"] == reference["shaders"])
    require(obj["worker"] == resize.baseline.programs()["worker"])
    for i, arms in zip(range(len(resize.CASES)), obj["cases"], strict=True):
        ref = reference["cases"][2 * i + 1]
        require(arms.keys() == ref.keys())
        for arm, row in arms.items():
            check(row, i, ref[arm])
        require(len({row["packets"] for row in arms.values()}) == 1)
    return obj


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    build = modes.add_parser("stage")
    build.add_argument("trial", choices=resize.PROGRAMS)
    build.add_argument("output", type=Path)
    build.add_argument("--tools", type=Path, required=True)
    modes.add_parser("report")
    run = modes.add_parser("replay")
    for name in ("bank", "worker", *resize.PROGRAMS):
        run.add_argument(name, type=Path)
    run.add_argument("--case", type=int, choices=range(len(resize.CASES)))
    run.add_argument("--allow-rebuilt", action="store_true")
    args = parser.parse_args()
    if args.mode == "stage":
        stage(args.output, args.tools, args.trial)
        return
    obj = verify(json.loads(RECORD.read_bytes()))
    if args.mode == "report":
        print("Accepted packets per 48 draws, by policy")
        for k in POLICIES:
            print(
                k,
                sorted(
                    {
                        row["records"][k]["responses"][-1][-1]
                        for arms in obj["cases"]
                        for row in arms.values()
                    }
                ),
            )
        print(
            "Every stale ID reproduced the no-reply image. Mixed and missing runs matched."
        )
        for i, arms in enumerate(obj["cases"]):
            for name in ("ready", "mixed"):
                a, b = [
                    resize.stats(arms[key]["records"][name]) for key in resize.PROGRAMS
                ]
                print(
                    i,
                    name,
                    "RMS and contrast changes from Lark (%)",
                    np.round(100 * (b / a - 1), 3),
                )
        return
    for key, sha in {**obj["programs"], "worker": obj["worker"]}.items():
        match = pan.digest(getattr(args, key)) == sha
        print(key, "matching executable" if match else "rebuilt executable")
        require(match or args.allow_rebuilt)
    images = pan.load_validation(args.bank)
    for i, arms in enumerate(obj["cases"]):
        if args.case is not None and args.case != i:
            continue
        for name, row in arms.items():
            require(row == replay(images, getattr(args, name), args.worker, i))
            print("Verified", name, i, flush=True)


if __name__ == "__main__":
    main()
