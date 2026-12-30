"""Audit Glide observations and recompute pooled RMS against matched controls."""

import json
import re

import numpy as np
import recurrent_checks as small
import recurrent_glide as glide
import recurrent_pan as pans
import recurrent_skip as skips
import recurrent_subpixel as sub

RECORD = small.RECORD.parent / "glide.json"
RATIOS = RECORD.with_name("glide-scales.json")
WIDTHS = (128, 192, 240, 252, 260, 272, 288, 320)
BOTH = ("glide_gpu", "glide_worker")
ARMS = ("full", "balanced_worker", *BOTH)
WIDE = (*ARMS, "balanced_gpu", *glide.CONTROLS)
CONTROLS = ("sizes", "directions", "orders", "fraction")
require = small.require


def vector(values, length, *, signed=False):
    a = np.asarray(values, float)
    require(a.shape == (length,) and np.isfinite(a).all())
    require(signed or np.min(a) >= 0)


def check_votes(row, arms):
    require(row["results"].keys() == set(arms))
    require(row["inputs"].keys() == {"labels", "replies", "input"})
    for x in row["inputs"].values():
        small.digest(x)
    for a in row["results"].values():
        small.digest(a["picture"])
        require(re.fullmatch("[0-3]{25}", a["phase"]))
    if set(BOTH) <= set(arms):
        require(row["results"][BOTH[0]]["phase"] == row["results"][BOTH[1]]["phase"])


def check_wide(rows):
    todo = {
        (i, covered) for i in range(len(sub.VELOCITIES)) for covered in (False, True)
    }
    refs = {}
    for row in rows:
        key = tuple(row["case"])
        require(key in todo)
        todo.remove(key)
        i, covered = key
        require(type(covered) is bool and tuple(row["step"]) == sub.VELOCITIES[i])
        for k in ["source", "truth"]:
            small.digest(row[k])
        check_votes(row, WIDE)
        for mode in glide.CONTROLS:
            require(
                row["results"][mode]["phase"] == row["results"]["glide_worker"]["phase"]
            )
        for a in row["results"].values():
            metrics = a["metrics"]
            require(len(metrics) == 6)
            for j, (m, n) in enumerate(
                zip(metrics, (12, 11, 8, 12, 12, 12), strict=True)
            ):
                vector(m, n, signed=(j == 4))
            require(min(metrics[5]) > 0)
            ref = (row["source"], row["truth"], row["inputs"]["labels"], metrics[5])
            require(refs.setdefault(i, ref) == ref)
    require(not todo)


def check_recovery(rows, name):
    require(len(rows) == (32 if name == "skip" else 16))
    for i, row in enumerate(rows):
        scene, offset, start, _ = skips.trajectory(i, name == "extra", name == "stop")
        require(row["event"] == ("stop" if name == "stop" else "skip"))
        require(row["info"] == scene and row["offset"] == offset)
        check_votes(row, ARMS)
        for a in row["results"].values():
            require(a["wrong"] == skips.wrong(a["phase"], offset))
            vector(a["ms"], 32 - start)


