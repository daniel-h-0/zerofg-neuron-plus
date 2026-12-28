"""Compare a pair of continuous models with R8 and the two Full controls.

The only per-run artifacts used for viewing are lossless luma strips.
The score table covers the full registered interiors on all nine sheets.
Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
"""

import argparse
import hashlib
import itertools
import json
import tempfile
from pathlib import Path

import natural_motion as pan
import natural_scores as scores
import numpy as np
import pan_view as view
import trial_bank as bank
from natural_controls import name
from recording_pairs import _hashes

ROUTES = {
    "full": ("full", "full"),
    "matched": ("control", "matched"),
    "gpu": ("current", "gpu"),
    "npu": ("current", "worker"),
    "trial_gpu": ("trial", "gpu"),
    "trial_npu": ("current", "worker"),
}
TRIALS = ("trial_gpu", "trial_npu")
VERIFY = {**view.CHECKS, "trial_gpu": "trial", "trial_npu": "current"}
BINARIES = (*view.BINARIES, "trial", "trial_worker")
WEIGHTS = ("gpu", "npu", *TRIALS)


def digest(x):
    return hashlib.sha256(np.ascontiguousarray(x)).hexdigest()


def lookup(folder):
    return view.indexed(folder)[0]


def files(paths):
    return {key: pan.digest(paths[key]) for key in BINARIES}


def record(sheet, case, paths, ref):
    number, side, _area, history = case
    truth = pan.sample(sheet, 2, 2)
    row = {
        "case": list(case),
        "source": digest(sheet),
        "truth": digest(truth),
        "results": {},
        "checks": {},
        "clips": {},
    }
    clips = {}
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        row["inputs"] = pan.paint(sheet, *case, folder, paths["worker"])
        for key in ("source", "truth", "inputs"):
            if row[key] != ref[key]:
                raise ValueError(f"changed {key}")

        def draw(which, mode):
            stage = pan.run(paths[which], folder, side, history, mode)
            frame = folder / "output"
            return frame, {"phase": stage, "picture": pan.digest(frame)}

        for role, (exe, mode) in ROUTES.items():
            if role == "trial_npu":
                # Rebuild the response stream for the new integer model from the same input.
                changed = pan.paint(sheet, *case, folder, paths["trial_worker"])
                row["trial_replies"] = changed["replies"]
                if dict(changed, replies=row["inputs"]["replies"]) != row["inputs"]:
                    raise ValueError("different trial inputs")
            picture, entry = draw(exe, mode)
            row["results"][role] = dict(
                entry, metrics=pan.score(picture, truth, number)
            )
            if role in TRIALS and number in view.PATCHES:
                clips[role] = view.track(picture, number)
                row["clips"][role] = digest(clips[role])
            picture.unlink()
            if role in VERIFY:
                picture, check = draw(VERIFY[role], mode)
                if check != entry:
                    raise ValueError(f"draws disagree on {case} {role}")
                row["checks"][role] = check
                picture.unlink()
    verify(row, case, ref)
    return row, clips


def verify(row, case, ref):
    if (
        row["case"] != list(case)
        or list(map(type, row["case"])) != [int, int, bool, bool]
        or any(row[k] != ref[k] for k in ("source", "truth", "inputs"))
    ):
        raise ValueError("missing, reordered or changed input")
    _hashes(row["trial_replies"])
    if row["trial_replies"] == row["inputs"]["replies"]:
        raise ValueError("trial used baseline replies")
    if set(row["results"]) != set(ROUTES) or set(row["checks"]) != set(VERIFY):
        raise ValueError("missing routes or repeats")
    if set(row["clips"]) != (set(TRIALS) if case[0] in view.PATCHES else set()):
        raise ValueError("missing clip digest")
    _hashes(*row["clips"].values())
    for role, item in row["results"].items():
        power = scores.check_scores(item, case[-1], exact=True)
        base = ref["results"]["full" if role == "full" else "gpu"]
        if item["phase"] != base["phase"] or power != base["metrics"][0][3]:
            raise ValueError("changed phase decisions or reference")
        if role in VERIFY and row["checks"][role] != {
            k: item[k] for k in ("phase", "picture")
        }:
            raise ValueError("replays disagree")
    for arm in ("gpu", "npu"):
        if row["results"][arm]["picture"] == row["results"]["trial_" + arm]["picture"]:
            raise ValueError("unchanged output stream")


