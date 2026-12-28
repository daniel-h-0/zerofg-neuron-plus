"""Build a private specialist comparison, with an optional embedded preview.

Input is the tracking-models evidence, never an arbitrary list of URLs.
The streaming page uses approved sibling images. The preview embeds short
lossless crops and provides a link to the matching full view.
"""

import argparse
import base64
import html
import io
import json
import urllib.parse
from pathlib import Path

import tracking_control_frames as neutral
import tracking_detail as detail
import tracking_models as models

SCENES = {
    "acecloud2": "Ace Combat 7 · Clouds F1",
    "acecloud": "Ace Combat 7 · Clouds H4",
    "aceflight": "Ace Combat 7 · Flight K2",
    "aceapproach": "Ace Combat 7 · Approach J2",
    "aceturn": "Ace Combat 7 · Turn H4",
    "acewing": "Ace Combat 7 · Wing K1",
    "sky13pan": "Skyrim · Lab 13 pan",
    "sky13walk": "Skyrim · Lab 13 walk",
    "sky13rest": "Skyrim · Lab 13 at rest",
    "sky8slow": "Skyrim · Lab 8 slow turn",
    "sky6pan": "Skyrim · Lab 6 pan",
    "sky7walk": "Skyrim · Lab 7 walk",
}
PAGES = {
    "original": "Original game frames",
    "panel": "Lab 13 specialists",
    "motion": "Moving detail",
    "focus": "Canopy and sky",
    "ratios": "Scale sweep",
    "clips": "Game crops",
    "results": "Results",
    "choices": "Blind test",
    "switch": "One-pixel changes",
    "games": "Resampled games",
    "inset": "1.5× crops",
    "index": "Rendered scenes",
    "sizes": "Render sizes",
    "sharpening": "Sharpening",
}
GPU, NPU = "raw-single_gpu", "raw-single_npu_reference"
GJ, NJ = "rgss-r7_gpu", "rgss-r7_npu_reference"
RG, RN = "rgss-r6_gpu", "rgss-r6_npu_reference"
FULL, AUTO, KNOWN = "raw-full", "rgss-auto_full", "rgss-full"
LABELS = {
    FULL: "Lab 13 Full · centered",
    GPU: "GPU · centered",
    NPU: "NPU · centered",
    AUTO: "Lab 13 Full · jitter auto",
    GJ: "R7 GPU · jitter auto",
    NJ: "R7 NPU · jitter auto",
    KNOWN: "Lab 13 Full · jitter known",
    RG: "R6 GPU · jitter auto",
    RN: "R6 NPU · jitter auto",
    "raw-matched_gpu": "13 Full · centered · R7 filter",
    "raw-matched_npu": "13 NPU · centered · R7 filter",
    "rgss-matched_gpu": "13 Full · jitter auto · R7 filter",
    "rgss-matched_npu": "13 NPU · jitter auto · R7 filter",
    "raw-npu13": "Lab 13 NPU · centered",
    "rgss-npu13": "Lab 13 NPU · jitter known",
    **{
        mode + "-" + k: f"{name} · {title}"
        for mode, title in (("raw", "centered"), ("rgss", "jitter known"))
        for k, name in (
            ("gpu", "First GPU"),
            ("npu_reference", "First NPU"),
            ("same_gpu", "13 Full + First filter"),
            ("same_npu", "13 NPU + First filter"),
        )
    },
    "truth": "Reference",
}
RECIPES = (
    ("GPU single", FULL, GPU),
    ("NPU single", FULL, NPU),
    ("GPU jitter", AUTO, GJ),
    ("NPU jitter", AUTO, NJ),
    ("Full known", KNOWN, NJ),
    ("Full tracking", KNOWN, AUTO),
    ("R6 vs R7", RN, NJ),
    ("Add GPU history", GPU, GJ),
    ("Add NPU history", NPU, NJ),
    ("GPU network", "raw-matched_gpu", GPU),
    ("NPU network", "raw-matched_npu", NPU),
    ("GPU network · jitter", "rgss-matched_gpu", GJ),
    ("NPU network · jitter", "rgss-matched_npu", NJ),
    ("NPU vs Full · same filter", "raw-matched_gpu", NPU),
    ("NPU vs Full · same filter · jitter", "rgss-matched_gpu", NJ),
)
BASE, BASE_JITTER = "raw-neutral", "rgss-neutral"
CONTROL_LABELS = {
    BASE: "No correction · centered",
    BASE_JITTER: "No correction · jitter auto",
}
CONTROL_PAIRS = (
    ("Isolate GPU · centered", BASE, GPU),
    ("Isolate NPU · centered", BASE, NPU),
    ("Isolate GPU · jitter", BASE_JITTER, GJ),
    ("Isolate NPU · jitter", BASE_JITTER, NJ),
)
# x, y, first frame. Fixed diagnostic views, excluded from metric selection.
PATCHES = {
    "acecloud2-640x360": (695, 577, 14),
    "acecloud2-852x480": (1037, 574, 55),
    "sky13pan-640x360": (525, 392, 14),
    "sky13pan-852x480": (524, 392, 14),
}
PREVIEW = {FULL, GPU, NPU, AUTO, GJ, NJ, KNOWN, RN, "truth"}


