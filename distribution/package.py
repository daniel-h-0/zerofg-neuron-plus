"""Package the checked files from build.sh. No host binaries or SDK directories."""
import argparse
import hashlib
from pathlib import Path
import re
import zipfile


def package(platform, build, output):
    names = {"README.md", "NOTICE.md"}
    if platform == "windows":
        names.add("Demo.cmd")
        names.update(f"{tool}{h}.exe" for h in (720, 1080) for tool in ("footage", "pair"))
    else:
        names.update(("inline.h", "libzfn.a", "NeuronPlus.cmake", "INLINE.md"))
        names.update(f"{h}/{tool}" for h in (720, 1080) for tool in ("owner", "probe", "libresident_skel.so"))
    entries = {}
    for line in (build / "SHA256SUMS.txt").read_text("ascii").splitlines():
        digest, name = line.split("  ./")
        if name not in names or name in entries:
            raise ValueError("unexpected entry " + name)
        data = (build / name).read_bytes()
        if not data or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError("mismatched input " + name)
        if re.search(br"(?i)(/mnt/[a-z]/|[a-z]:[\\/]Users[\\/]|/home/|/tmp/tmp\.)", data):
            raise ValueError("host path in " + name)
        if name in ("INLINE.md", "NOTICE.md"):
            # Keep source-only references readable outside the checkout.
            data = re.sub(rb"\[([^]]+)\]\((?!https://|inline\.h\))([^)]+)\)", rb"\1 (source file `\2`)", data)
        entries[name] = data
    if set(entries) != names:
        raise ValueError("missing build products")
    entries["LICENSE-ZeroFG.txt"] = (Path(__file__).resolve().parents[1] / "third_party/ZeroFG/LICENSE").read_bytes()
    entries["SHA256SUMS.txt"] = "".join(
        hashlib.sha256(entries[name]).hexdigest()+"  "+name+"\n" for name in sorted(entries)
    ).encode("ascii")
    with zipfile.ZipFile(output, "x") as archive:
        for name, data in sorted(entries.items()):
            info = zipfile.ZipInfo(name)
            info.create_system = 3
            info.external_attr = (0o100755 if name.endswith(("/probe", "/owner")) else 0o100644) << 16
            archive.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(output) as archive:
        if archive.testzip() or any(archive.read(name) != value for name, value in entries.items()):
            raise ValueError("invalid archive")
    print(hashlib.sha256(output.read_bytes()).hexdigest(), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("windows", "android"))
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    package(**vars(parser.parse_args()))