def identity(pins):
    if set(pins) != set(BINARIES) or len(set(pins.values())) != len(BINARIES):
        raise ValueError("missing or reused replay")
    _hashes(*pins.values())


def audit(data, folder, *, reference=None):
    if data["validation"] != pan.VALIDATION or data["parent"] != pan.digest(
        folder / "natural-motion-27.json"
    ):
        raise ValueError("changed comparison bank")
    refs = lookup(folder)
    identity(data["files"])
    headers = data["weights"]
    if set(headers) != set(WEIGHTS) or len(set(headers.values())) != len(WEIGHTS):
        raise ValueError("missing or reused weights")
    _hashes(*headers.values())
    if reference is not None:
        bank.validate(reference)
        if (
            reference["meta"]["pilot"]
            or reference["weights"] != headers
            or any(
                data["files"][k] != reference["files"][k]
                for k in (
                    "full",
                    "check_full",
                    "current",
                    "worker",
                    "trial",
                    "trial_worker",
                )
            )
        ):
            raise ValueError("different models from the scale comparison")
    seen = set()
    for row, case in zip(data["rows"], scores.schedule(), strict=True):
        verify(row, case, refs[case])
        for item in (row["inputs"]["replies"], row["trial_replies"]):
            if item in seen:
                raise ValueError("reused reply stream")
            seen.add(item)
    return {tuple(r["case"]): r for r in data["rows"]}


def read_strips(folder, case, row):
    with np.load((folder / name(case)).with_suffix(".npz"), allow_pickle=False) as d:
        if set(d.files) != set(TRIALS):
            raise ValueError("unexpected region set")
        out = []
        for k in TRIALS:
            frames = d[k]
            if (
                frames.shape
                != (len(view.PATCHES[case[0]]), view.COUNT, view.HEIGHT, view.WIDTH)
                or frames.dtype != np.uint8
                or digest(frames) != row["clips"][k]
            ):
                raise ValueError("altered trial region")
            out.append(frames)
    return np.stack(out)


class Trials:
    """A viewer may only mix trials and R8 regions from these exact replays."""

    def __init__(self, folder, document, evidence=view.EVIDENCE, *, reference=None):
        self.folder = folder
        self.rows = audit(document, evidence, reference=reference)
        self.files = {k: document["files"][k] for k in view.BINARIES}

    def read(self, case, meta, index):
        row = self.rows[case]
        if meta["files"] != self.files or any(
            meta[k] != row[k] for k in ("case", "inputs", "source", "truth")
        ):
            raise ValueError("mismatched R8 replay")
        for token in ("full", "matched", "gpu", "npu"):
            if any(
                meta["results"][token][k] != row["results"][token][k]
                for k in ("phase", "picture")
            ):
                raise ValueError("mismatched R8 frame")
        return read_strips(self.folder, case, row)[:, index]


def fingerprints(paths, weights):
    """Require both host replays to include the declared weight tables."""
    pins = files(paths)
    identity(pins)
    headers = dict(zip(WEIGHTS, weights, strict=True))
    stamps = {k: pan.digest(v) for k, v in headers.items()}
    bank.checksums(stamps, WEIGHTS)
    for role, header in headers.items():
        pipeline, worker = bank.KEYS[role]
        bank.match_tables(paths[worker or pipeline], header, integer=bool(worker))
    return pins, stamps