def jump(clip, a, b, f, *, z=1, x=0.5, y=0.5):
    return {"clip": clip, "a": a, "b": b, "f": f, "z": z, "x": x, "y": y}


def marks(controls=False):
    wing, hud, grass, tree = PATCHES
    extra = {}
    if controls:
        extra["correction"] = jump(grass, BASE, GPU, 14, z=8, x=605 / 1280, y=437 / 720)
        extra["correction15"] = jump(
            hud, BASE_JITTER, NJ, 60, z=8, x=1117 / 1278, y=619 / 720
        )
    return {
        **extra,
        "wing": jump(wing, AUTO, NJ, 16, z=8, x=775 / 1280, y=622 / 720),
        "hud": jump(hud, RN, NJ, 60, z=8, x=1117 / 1278, y=619 / 720),
        "tracker": jump(hud, AUTO, NJ, 60, z=8, x=1117 / 1278, y=619 / 720),
        "known": jump(hud, KNOWN, NJ, 60, z=8, x=1117 / 1278, y=619 / 720),
        "phase": jump(hud, KNOWN, AUTO, 60, z=8, x=1117 / 1278, y=619 / 720),
        "grass": jump(grass, FULL, GPU, 14, z=8, x=605 / 1280, y=437 / 720),
        "grass15": jump(tree, FULL, GPU, 14, z=8, x=604 / 1278, y=437 / 720),
        "network": jump(
            grass, "raw-matched_gpu", GPU, 14, z=8, x=605 / 1280, y=437 / 720
        ),
        "npu": jump(grass, "raw-matched_npu", NPU, 14, z=8, x=605 / 1280, y=437 / 720),
        "npu-full": jump(
            grass, "raw-matched_gpu", NPU, 14, z=8, x=605 / 1280, y=437 / 720
        ),
        "centered": jump(wing, FULL, NPU, 16),
        "flight": jump("aceflight-640x360", FULL, GPU, 28),
        "motion": jump("acecloud-640x360", AUTO, GJ, 24),
        "pan": jump(tree, RG, GJ, 14),
        "history": jump(tree, NPU, NJ, 14),
    }


def crop(path, box):
    from PIL import Image

    with Image.open(path) as im:
        if im.width < box[2] or im.height < box[3]:
            raise ValueError("crop outside replay")
        rgb = im.crop(box).convert("RGB")
    with io.BytesIO() as buf:
        rgb.save(buf, "WEBP", lossless=True, method=5)
        buf.seek(0)
        with Image.open(buf) as check:
            if check.convert("RGB").tobytes() != rgb.tobytes():
                raise ValueError("preview re-encoding changed pixels")
        return "data:image/webp;base64," + base64.b64encode(buf.getvalue()).decode(
            "ascii"
        )


def preview_box(name, *, compact, controls):
    """Trim context in the embedded page without scaling the scored pixels."""
    x, y, _ = PATCHES[name]
    width, height = 160, 90
    if compact:
        if name.startswith("sky13pan-"):
            width, height = 80, 45
        elif controls:
            width, height = 128, 72
    x += (160 - width) // 2
    y += (90 - height) // 2
    return x, y, x + width, y + height


