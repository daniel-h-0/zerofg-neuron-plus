"""Generate jitter_dci_sizes.h: the size of every structure that may extend
VkDeviceCreateInfo and that the layer's Vulkan header defines.

The layer copies the leading part of an application's VkDeviceCreateInfo
pNext chain, so it needs each structure's size by sType. Only pairs whose
structure type and sType enumerant both exist in the header the layer is
compiled against are emitted (as `sizeof(Type)` and the enumerant name, so the
compiler checks every entry). Everything else is listed as dropped.

With --registry (vk.xml) the registry is the source of truth for which
structures extend VkDeviceCreateInfo and for each one's sType; the naming rule
below is only a cross-check. Without it, the candidates are taken from the
header alone (every sType-bearing VkPhysicalDevice*Features* struct and the
Vk*DeviceCreateInfo* structs) and the sType enumerant is derived from the type
name by the naming rule.

With --registry-layouts, structures the header lacks (newer extensions a
current DXVK may chain, such as maintenance7 or Vulkan 1.4) are added by sType
number with the size their vk.xml member list gives on a 64-bit target, for
non-provisional Vulkan structures whose every member has a known layout.
layer_tests/dci_sizes_check.c compares each such size with sizeof under a
header that defines the structure.

Usage (the committed table):
  python gen_dci_sizes.py --header <ndk>/sysroot/usr/include/vulkan/vulkan_core.h \
      --registry <Vulkan-Headers>/registry/vk.xml --registry-layouts --out jitter_dci_sizes.h
"""
from __future__ import annotations

import argparse
import hashlib
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

TARGET = "VkDeviceCreateInfo"


# The registry's sType naming rule, as Vulkan-Docs implements it in
# scripts/vkconventions.py (generate_structure_type_from_name), reproduced
# here from memory: split the name into words (a few listed exceptions, runs
# of digits, Capitalised words, upper-case runs), join with "_", upper-case,
# then patch the known irregular cases.
SPECIAL_WORDS = ("16Bit", "2D", "3D", "8Bit", "AABB", "ASTC", "D3D12", "Float16", "ImagePipe",
                 "Int64", "Int8", "MacOS", "RGBA10X6", "Uint8", "Win32")
MAIN_RE = re.compile(r"({}|[0-9]+|[A-Z][a-z]+|[A-Z][A-Z]*(?![a-z]))".format(
    "|".join(re.escape(w) for w in SPECIAL_WORDS)))
SUBPATS = ((r"_H_(26[45])_", r"_H\1_"), (r"_VULKAN_([0-9])([0-9])_", r"_VULKAN_\1_\2_"),
           (r"_VULKAN_SC_([0-9])([0-9])_", r"_VULKAN_SC_\1_\2_"), (r"_DIRECT_FB_", r"_DIRECTFB_"),
           (r"_VULKAN_SC_10", r"_VULKAN_SC_1_0"))


def naming_rule(type_name: str) -> str:
    """VkPhysicalDeviceVulkan12Features -> VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES."""
    parts = []
    for word in (m.group(0) for m in MAIN_RE.finditer(type_name)):
        parts.append("VK_STRUCTURE_TYPE" if word == "Vk" else word.upper())
    name = "_".join(parts)
    for pattern, repl in SUBPATS:
        name = re.sub(pattern, repl, name)
    return name


def parse_header(path: Path):
    text = path.read_text(encoding="utf-8")
    structs = set(re.findall(r"typedef struct (Vk\w+) \{", text))
    aliases = {}
    for alias_of, alias in re.findall(r"typedef (Vk\w+) (Vk\w+);", text):
        aliases[alias] = alias_of
    defined = set(structs)
    for alias, target in aliases.items():
        seen = target
        while seen in aliases:
            seen = aliases[seen]
        if seen in structs:
            defined.add(alias)
    block = re.search(r"typedef enum VkStructureType \{(.*?)\} VkStructureType;", text, re.S)
    if not block:
        sys.exit("VkStructureType not found in header")
    raw = dict(re.findall(r"(VK_STRUCTURE_TYPE_\w+) = ([\w]+),?", block.group(1)))
    values = {}

    def resolve(name, depth=0):
        v = raw[name]
        if v[0].isdigit():
            return int(v, 0)
        if depth > 8 or v not in raw:
            raise ValueError(name)
        return resolve(v, depth + 1)

    for name in raw:
        values[name] = resolve(name)
    # Which structs carry an sType member.
    with_stype = set()
    for m in re.finditer(r"typedef struct (Vk\w+) \{\s*VkStructureType\s+sType;", text):
        with_stype.add(m.group(1))
    return defined, aliases, values, with_stype, text


