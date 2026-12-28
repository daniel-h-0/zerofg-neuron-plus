"""Reconstruct only the experimental shader inputs measured in POST_CELL.md."""
import argparse
from hashlib import sha256
import json
from pathlib import Path


def once(text, old, replacement):
    if text.count(old) != 1:
        raise ValueError(f"Ambiguous or missing original expression {old!r}")
    return text.replace(old, replacement)


def pack_groups(shader, spatial, width):
    """Read eleven consecutive groups, with an initial prefix and no partial groups."""
    shader = once(shader, "#version 450", "#version 450\n#extension GL_EXT_control_flow_attributes : require")
    shader = once(shader, "    vec4 slope[GROUPS];\n    mat4 w2[4 * GROUPS];\n    vec4 w[19 * GROUPS];\n", "")
    shader = once(shader, "    vec4 scale;", "    vec4 scale;\n    vec4 coeff[36 * GROUPS];")
    start = shader.index("    int groups = min(int(pc.out_size.z), GROUPS);")
    first = shader.index("\n", shader.index("    for (int g = 0; g < groups; ++g) {", start)) + 1
    end = shader.index("    }\n    // Two pointwise", first)
    body = shader[first:end]
    for i in range(19):
        body = once(body, f"net.w[g * 19 + {i}]", f"net.coeff[g + {i}]")
    body = once(body, "net.slope[g]", "net.coeff[g + 19]")
    for i in range(4):
        index = "g * 4" if i == 0 else f"g * 4 + {i}"
        columns = ", ".join(f"net.coeff[g + {20 + 4 * i + j}]" for j in range(4))
        body = once(body, f"net.w2[{index}]", f"mat4({columns})")

    def group(offset, nested):
        indent = "    " if nested else ""
        expr = ("j + " if nested else "") + str(36 * offset)
        code = "".join(indent + line for line in body.splitlines(True))
        return indent + "    {\n" + indent + "        int g = " + expr + ";\n" + code + indent + "    }\n"

    prefix = 11 % width
    code = "    // Every renderer push requests ZSR_GROUPS (11).\n"
    code += "".join(group(i, False) for i in range(prefix))
    code += f"    [[dont_unroll]] for (int j={36 * prefix}; j<396; j+={36 * width}) {{\n"
    code += "".join(group(i, True) for i in range(width)) + "    }\n"
    shader = shader[:start] + code + shader[end + 6:]
    target = "        float *d = (float *)(g_zsr.map + g_zsr.slot * ZSR_SLOT_BYTES);"
    spatial = once(spatial, target, target.replace("*d", "*packed") + "\n        float d[ZSR_VEC4S * 4];")
    last = "        d[3] *= 1.f - .25f*t;"
    spatial = once(spatial, last, last + """
        _Static_assert(ZSR_VEC4S == 485 && ZSR_GROUPS == 11, "unexpected learned table shape");
        memcpy(packed, d, 16);
        for (int i = 0; i < ZSR_GROUPS; ++i) {
            float *group = packed + 4 * (1 + 36*i);
            memcpy(group, d + 4 * (276 + 19*i), 19 * 16);
            memcpy(group + 4 * 19, d + 4 * (89 + i), 16);
            memcpy(group + 4 * 20, d + 4 * (100 + 16*i), 16 * 16);
        }
        memcpy(packed + 4 * 397, d + 4, 88 * 16);""")
    return shader, spatial


def generate(compositor, key, proof):
    """Stop on input drift to prevent a different model receiving the same shortcut."""
    if key not in ("ctl", "fctl", "afp2", "fafp2", "fafp3"):
        raise ValueError(key)
    control = proof["variants"]["ctl"]
    expected = {"zsr_cells.frag": control["source"], "zsr_spatial.h": control["spatial"],
                "zsr_weights.h": proof["weights"]}
    source = {}
    for name, digest in expected.items():
        raw = (compositor / name).read_bytes()
        if sha256(raw).hexdigest() != digest:
            raise ValueError("Changed input " + name)
        source[name] = raw.decode()
    shader = source["zsr_cells.frag"]
    spatial = source["zsr_spatial.h"]
    if key.endswith(("2", "3")):
        shader, spatial = pack_groups(shader, spatial, int(key[-1]))
    if key.startswith("f"):
        shader = once(shader, "return max(v, vec4(0)) + min(v, vec4(0)) * slope;", "return max(v, v * slope);")
    for field, text in (("source", shader), ("spatial", spatial)):
        if sha256(text.encode()).hexdigest() != proof["variants"][key][field]:
            raise ValueError(f"Reproduction failed for {key} {field}")
    return {"zsr_cells.frag": shader, "zsr_spatial.h": spatial}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("key")
    parser.add_argument("output", type=Path, help="new scratch directory")
    args = parser.parse_args()
    folder = Path(__file__).resolve().parent
    base = folder.parents[1]
    compositor = base / "compositor"
    if not compositor.exists():
        compositor = base / "source/compositor"
    if not compositor.is_dir():
        parser.error("Use the Zero-review source archive or a complete workspace for reproduction.")
    inputs = generate(compositor, args.key, json.loads((folder / "post-activation.json").read_bytes()))
    args.output.mkdir()
    for file, text in inputs.items():
        (args.output / file).write_bytes(text.encode())