def clip(doc, row, locations, frames=None, *, compact=False, controls=None):
    scene, size = row["clip"], row["size"]
    name = scene + "-" + size
    full_width = 1280 if size == models.SIZES[0] else 1278
    total = row["raw"]["corrected"] - models.FIRST
    streams = {}
    result = {
        "scene": scene,
        "title": SCENES[scene],
        "size": size,
        "fullWidth": full_width,
        "width": full_width,
        "height": 720,
        "first": models.FIRST,
        "n": total,
        "total": total,
        "streams": streams,
    }
    if frames:
        start = PATCHES[name][2]
        box = preview_box(name, compact=compact, controls=bool(controls))
        x, y, right, bottom = box
        width, height = right - x, bottom - y
        if start < models.FIRST or start + 8 > models.FIRST + total:
            raise ValueError("preview outside scored frames")
        result.update(width=width, height=height, crop=[x, y], first=start, n=8)
    trials = doc["panels"][name]
    if locations.keys() != LABELS.keys():
        raise ValueError("missing named view")
    if controls:
        trials = {**trials, **controls}
        locations = {**locations, **{k: v["path"] for k, v in controls.items()}}
    for role, path in locations.items():
        if frames and role not in PREVIEW and role not in CONTROL_LABELS:
            continue
        phase = ""
        if role == "truth":
            picture = {"kind": "truth", "scores": [0, 0, 1, None, None, None]}
        else:
            mode, arm = role.split("-", 1)
            if role in trials:
                rec = trials[role]
                errors = rec["error"]
                video = rec["video"]
                phase = rec["phase"]
            else:
                _, errors, video = models.original(row[mode]["scores"][arm])
            values = [errors[0], errors[2], errors[3], *video]
            picture = {
                "kind": "centered" if mode == "raw" else "jitter",
                "phase": phase,
                "scores": [round(value, 8) for value in values],
            }
        if frames:
            picture["images"] = [
                crop(frames / path / f"{i}.webp", box) for i in range(start, start + 8)
            ]
        else:
            picture["path"] = path
        streams[role] = picture
    return result


def navigation(active_page="panel"):
    links = []
    menu = []
    for page, name in PAGES.items():
        selected = page == active_page
        uri = page + ".html"
        label = html.escape(name)
        active = ' aria-current="page"' if selected else ""
        links.append(f'<a{active} href="{uri}">{label}</a>')
        chosen = " selected" if selected else ""
        menu.append(f'<option{chosen} value="{uri}">{label}</option>')
    return (
        '<nav aria-label="Comparisons">' + "".join(links) + "</nav>"
        '<label id="routes">Gallery<select id="jump">'
        + "".join(menu)
        + "</select></label>"
    )


def render(clips, origin=""):
    if origin:
        url = urllib.parse.urlsplit(origin)
        if (
            url.scheme != "https"
            or not url.hostname
            or url.username is not None
            or url.password is not None
            or url.query
            or url.fragment
            or url.path != "/panel.html"
        ):
            raise ValueError("expected an HTTPS panel address")
    if not clips:
        raise ValueError("empty gallery")
    links = {}
    controls = all(CONTROL_LABELS.keys() <= c["streams"].keys() for c in clips.values())
    for name, values in marks(controls).items():
        item = clips.get(values["clip"])
        if not item or {values["a"], values["b"]} - item["streams"].keys():
            continue
        if origin:
            # A preview is already zoomed into this fixed patch.
            values.update(x=0.5, y=0.5, z=1)
        links[name] = urllib.parse.urlencode(values)
    pool = {}
    if origin:
        # Some versions produced identical pixels. Pay for each WebP once.
        def encode(stream):
            if "images" not in stream:
                return stream
            indices = [pool.setdefault(url, len(pool)) for url in stream["images"]]
            return {**stream, "images": indices}

        clips = {
            k: {
                **item,
                "streams": {name: encode(s) for name, s in item["streams"].items()},
            }
            for k, item in clips.items()
        }
    body = {
        "clips": clips,
        "images": list(pool),
        "labels": {**LABELS, **CONTROL_LABELS} if controls else LABELS,
        "recipes": RECIPES + CONTROL_PAIRS if controls else RECIPES,
        "origin": origin,
        "bookmarks": links,
        "start": "acecloud2-640x360",
    }
    return document(body)


