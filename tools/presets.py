#!/usr/bin/env python3
"""The entries of MPC's PRESET menu (the plugin's built-in programs), in their fixed order: tools/presets.lock.

    python3 tools/presets.py            (checks the list against the patch library)
    python3 tools/presets.py --add      (appends the patches of GROUPS that the list does not have yet)

A project stores the entry's NUMBER and the MPC selects it again when the project loads, so an entry that has shipped
keeps its place for good: the list only grows at the end. One line per entry: the patch file (relative to Surge's data
folder; "-" for a heading, which loads nothing) and the name the menu shows, separated by a tab. Line 1 is entry 0.

Entries 0..699 are the list of 0.3.2 to 0.3.6 (Surge 1.3.4: the LinnStrument MPE folders, then Surge's factory
folders). A file Surge renamed since then is followed through tools/patch_renames.tsv.
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, "third_party", "surge", "resources", "data")
LOCK = os.path.join(ROOT, "tools", "presets.lock")
RENAMES = os.path.join(ROOT, "tools", "patch_renames.tsv")
MAX_ENTRIES = 1024         # what MPC lists
MAX_NAME = 23              # a VST program name, without its closing zero

# What --add looks at, in this order: (folder under the data folder, heading for each of its subfolders ("%s": the
# subfolder's name) or one heading for the whole folder)
GROUPS = [
    ("patches_3rdparty/LinnStrument MPE", "MPE: %s"),
    ("patches_3rdparty/Exquis MPE", "Exquis: %s"),
    ("patches_3rdparty/Luna/MPE", "MPE: Luna"),
    ("patches_factory", "New in factory"),
]
SKIP = ("patches_factory/Templates/", "patches_factory/Tutorials/")     # not sounds


def renames():
    """{old file: new file}, both relative to Surge's data folder"""
    out = {}
    for line in open(RENAMES, encoding="utf-8"):
        line = line.rstrip("\n")
        if line and not line.startswith("#"):
            old, new = line.split("\t")
            out[old] = new
    return out


def entries():
    """[(file or "", name)] in menu order"""
    out = []
    for line in open(LOCK, encoding="utf-8"):
        rel, name = line.rstrip("\n").split("\t")
        out.append(("" if rel == "-" else rel, name))
    return out


def library(top):
    """the .fxp files below a folder, sorted as Surge sorts them (names without regard to case)"""
    out = []
    for d, _, files in os.walk(os.path.join(DATA, top)):
        for f in files:
            if f.lower().endswith(".fxp"):
                out.append(os.path.relpath(os.path.join(d, f), DATA).replace(os.sep, "/"))
    return sorted(out, key=lambda s: s.lower())


def check(ents):
    seen = set()
    for i, (rel, name) in enumerate(ents):
        if not name or len(name) > MAX_NAME and not rel:
            raise SystemExit("presets.lock line %d: the heading %r does not fit" % (i + 1, name))
        if rel and not os.path.exists(os.path.join(DATA, rel)):
            raise SystemExit("presets.lock line %d: %s is not in the library (renamed? tools/patch_renames.tsv)"
                             % (i + 1, rel))
        if rel and rel in seen:
            raise SystemExit("presets.lock line %d: %s is listed twice" % (i + 1, rel))
        seen.add(rel)
    if len(ents) > MAX_ENTRIES:
        raise SystemExit("presets.lock: %d entries, MPC lists %d" % (len(ents), MAX_ENTRIES))


def add(ents):
    have = set(rel for rel, _ in ents)
    for top, title in GROUPS:
        groups = {}
        for rel in library(top):
            if rel in have or rel.startswith(SKIP):
                continue
            sub = rel[len(top) + 1:].split("/")[0] if "%s" in title else ""
            groups.setdefault(sub, []).append(rel)
        for sub in sorted(groups):
            ents.append(("", "== %s ==" % (title % sub if "%s" in title else title)))
            ents += [(rel, os.path.basename(rel)[:-4]) for rel in groups[sub]]
    return ents


def write(ents):
    with open(LOCK, "w", encoding="utf-8") as f:
        for rel, name in ents:
            f.write("%s\t%s\n" % (rel or "-", name))


if __name__ == "__main__":
    e = entries()
    if "--add" in sys.argv:
        n = len(e)
        e = add(e)
        check(e)
        write(e)
        print("presets: %d entries added, %d in all" % (len(e) - n, len(e)))
    else:
        check(e)
        print("presets: %d entries, %d patches" % (len(e), sum(1 for r, _ in e if r)))
