#!/usr/bin/env python3
"""
presets/arena.json from source/Presets.h, so Resolume's own preset menu and the
plugin's Preset control cannot disagree.

    tools/arena_presets_table.py           rewrite presets/arena.json
    tools/arena_presets_table.py --check   exit 1 if it is stale (tools/verify.sh)

Each row of Presets.h becomes an Arena preset that sets every control the row
covers AND the plugin's own Preset choice to the row's name. Choices are written
by option NAME: the row's number is looked up in presets/arena-schema.json's
`values`, never used as a position in the list, so a reordered list cannot shift
a preset onto the wrong option. The schema is harvested from Arena by
stoatworks-backend/resolume-presets/arena_presets.py. Arena-only presets, which
the plugin's table does not have, live in presets/arena-extra.json under "both"
(or the plugin's name) and are appended.

Arena lists a preset by its file name, so a row whose name has a colon (every
sampling ratio: "4:2:0") is written to "4-2-0"; the Preset choice it sets keeps
the colon, since that is the plugin's own option name.

`keep` is what Presets.h says a preset leaves alone, plus Arena's own Opacity on
an effect. The kit writes every control it is not told to keep at its default,
so anything the Preset control leaves alone has to be named here.

After this, `arena_presets.py build <repo>` turns arena.json into the XML that
CMake compiles in.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

PLUGINS = [("SW Macroblock", "effect", "MB01")]

# The order of presets::Param, by the names Arena shows.
ORDER = ["Chroma H", "Chroma V", "Link Chroma", "Luma H", "Luma V", "Link Luma", "Matrix",
         "Average In", "Sampling", "Reconstruction", "Siting", "Block Steps"]

# Presets.h: not Mix, not Show Grid, and nothing from the audio group (its
# routing, Mode, amounts, bands or times). Picking "4:2:0" is a statement about
# the sampling lattice, not about whether the effect is listening.
KEEP = ["Audio", "Audio Mode", "Chroma Audio", "Chroma Band", "Luma Audio", "Luma Band",
        "Attack", "Release", "Sensitivity", "Hold", "Show Grid", "Mix"]


def keep_for(kind):
    return KEEP if kind == "source" else KEEP + ["Opacity"]


def file_name(name):
    """What Arena will list the preset as: its file name, without commas, and
    with the colons of a sampling ratio as hyphens ("4-2-0"), since a colon
    cannot be in a file name on Windows."""
    return re.sub(r"\s+", " ", name.replace(",", "").replace(":", "-")).strip()


def rows():
    src = (ROOT / "source/Presets.h").read_text()
    src = re.sub(r"/\*.*?\*/", " ", src, flags=re.S)
    src = re.sub(r"//[^\n]*", " ", src)
    # Presets.h writes block sizes as divisions (k2px = 1.0f / 12.0f), so the
    # intent survives; work each one out here, at full precision, since 1/12 of
    # the travel is what lands exactly on a power of two.
    consts = {}
    for m in re.finditer(r"constexpr\s+float\s+(\w+)\s*=\s*([-+*/ .\d]+?f?(?:\s*[-+*/]\s*[.\d]+f?)*)\s*;", src):
        consts[m.group(1)] = repr(eval(re.sub(r"(\d)f\b", r"\1", m.group(2)), {"__builtins__": {}}))
    enum = re.search(r"enum Param\s*\{(.*?)\};", src, re.S).group(1)
    names = re.findall(r"\b(?:k[A-Z]\w*|P_[A-Z0-9_]+)", enum)
    if len(names) != len(ORDER) + 1:  # + kParamCount
        sys.exit(f"presets::Param has {len(names) - 1} entries and ORDER {len(ORDER)}: update ORDER")
    table = src[src.index("kPresets[]"):]
    out = []
    for m in re.finditer(r'\{\s*"([^"]+)",\s*\{(.*?)\}\s*\}', table, re.S):
        vals = []
        for tok in (t.strip() for t in m.group(2).split(",")):
            if not tok:
                continue
            if tok in consts:
                tok = consts[tok]
            if not re.fullmatch(r"-?(?:\d+\.?\d*|\.\d+)f?", tok):
                sys.exit(f"{m.group(1)}: cannot read {tok!r}; name it in Presets.h as a constexpr float")
            vals.append(float(tok.rstrip("f")))
        if len(vals) != len(ORDER):
            sys.exit(f"{m.group(1)}: {len(vals)} values, expected {len(ORDER)}")
        out.append((m.group(1), vals))
    return out


def option(p, value):
    """The name of the option a choice control stores as `value`."""
    for name, v in zip(p["options"], p["values"]):
        if v == value:
            return name
    sys.exit(f"{p['name']}: no option has the value {value}; re-harvest the schema")


def build():
    schema = json.loads((ROOT / "presets/arena-schema.json").read_text())
    extra = json.loads((ROOT / "presets/arena-extra.json").read_text())
    table = rows()
    out = {}
    for display, kind, uid in PLUGINS:
        by_name = {p["name"]: p for p in schema[display]["params"]}
        presets = []
        for index, (name, vals) in enumerate(table, start=1):
            params = {}
            for n, v in zip(ORDER, vals):
                if n not in by_name:
                    sys.exit(f"{display}: Arena shows no control named {n!r}; re-harvest or fix ORDER")
                p = by_name[n]
                if p["type"] == "choice":
                    params[n] = option(p, v)
                elif p["type"] == "bool":
                    params[n] = bool(v)
                else:
                    params[n] = v
            # Preset choice values are the row's place in the table, 1-based.
            if option(by_name["Preset"], float(index)) != name:
                sys.exit(f"{display}: Presets.h row {index} is {name}, but Arena's Preset choice "
                         f"stores {option(by_name['Preset'], float(index))} as {index}: re-harvest the schema")
            params["Preset"] = name
            presets.append({"name": file_name(name), "params": params})
        if len(by_name["Preset"]["options"]) != len(table) + 1:
            sys.exit(f"{display}: Arena lists {len(by_name['Preset']['options']) - 1} presets and "
                     f"Presets.h has {len(table)}: re-harvest the schema")
        for e in extra.get("both", []) + extra.get(display, []):
            params = dict(e["params"])
            bad = [k for k in params if k in keep_for(kind)]
            if bad:
                sys.exit(f"{display}: extra {e['name']!r} sets {bad}, which a preset keeps")
            missing = [k for k in params if k not in by_name]
            if missing:
                sys.exit(f"{display}: extra {e['name']!r} sets {missing}, which Arena does not show")
            presets.append({"name": e["name"], "params": params})
        out[display] = {"kind": kind, "uid": uid, "keep": keep_for(kind), "presets": presets}
    return json.dumps(out, indent=2) + "\n"


def main():
    want = build()
    path = ROOT / "presets/arena.json"
    if "--check" in sys.argv[1:]:
        if not path.exists() or path.read_text() != want:
            print("presets/arena.json is stale against source/Presets.h: run tools/arena_presets_table.py, "
                  "then arena_presets.py build")
            return 1
        print("   presets/arena.json agrees with source/Presets.h")
        return 0
    path.write_text(want)
    print(f"wrote {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