def registry_enum_values(root):
    """sType enumerant name -> numeric value, from features and extensions."""
    values, aliases = {}, {}
    for e in root.findall("./enums[@name='VkStructureType']/enum"):
        if e.get("value") is not None:
            values[e.get("name")] = int(e.get("value"), 0)
        elif e.get("alias"):
            aliases[e.get("name")] = e.get("alias")
    def walk(parent, number):
        for e in parent.iter("enum"):
            if e.get("extends") != "VkStructureType":
                continue
            name = e.get("name")
            if e.get("alias"):
                aliases[name] = e.get("alias")
            elif e.get("offset") is not None:
                ext = int(e.get("extnumber") or number)
                v = 1000000000 + (ext - 1) * 1000 + int(e.get("offset"))
                values[name] = -v if e.get("dir") == "-" else v
            elif e.get("value") is not None:
                values[name] = int(e.get("value"), 0)
    for f in root.findall("./feature"):
        walk(f, None)
    for x in root.findall("./extensions/extension"):
        walk(x, x.get("number"))
    for name, target in aliases.items():
        seen, depth = target, 0
        while seen in aliases and depth < 8:
            seen, depth = aliases[seen], depth + 1
        if seen in values:
            values.setdefault(name, values[seen])
    return values, aliases


def registry_candidates(path: Path):
    root = ET.parse(path).getroot()
    enum_values, enum_aliases = registry_enum_values(root)
    type_aliases = {}
    elements = {}
    for t in root.findall("./types/type[@category='struct']"):
        api = t.get("api")
        if api and "vulkan" not in api.split(","):
            continue
        if t.get("alias"):
            type_aliases.setdefault(t.get("alias"), []).append(t.get("name"))
            continue
        elements[t.get("name")] = t
    # A pNext chain is flat: a structure that extends one of
    # VkDeviceCreateInfo's extension structures sits in the same chain. Close
    # over structextends so those are covered too.
    chain = {TARGET}
    grew = True
    while grew:
        grew = False
        for name, t in elements.items():
            if name not in chain and chain & set((t.get("structextends") or "").split(",")):
                chain.add(name)
                grew = True
    chain.discard(TARGET)
    structs = {}
    for name in chain:
        stype = None
        for m in elements[name].findall("member"):
            mapi = m.get("api")
            if mapi and "vulkan" not in mapi.split(","):
                continue
            if m.findtext("name") == "sType":
                stype = m.get("values")
        structs[name] = stype
    enum_alias_of = {}
    for a, target in enum_aliases.items():
        enum_alias_of.setdefault(target, []).append(a)
    out = []
    for name, stype in sorted(structs.items()):
        names = [name] + sorted(type_aliases.get(name, []))
        enums = [stype] + sorted(enum_alias_of.get(stype, [])) if stype else []
        out.append((name, names, enums, enum_values.get(stype)))
    version = root.find("./types/type[@category='define'][name='VK_HEADER_VERSION']")
    hv = re.search(r"(\d+)\s*$", "".join(version.itertext())) if version is not None else None
    return out, hv.group(1) if hv else "?", root


def api_ok(element, attr="api"):
    value = element.get(attr)
    return not value or "vulkan" in value.split(",")