def document(body, page="panel"):
    """Keep the recorded picture, motion, grid and error-map controls together."""
    if page not in ("clips", "panel"):
        raise ValueError("unknown replay page")
    origin = body["origin"]
    if page == "clips":
        hint = (
            "Lab 13 Full uses its own display and tracking. Full through R8 feeds "
            "the same specialist correction to R8. R8 and Trial differ only in their spatial weights. "
            "The two use 0% sharpening for centered input and 20% on the display with history. "
            "All eight pictures are lossless excerpts. Scores include the rest of the recorded window."
        )
        codec = Path(__file__).with_name("game_frames.js").read_text(encoding="utf-8")
    else:
        hint = "Lab 13 Full is the GPU specialist. Lab 13 NPU is the old integer specialist. Both receive a 20% sharpening setting. Lab 13 bypasses display sharpening on centered frames. The continuous routes use 0% for centered and 20% for jitter. R6 and R7 use the same spatial networks as R3. For Network pairs, the Lab 13 correction runs through the same filter, bounds, tracker and sharpening as its replacement. First is the original new build."
        codec = ""
    template = Path(__file__).with_name("tracking_gallery.html.in").read_text()
    payload = json.dumps(body, separators=(",", ":"), allow_nan=False).replace(
        "<", r"\u003c"
    )
    return (
        template.replace(
            "@@IMAGES@@",
            "'none'" if page == "clips" else ("data:" if origin else "'self'"),
        )
        .replace("@@NAV@@", "" if origin else navigation(page))
        .replace("@@TITLE@@", PAGES[page])
        .replace("@@READING@@", hint)
        .replace("@@GAME_FRAMES@@", codec)
        .replace(
            "@@ERROR_MAP@@",
            Path(__file__).with_name("tracking_error.js").read_text(encoding="utf-8"),
        )
        .replace("@@DATA@@", payload)
    )


def build(path, frames, origin, *, compact=False, controls=False):
    if compact and not origin:
        raise ValueError("compact mode needs a preview")
    data = json.loads(path.read_bytes())
    archived, locations, _ = models.audit(data, path.parent, frames)
    if origin and not frames:
        raise ValueError("the preview needs verified local pictures")
    diagnostics = json.loads(path.with_name("tracking-detail-27.json").read_bytes())
    if models.digest(path) != diagnostics["models"]:
        raise ValueError("different sequences for grid and grain")
    measures = detail.audit(diagnostics, path.parent)
    if controls:
        ledger = path.with_name("tracking-control-frames-27.json")
        encoded = json.loads(ledger.read_bytes())
        measured = neutral.audit(encoded, path.parent, archived, frames)
        if measured["detail"] != models.digest(
            path.with_name("tracking-detail-27.json")
        ):
            raise ValueError("controls use different quiet areas")
    result = {}
    for scene in SCENES:
        for size in models.SIZES:
            name = scene + "-" + size
            if origin and name not in PATCHES:
                continue
            stats = diagnostics["rows"][name]
            added = {}
            if controls:
                for mode, response in measured["clips"][name].items():
                    role = mode + "-neutral"
                    added[role] = {
                        **response,
                        "path": neutral.location(archived[name], mode),
                        "video": encoded["clips"][name][mode]["video"],
                    }
                    measures[name][role] = detail.reduce_stats(
                        archived[name],
                        dict(stats, routes={role: response["sums"]}),
                        role,
                    )
            result[name] = clip(
                data,
                archived[name],
                locations[name],
                frames if origin else None,
                compact=compact,
                controls=added,
            )
            result[name]["quiet"] = stats["quiet"]
            result[name]["pairs"] = stats["pairs"]
            period = "grid2" if size == models.SIZES[0] else "grid3"
            for role, stream in result[name]["streams"].items():
                if role == "truth":
                    stream["texture"] = [0, 0, 1, 0, 0, 0]
                else:
                    trial = measures[name][role]
                    stream["texture"] = [
                        round(trial[field], 8)
                        for field in (
                            period,
                            "grain",
                            "contrast",
                            "change",
                            "fine",
                            "other",
                        )
                    ]
    return render(result, origin)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--frames", type=Path, help="verify the full set of display images"
    )
    parser.add_argument(
        "--preview",
        default="",
        metavar="HTTPS_PANEL_URL",
        help="embed a lossless subset and link to the full private page",
    )
    parser.add_argument(
        "--compact",
        action="store_true",
        help="trim context to reduce the embedded file size",
    )
    parser.add_argument(
        "--controls", action="store_true", help="include zero-correction replays"
    )
    args = parser.parse_args()
    args.output.write_text(
        build(
            args.path,
            args.frames,
            args.preview,
            compact=args.compact,
            controls=args.controls,
        ),
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
