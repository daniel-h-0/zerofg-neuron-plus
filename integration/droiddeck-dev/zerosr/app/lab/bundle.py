"""Package only the reviewed, signed runtime, installer and tester instructions."""
import hashlib
from pathlib import Path
import sys
import zipfile

from install import FILENAME, HERE, inputs


def bundle(folder):
    meta = inputs(folder)
    files = {k: (folder/k).read_bytes() for k in ("lab.json", FILENAME)}
    guide = (HERE/"README.md").read_text(encoding="utf8")
    identity = (f'**This ZIP requires DroidDeck `{meta["baseCommit"][:7]}`.** '
                f'Base APK SHA-256 `{meta["base"]}`.\n\n')
    if guide.count("## Requirements") != 1:
        raise ValueError("tester guide missing build identity section")
    files["README.md"] = guide.replace("## Requirements", identity+"## Requirements").encode("utf8")
    installer = (HERE/"install.py").read_text(encoding="utf8")
    for key in ("apk", "base", "certificate"):
        name = "DISTRIBUTED_" + key.upper()
        placeholder = name + " = None"
        if installer.count(placeholder) != 1:
            raise ValueError("installer pin missing")
        installer = installer.replace(placeholder, f'{name} = "{meta[key]}"')
    files["install.py"] = installer.encode()
    output = folder/f'Zero-Lab-02-{meta["baseCommit"][:7]}.zip'
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    with zipfile.ZipFile(output) as z:
        if set(z.namelist()) != set(files) or any(z.read(n) != b for n,b in files.items()):
            raise ValueError("bundle verification failed")
    print(hashlib.sha256(output.read_bytes()).hexdigest(), output)


if __name__ == "__main__":
    bundle(Path(sys.argv[1]))