class RegistryLayout:
    """Size and alignment of registry structures on a 64-bit target (LP64 or
    LLP64: pointers, handles, size_t 8 bytes, enums 4), computed from vk.xml
    member lists the way a C compiler lays them out. None when a member's
    type is unknown or a bit-field is involved. Checked at test time against
    sizeof under real headers (layer_tests/dci_sizes_check.c)."""

    BASIC = {"char": (1, 1), "int8_t": (1, 1), "uint8_t": (1, 1), "int16_t": (2, 2), "uint16_t": (2, 2),
             "int32_t": (4, 4), "uint32_t": (4, 4), "float": (4, 4), "int64_t": (8, 8),
             "uint64_t": (8, 8), "double": (8, 8), "size_t": (8, 8)}

    def __init__(self, root):
        self.types = {}
        for t in root.findall("./types/type"):
            if not api_ok(t):
                continue
            name = t.get("name") or t.findtext("name")
            if name:
                self.types[name] = t
        self.consts = {}
        for e in root.findall("./enums[@name='API Constants']/enum"):
            if api_ok(e):
                self.consts[e.get("name")] = e.get("value") or ("alias", e.get("alias"))
        self.cache = {}

    def const(self, name, depth=0):
        v = self.consts.get(name)
        if isinstance(v, tuple):
            return self.const(v[1], depth + 1) if depth < 8 else None
        return int(v) if v and v.isdigit() else None

    def scalar(self, name, depth=0):
        if name in self.BASIC:
            return self.BASIC[name]
        t = self.types.get(name)
        if t is None or depth > 16:
            return None
        if t.get("alias"):
            return self.scalar(t.get("alias"), depth + 1)
        cat = t.get("category")
        if cat == "handle" or cat == "funcpointer":
            return (8, 8)
        if cat == "enum":
            return (4, 4)
        if cat == "bitmask":
            return (8, 8) if "VkFlags64" in "".join(t.itertext()) else (4, 4)
        if cat == "basetype":
            inner = t.findtext("type")
            text = "".join(t.itertext())
            if inner is None or "*" in text or "struct" in text:
                return (8, 8) if inner and "*" in text else None
            return self.scalar(inner, depth + 1)
        if cat in ("struct", "union"):
            return self.struct(name, depth + 1)
        return None

    def struct(self, name, depth=0):
        if name in self.cache:
            return self.cache[name]
        t = self.types.get(name)
        if t is None or depth > 16:
            return None
        if t.get("alias"):
            return self.struct(t.get("alias"), depth + 1)
        union = t.get("category") == "union"
        offset = size = 0
        align = 1
        for m in t.findall("member"):
            if not api_ok(m):
                continue
            text = "".join(m.itertext())
            mname, mtype = m.findtext("name"), m.findtext("type")
            if ":" in text or not mname or not mtype:
                self.cache[name] = None
                return None
            before, after = text.split(mname, 1)
            if "*" in before:
                sa = (8, 8)
            else:
                sa = self.scalar(mtype, depth + 1)
            if sa is None:
                self.cache[name] = None
                return None
            count = 1
            for dim in re.findall(r"\[([^\]]+)\]", after):
                dim = dim.strip()
                n = int(dim) if dim.isdigit() else self.const(dim)
                if n is None:
                    self.cache[name] = None
                    return None
                count *= n
            msize, malign = sa[0] * count, sa[1]
            align = max(align, malign)
            if union:
                size = max(size, msize)
            else:
                offset = (offset + malign - 1) // malign * malign + msize
        total = size if union else offset
        result = ((total + align - 1) // align * align, align)
        self.cache[name] = result
        return result


def vulkan_required_types(root):
    """Type names that a Vulkan (not Vulkan SC) version or a supported,
    non-provisional Vulkan extension requires."""
    required = set()
    for f in root.findall("./feature"):
        if not api_ok(f):
            continue
        for r in f.findall("require"):
            if api_ok(r):
                required.update(t.get("name") for t in r.findall("type"))
    for x in root.findall("./extensions/extension"):
        if "vulkan" not in (x.get("supported") or "").split(",") or x.get("provisional") == "true":
            continue
        for r in x.findall("require"):
            if api_ok(r):
                required.update(t.get("name") for t in r.findall("type"))
    return required


def header_candidates(defined, with_stype):
    out = []
    for name in sorted(with_stype):
        if re.match(r"VkPhysicalDevice\w*Features\w*$", name) or re.match(r"Vk\w*DeviceCreateInfo\w*$", name):
            if name in ("VkDeviceCreateInfo", "VkDeviceQueueCreateInfo"):
                continue
            out.append((name, [name], [naming_rule(name)], None))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--header", required=True, type=Path, help="vulkan_core.h the layer is compiled against")
    ap.add_argument("--registry", type=Path, help="vk.xml (source of truth when given)")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--registry-layouts", action="store_true",
                    help="also add, by number, structures the header lacks whose 64-bit layout the registry "
                         "determines (non-provisional Vulkan only); needs --registry")
    args = ap.parse_args()
    if args.registry_layouts and not args.registry:
        sys.exit("--registry-layouts needs --registry")

    defined, _, header_values, with_stype, header_text = parse_header(args.header)
    hv = re.search(r"#define VK_HEADER_VERSION (\d+)", header_text).group(1)
    layout = required = None
    if args.registry:
        cands, reg_version, root = registry_candidates(args.registry)
        if args.registry_layouts:
            layout, required = RegistryLayout(root), vulkan_required_types(root)
        source = (f"registry {args.registry.name} (VK_HEADER_VERSION {reg_version}, "
                  f"sha256 {hashlib.sha256(args.registry.read_bytes()).hexdigest()})")
    else:
        cands = header_candidates(defined, with_stype)
        source = "header only (no vk.xml): candidates by name pattern, sType by naming rule"

    kept, dropped, rule_mismatch, numeric, verify = [], [], [], [], []
    seen_values = {}
    for canonical, names, enums, reg_value in cands:
        type_name = next((n for n in names if n in defined), None)
        enum_name = next((e for e in enums if e in header_values), None)
        if not enums:
            dropped.append((canonical, "no sType member"))
            continue
        if layout and (type_name is None or enum_name is None):
            sa = layout.struct(canonical)
            if reg_value is not None and sa and any(n in required for n in names):
                if reg_value in seen_values:
                    sys.exit(f"{canonical}: sType {reg_value} already used by {seen_values[reg_value]}")
                seen_values[reg_value] = canonical
                numeric.append((reg_value, sa[0], canonical, enums[0]))
                verify.append(("REGISTRY", canonical, enums[0], reg_value, sa[0]))
                continue
        if type_name is None or enum_name is None:
            why = []
            if type_name is None:
                why.append("type not in header")
            if enum_name is None:
                why.append("sType enumerant not in header")
            dropped.append((canonical, ", ".join(why)))
            continue
        value = header_values[enum_name]
        if reg_value is not None and reg_value != value:
            sys.exit(f"{canonical}: registry value {reg_value} != header value {value} for {enum_name}")
        if value in seen_values:
            sys.exit(f"{canonical}: sType {value} already used by {seen_values[value]}")
        seen_values[value] = canonical
        if args.registry and naming_rule(type_name) not in enums and naming_rule(canonical) not in enums:
            rule_mismatch.append((type_name, naming_rule(type_name), enums[0]))
        kept.append((value, enum_name, type_name))
        if layout:
            sa = layout.struct(canonical)
            if sa:
                verify.append(("KEPT", type_name, enum_name, value, sa[0]))
    kept.sort()
    numeric.sort()

    lines = [
        "/* Generated by gen_dci_sizes.py. Do not edit; rerun the script instead.",
        f" * Source: {source}.",
        f" * Header: {args.header.name}, VK_HEADER_VERSION {hv}.",
        f" * {len(kept)} structures that may appear in a VkDeviceCreateInfo pNext chain (structextends,\n * closed over), by sType, with sizeof",
        " * from the header the layer is compiled against. The loader's own",
        " * VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO node is handled in the layer.",
        " *",
        f" * Dropped ({len(dropped)}), so a chain holding one of these before the",
        " * bufferDeviceAddress declaration cannot be copied:",
    ]
    for name, why in dropped:
        lines.append(f" *   {name}: {why}")
    if rule_mismatch:
        lines.append(" *")
        lines.append(f" * The naming rule disagrees with the registry for {len(rule_mismatch)} kept structures")
        lines.append(" * (registry used):")
        for t, rule, reg in rule_mismatch:
            lines.append(f" *   {t}: rule {rule}, registry {reg}")
    lines += [
        " */",
        "#ifndef JITTER_DCI_SIZES_H",
        "#define JITTER_DCI_SIZES_H",
        "",
        "struct jt_dci_size { uint32_t stype, size; };",
        "",
        "static const struct jt_dci_size jt_dci_sizes[] = {",
    ]
    for value, enum_name, type_name in kept:
        lines.append(f"    {{ (uint32_t){enum_name}, (uint32_t)sizeof({type_name}) }},")
    if numeric:
        lines += [
            "#if UINTPTR_MAX == 0xffffffffffffffffu",
            f"    /* {len(numeric)} structures this header does not define, by number, with the",
            "     * 64-bit layout the registry gives (pointers 8 bytes, enums 4). The",
            "     * layer only copies them; dci_sizes_check.c compares every one with",
            "     * sizeof under a header that defines it. */",
        ]
        for value, size, canonical, enum in numeric:
            lines.append(f"    {{ {value}u, {size}u }}, /* {canonical} */")
        lines.append("#endif")
    lines += ["};", "", "#endif", ""]
    if verify:
        lines += [
            "#ifdef JT_DCI_SIZES_VERIFY",
            "/* For dci_sizes_check.c, outside the include guard so it can be",
            " * included again inside a function: the registry's computed size next",
            " * to the compiler's sizeof. JT_DCI_KEPT rows compile against this",
            " * header, JT_DCI_REGISTRY rows need a header that defines the structure. */",
        ]
        for kind, type_name, enum_name, value, size in sorted(verify, key=lambda v: (v[0], v[3])):
            lines.append(f"JT_DCI_{kind}({type_name}, {enum_name}, {value}u, {size}u)")
        lines.append("#endif")
        lines.append("")
    args.out.write_text("\n".join(lines), encoding="ascii", newline="\n")
    print(f"{source}\nkept {len(kept)}, by registry layout {len(numeric)}, dropped {len(dropped)}, "
          f"naming-rule mismatches {len(rule_mismatch)}, verify rows {len(verify)}")
    for value, size, canonical, enum in numeric:
        print(f"  registry layout {canonical} = {size} bytes, sType {value}")
    for name, why in dropped:
        print(f"  dropped {name}: {why}")


if __name__ == "__main__":
    main()