def verify_ratios(rows, fraction):
    # Resample the original small pans, changing only input dimensions
    # and the width of the source-pixel footprint. Keep the same targets.
    refs = {r["info"]["index"]: r for r in fraction}
    require(len(refs) == 12)
    todo = {(w, i) for w in WIDTHS for i in refs}
    seen = set()
    for row in rows:
        info = row["info"]
        w, i = info["size"][0], info["index"]
        require((w, i) in todo)
        todo.remove((w, i))
        ref = refs[i]
        require(info == dict(ref["info"], size=[w, w * 3 // 4]))
        require(row["truth"] == ref["truth"])
        check_votes(row, (*BOTH, "balanced_gpu", "balanced_worker"))
        require(row["inputs"]["labels"] == ref["inputs"]["labels"])
        source = row["inputs"]["input"]
        require(source not in seen)
        seen.add(source)
        for result in row["results"].values():
            vector(result["ms"], 3)
        for k in BOTH:
            a, b = row["results"][k], row["results"][k.replace("glide", "balanced")]
            if a["picture"] == b["picture"]:
                require(a["ms"] == b["ms"])
    require(not todo)
    return rows


def paired(obj, base):
    # Pair against the original observations by all three inputs. Refuse
    # a repeated sheet even when the label and response streams are valid.
    for group in ("integer", *CONTROLS):
        expected = {r["inputs"]["input"]: r for r in base[group]}
        require(len(expected) == len(base[group]))
        for row in obj[group]:
            ref = expected.pop(row["inputs"]["input"], None)
            require(ref is not None)
            require(
                {k: v for k, v in ref.items() if k != "results"}
                == {k: v for k, v in row.items() if k != "results"}
            )
            arms = BOTH if group not in ("directions", "orders") else ("glide_worker",)
            check_votes(row, arms)
            if group == "integer":
                for x in row["results"].values():
                    a = np.asarray(x["metrics"])
                    require(a.shape == (20, 6) and np.isfinite(a).all())
                    require(a[:, [0, 1, 2, 3, 5]].min() >= 0)
                    require(
                        np.array_equal(
                            a[:, 3], np.array(ref["results"]["full"]["metrics"])[:, 3]
                        )
                    )
                    require(
                        np.allclose(
                            a[:, 2],
                            a[:, 3] - 2 * a[:, 4] + a[:, 5],
                            rtol=1.0e-5,
                            atol=1.0e-6,
                        )
                    )
            elif group == "fraction":
                for x in row["results"].values():
                    vector(x["ms"], 3)
            else:
                small.sample(row, set(arms))
            yield group, {**row, "results": {**ref["results"], **row["results"]}}
        require(not expected)


def verify(obj):
    require(
        set(obj) == {"programs", "wide", "integer", "skip", "extra", "stop", *CONTROLS}
    )
    old = pans.verify(json.loads(pans.RECORD.read_bytes()))
    prior = small.verify(json.loads(small.RECORD.read_bytes()))
    require(
        obj["programs"].keys()
        == {"glide", "balanced", "full", "worker", *glide.CONTROLS}
    )
    for value in obj["programs"].values():
        small.digest(value)
    require(len(set(obj["programs"].values())) == len(obj["programs"]))
    for k in ("balanced", "full", "worker"):
        require(obj["programs"][k] == old["programs"][k])
    require(obj["programs"]["glide"] not in old["programs"].values())
    check_wide(obj["wide"])
    for k in ("skip", "extra", "stop"):
        check_recovery(obj[k], k)
    out = {**obj, **{k: [] for k in ("integer", *CONTROLS)}}
    for k, row in paired(obj, dict(prior, integer=old["rows"])):
        out[k].append(row)
    return out


def pool(rows, k, group):
    stats = [v["results"][k] for v in rows]
    if group == "wide":
        return np.sqrt(
            np.mean([[np.mean(q) for q in r["metrics"][:4]] for r in stats], 0)
        )
    if group == "integer":
        return np.sqrt(np.array([r["metrics"] for r in stats])[:, 8:, :3].mean((0, 1)))
    if group == "fraction":
        return np.sqrt(np.mean([r["ms"] for r in stats], 0))
    if group in ("directions", "sizes"):
        return np.sqrt(np.mean([r["metrics"][:3] for r in stats], 0))
    raise ValueError("unknown metric")


def recovery(rows, k):
    pre = post = clean = 0
    for row in rows:
        start = 32 - len(row["results"][k]["ms"])
        bad = row["results"][k]["wrong"]
        pre += sum(i < start for i in bad)
        post += sum(i >= start for i in bad)
        clean += not any(i >= start for i in bad)
    ms = np.asarray([r["results"][k]["ms"][:6] for r in rows])
    return pre, post, clean, np.sqrt(ms.mean(0))


def report(data):
    for group in ("wide", "integer", "fraction", "directions"):
        for foot in (False, True):
            rows = [
                r
                for r in data[group]
                if (r["case"][-1] if "case" in r else r["info"]["foot"] > 0) == foot
            ]
            for side in (3,) if group != "integer" or foot else (3, 4):
                subset = [r for r in rows if group != "integer" or r["case"][1] == side]
                ref = pool(subset, "full", group)
                for key in WIDE:
                    if key not in subset[0]["results"]:
                        continue
                    result = pool(subset, key, group)
                    print(
                        group,
                        side,
                        foot,
                        key,
                        result.round(4),
                        ((result / ref - 1) * 100).round(2),
                    )
                if group == "wide":
                    steady = [
                        r for r in subset if r["results"]["full"]["phase"] == "0" * 25
                    ]
                    for key in BOTH:
                        delta = (
                            pool(steady, key, group) / pool(steady, "full", group) - 1
                        )
                        print(
                            "Full always in phase",
                            foot,
                            key,
                            len(steady),
                            (100 * delta).round(2),
                        )
    for group in ("skip", "extra", "stop"):
        for k in ARMS:
            pre, post, clean, ms = recovery(data[group], k)
            print(group, k, pre, post, clean, ms.round(3))
    for event in small.EVENTS:
        print(
            event,
            [
                sum(
                    len(r["results"][k]["wrong"])
                    for r in data["orders"]
                    if r["event"] == event
                )
                for k in ("r8_worker", "balanced_worker", "glide_worker")
            ],
        )
    for route in ("gpu", "worker"):
        vals = [
            np.sqrt(
                np.array(r["results"]["glide_" + route]["metrics"][:3])
                / np.array(r["results"]["r8_" + route]["metrics"][:3])
            )
            for r in data["sizes"]
        ]
        print("worst size vs R8", route, ((np.max(vals, 0) - 1) * 100).round(3))


def ratios(rows):
    for width in WIDTHS:
        subset = [row for row in rows if row["info"]["size"][0] == width]
        for key in BOTH:
            old = key.replace("glide", "balanced")
            same = sum(
                r["results"][key]["picture"] == r["results"][old]["picture"]
                for r in subset
            )
            delta = pool(subset, key, "fraction") / pool(subset, old, "fraction") - 1
            per_clip = np.array(
                [
                    pool([r], key, "fraction") / pool([r], old, "fraction") - 1
                    for r in subset
                ]
            )
            print(
                "width",
                width,
                key,
                "identical",
                same,
                "vs Balanced %",
                (100 * delta).round(2),
                "worst %",
                (100 * per_clip.max(0)).round(2),
            )


if __name__ == "__main__":
    data = verify(json.loads(RECORD.read_bytes()))
    report(data)
    ratios(verify_ratios(json.loads(RATIOS.read_bytes()), data["fraction"]))
