"""Recompute the denominators and changes in the ZeroSR phase tests."""

import hashlib
import json
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "measurements/evidence/temporal"
PHASE = json.loads((EVIDENCE / "phase-26.json").read_bytes())
RECOVERY = json.loads((EVIDENCE / "phase-recovery-26.json").read_bytes())
SPARSE = json.loads((EVIDENCE / "sparse-26.json").read_bytes())
TRACKING = json.loads((EVIDENCE / "tracking-27.json").read_bytes())
PHASE["systems"]["recovery"] = RECOVERY
PHASE["systems"].update(SPARSE["systems"])
PHASE["systems"]["minimum"] = SPARSE["rejected"]
PICTURES = {"repeat", "double", "hold", "skip", "skip2", "catch", "queue"}
STARTS = {"event": 16, "other1": 11, "other2": 17, "other3": 22}


def totals(system):
    groups = {}
    for part, rows in PHASE["systems"][system]["results"].items():
        for test, (counts, _) in rows.items():
            group = test.split("=")[0] if part in ("original", "extra") else part
            if part in STARTS:
                group = "pictures"
            groups.setdefault(group, Counter()).update(
                dict(zip(PHASE["fields"], counts, strict=True))
            )
    return groups


class PhaseEvidence(unittest.TestCase):
    def test_recovery_controls(self):
        def check_file(relative, digest):
            data = (EVIDENCE / relative).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), digest)
            return json.loads(data)

        check_file("phase-26.json", RECOVERY["phase"])
        check_file("phase-recovery-26.json", SPARSE["recovery"])
        check_file("sparse-26.json", TRACKING["sparse"])
        for filename, key in [
            ("jsr_acc_phase.frag", "shader"),
            ("jsr_acc_phase_frag.h", "header"),
        ]:
            blob = (ROOT / "compositor" / filename).read_bytes()
            self.assertEqual(SPARSE["before"][key], RECOVERY[key])
            self.assertEqual(hashlib.sha256(blob).hexdigest(), TRACKING["files"][key])
        for k in ("compared", "locked", "replay"):
            self.assertEqual(
                RECOVERY["unchanged"][k], PHASE["systems"]["revision"]["unchanged"][k]
            )
        for tag in ("sources", "recordings"):
            check_file(tag + "-26.json", RECOVERY[tag]["ledger"])
        for part, count, locked in [
            (RECOVERY["sources"], 96, 2928),
            (RECOVERY["recordings"]["sweep"], 96, 4064),
            (RECOVERY["recordings"]["device"], 16, 336),
        ]:
            self.assertEqual(part["unchanged"], {"gpu": count, "npu_reference": count})
            self.assertEqual(part["locked"], locked)
            self.assertEqual(part.get("differences", []), [])
        for arm in ("base", "gpu"):
            record = RECOVERY["resize"][arm]
            rows = check_file(f"resize-{arm}.json", record["ledger"])["rows"]
            self.assertEqual(record["unchanged"], len(rows))
            self.assertEqual(record["locked"], sum(r["locked"] for r in rows))

    def test_sparse_illumination_controls(self):
        runs = SPARSE["systems"]
        self.assertEqual(set(runs), {"r3", "r4", "sparse"})
        self.assertEqual(len({r["executable"] for r in runs.values()}), 3)
        for name, key, arm in [
            ("placement", "parent", "r3"),
            ("lighting", "lighting", "r4"),
        ]:
            data = (EVIDENCE / (name + "-26.json")).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), SPARSE[key])
            self.assertEqual(
                json.loads(data)["files"]["chain"], runs[arm]["executable"]
            )
        for arm in ("r3", "r4"):
            self.assertEqual(runs[arm]["rotations"], runs["sparse"]["rotations"])
            self.assertEqual(runs[arm]["results"], runs["sparse"]["results"])
        for key in ("library", "arm64", "charts"):
            self.assertRegex(SPARSE[key], "^[0-9a-f]{64}$")
        totals_now = totals("sparse")
        self.assertEqual(sum(g["votes"] for g in totals_now.values()), 93207)
        self.assertEqual(sum(g["prior_votes"] for g in totals_now.values()), 19614)
        self.assertFalse(any(g["prior_wrong"] for g in totals_now.values()))
        self.assertEqual(sum(g["wrong_end"] for g in totals_now.values()), 18)
        # Applying the same vote floor when few probes changed left two
        # genuinely slipped windows misaligned for the rest of the replay.
        rejected = SPARSE["rejected"]["results"]
        accepted = runs["sparse"]["results"]
        self.assertEqual(
            [
                (k, t)
                for k in accepted
                for t in accepted[k]
                if rejected[k][t] != accepted[k][t]
            ],
            [("window_shift", "9")],
        )
        counts, failed = rejected["window_shift"]["9"]
        self.assertEqual((counts[2], failed), (91, ["ac7f_cl1", "ac7i_k2"]))
        self.assertEqual(accepted["window_shift"]["9"][0][2], 23)

    def test_comparison_to_known_phase_and_unchanged_replays(self):
        revision = PHASE["systems"]["revision"]
        recordings = (EVIDENCE / "recordings-26.json").read_bytes()
        self.assertEqual(revision["recordings"], hashlib.sha256(recordings).hexdigest())
        files = json.loads(recordings)["files"]
        for k, v in [("lab13", "lab13"), ("prior", "prior"), ("revision", "detector")]:
            self.assertEqual(PHASE["systems"][k]["executable"], files[v])
        self.assertEqual(revision["header"], files["proposed_phase"])
        replay = (EVIDENCE / "continuous-26.json").read_bytes()
        matched = revision["unchanged"]
        self.assertEqual(matched["replay"], hashlib.sha256(replay).hexdigest())
        tests = [
            (m, r) for c in json.loads(replay)["cases"] for m, r in c["tests"].items()
        ]
        self.assertEqual(matched["compared"], Counter(m for m, _ in tests))
        self.assertEqual(matched["locked"], sum(r.get("locked", 0) for _, r in tests))
        self.assertEqual((len(tests), matched["locked"]), (248, 3548))

    def test_vote_counts_and_outcomes(self):
        frames = {Path(k).name: v[3] for k, v in PHASE["streams"].items()}
        sizes = {Path(k).name: v[0] for k, v in PHASE["streams"].items()}
        self.assertEqual(sizes, {k: len(v) for k, v in frames.items()})
        self.assertEqual(len(sizes), 39)
        self.assertEqual((len(PHASE["window"]), len(PHASE["window_shift"])), (11, 9))
        for arm, run in PHASE["systems"].items():
            self.assertRegex(run["rotations"], "^[0-9a-f]{64}$")
            for group, rows in run["results"].items():
                subset = PHASE[group] if group in ("window", "window_shift") else sizes
                if group in STARTS:
                    self.assertEqual(set(rows), PICTURES)
                for name, (values, failed) in rows.items():
                    count, votes, bad, first, late, tail, end, affected, pre, prior = (
                        values
                    )
                    self.assertEqual(count, len(subset))
                    self.assertEqual(len(failed), end)
                    self.assertEqual(len(set(failed) & set(subset)), end)
                    self.assertTrue(
                        0 <= end <= affected <= count
                        and first <= affected <= bad <= votes
                    )
                    self.assertTrue(
                        0 <= late <= bad and 0 <= tail <= bad and 0 <= prior <= pre
                    )
                    # Each stream starts voting after seven received pictures.
                    # A drop omits positive multiples of the given period.
                    # Frame numbers can have arbitrary starts and gaps.
                    at = 18 if group == "window_shift" else STARTS.get(group, 7)
                    if name.startswith("slip="):
                        at = int(name[5:].split(":")[0])
                    early = total = 0
                    for clip in subset:
                        n = sizes[clip]
                        skip = {"skip": 1, "skip2": 2}.get(name, 0)
                        if name.startswith("drop="):
                            skip = sum(
                                f > 0 and f % int(name[5:]) == 0 for f in frames[clip]
                            )
                        idx = at
                        if n == 30 and name == "queue":
                            idx = {"other2": 13, "other3": 14}.get(group, at)
                        early += idx - 7
                        total += n - skip - idx
                    self.assertEqual((votes, pre), (total, early), (arm, group, name))

    def test_summary(self):
        for arm, errors in [
            ("lab13", (14, 368, 179, 1051, 1836, 206, 3458)),
            ("prior", (0, 319, 86, 541, 1827, 204, 3415)),
            ("revision", (0, 307, 69, 535, 0, 41, 1928)),
            ("recovery", (0, 307, 69, 535, 0, 41, 1317)),
            ("sparse", (0, 307, 69, 527, 0, 41, 1316)),
        ]:
            t = totals(arm)
            kinds = (
                "plain",
                "lead",
                "drop",
                "slip",
                "window",
                "window_shift",
                "pictures",
            )
            self.assertEqual(tuple(t[k]["wrong"] for k in kinds), errors)
            self.assertEqual(sum(t[k]["streams"] for k in kinds), 2582)
            self.assertEqual(
                (t["pictures"]["votes"], t["pictures"]["prior_votes"]), (38142, 10362)
            )
        self.assertFalse(any(c["prior_wrong"] for c in totals("revision").values()))
        self.assertEqual(totals("revision")["pictures"]["wrong_end"], 18)
        self.assertFalse(any(c["prior_wrong"] for c in totals("recovery").values()))
        self.assertEqual(totals("recovery")["pictures"]["wrong_end"], 13)


if __name__ == "__main__":
    unittest.main()