def generate(a):
    refs = lookup(a.evidence)
    paths = {k: getattr(a, k) for k in BINARIES}
    pins, weights = fingerprints(paths, a.weights)
    data = pan.load_validation(a.bank)
    a.out.mkdir(exist_ok=True, parents=True)
    for number in a.sheets or range(pan.SHEETS):
        sheet = pan.source(data, number)
        for case in scores.schedule():
            if case[0] != number:
                continue
            target = a.out / name(case)
            if target.exists():
                old = json.loads(target.read_bytes())
                verify(old["row"], case, refs[case])
                if old["files"] != pins or old["weights"] != weights:
                    raise ValueError("binary or model changed")
                if old["row"]["clips"]:
                    read_strips(a.out, case, old["row"])
                continue
            row, clips = record(sheet, case, paths, refs[case])
            if clips:
                with target.with_suffix(".npz").open("xb") as dst:
                    np.savez_compressed(dst, **clips)
                read_strips(a.out, case, row)
            with target.open("x") as dst:
                json.dump(
                    {"files": pins, "weights": weights, "row": row},
                    dst,
                    allow_nan=False,
                )
            print(target.name, flush=True)
    if (pins, weights) != fingerprints(paths, a.weights):
        raise ValueError("binary or model changed during the run")


def collect(folder, evidence):
    out = {
        "validation": pan.VALIDATION,
        "parent": pan.digest(evidence / "natural-motion-27.json"),
        "rows": [],
    }
    for case in scores.schedule():
        data = json.loads((folder / name(case)).read_bytes())
        for k in ("weights", "files"):
            if out.setdefault(k, data[k]) != data[k]:
                raise ValueError("changed inputs")
        row = data["row"]
        out["rows"].append(row)
        if row["clips"]:
            read_strips(folder, case, row)
    audit(out, evidence)
    return out


def stats(rows, setting, role, period="pan"):
    matching = [rows[(n, *setting)]["results"][role] for n in range(pan.SHEETS)]
    return scores.pool(matching, period)


def summary(rows):
    print("scale footprint mode route  PSNR  motion  fine contrast other")
    for side, area, history in itertools.product(
        scores.SIDES, scores.FLAGS, scores.FLAGS
    ):
        for k in ROUTES:
            y = stats(rows, (side, area, history), k)
            print(
                side / 2,
                "area" if area else "center",
                "jitter" if history else "single",
                k,
                *(
                    f"{y[i]:.4f}"
                    for i in ("psnr", "motion", "fine", "contrast", "other")
                ),
            )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--evidence", type=Path, default=view.EVIDENCE)
    sub = p.add_subparsers(dest="command", required=True)
    gen = sub.add_parser("render")
    gen.add_argument("out", type=Path)
    gen.add_argument("bank", type=Path)
    for role in BINARIES:
        gen.add_argument("--" + role.replace("_", "-"), type=Path, required=True)
    gen.add_argument(
        "--weights",
        type=Path,
        nargs=len(WEIGHTS),
        metavar=tuple(WEIGHTS),
        required=True,
    )
    gen.add_argument("--sheets", type=int, nargs="+", choices=range(pan.SHEETS))
    sc = sub.add_parser("score")
    sc.add_argument("ledger", type=Path)
    sc.add_argument("--collect", type=Path)
    pack = sub.add_parser("pack")
    pack.add_argument("ledger", type=Path)
    pack.add_argument("old", type=Path)
    pack.add_argument("new", type=Path)
    pack.add_argument("page", type=Path)
    pack.add_argument("--compact", action="store_true")
    pack.add_argument("--gallery", action="store_true")
    for command in (sc, pack):
        command.add_argument("--reference", type=Path)
    a = p.parse_args()
    if a.command == "render":
        return generate(a)
    reference = bank.load(a.reference) if a.reference else None
    if a.command == "pack":
        extra = Trials(a.new, bank.load(a.ledger), a.evidence, reference=reference)
        html = view.build(
            a.old,
            lookup(a.evidence),
            gallery=a.gallery,
            compact=a.compact,
            trials=extra,
        )
        with a.page.open("x", encoding="utf-8") as out:
            out.write(html)
        return
    data = collect(a.collect, a.evidence) if a.collect else bank.load(a.ledger)
    rows = audit(data, a.evidence, reference=reference)
    if a.collect:
        if a.ledger.exists():
            raise FileExistsError(a.ledger)
        bank.write(a.ledger, data)
    summary(rows)


if __name__ == "__main__":
    main()
