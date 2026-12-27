"""Keep the surface identity and fractional screen coverage with the reference."""

BASE = {"truth.rgba": 4, "flow.bin": 4, "id.bin": 1}
SURFACES = {"instance.u32": 4, "coverage.r8": 1}


def planes(folder, pixels=None):
    """Return all reference planes, rejecting incomplete and broken pairs.

    Older renderers and archived streams have neither sidecar. A broken
    link still means a witnessed render was intended, never a class run.
    """
    files = BASE.copy()
    if any((folder / name).exists() or (folder / name).is_symlink() for name in SURFACES):
        files.update(SURFACES)
    if pixels is None:
        pixels = (folder / "id.bin").stat().st_size
    for name, stride in files.items():
        path = folder / name
        if pixels <= 0 or not path.is_file() or path.stat().st_size != pixels * stride:
            raise ValueError(f"incomplete {name}")
    return files


def checked(files, scores, match="auto"):
    """Reject a stale scorer which silently ignores the new inputs."""
    if "instance.u32" in files:
        expected = "support" if match == "auto" else match
        if scores.get("visibility", {}).get("match") != expected:
            raise ValueError(f"missing visibility results for match={expected}")
    elif "visibility" in scores or match not in ("auto", "class"):
        raise ValueError("visibility results and reference planes disagree")
    return scores
