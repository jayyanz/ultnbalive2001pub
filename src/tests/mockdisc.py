#!/usr/bin/env python3
"""Builds a mock NBA Live 2001 disc for installer tests: the disc's file names with dummy contents.

No EA content: every file is filled with a byte pattern made from its own name. The names and sizes come
from a listing of the user's own disc or install (JSON: a list of {"name", "type": "file"|"dir", "size"}),
which stays on the user's machine and is never committed.

  mockdisc.py <out folder> <listing.json> [--add <listing.json> --only-disc] [--drop a,b,...] [--cap N]

  --add L --only-disc   also take from listing L the disc-only items (setup, DirectX, Support, the SafeDisc
                        and autorun files): used to build the later pressing's disc from an install of it
                        plus the earlier pressing's disc-only items (the install log shows they are the same)
  --drop a,b            top-level names to leave out (for example nbawin.exe,logs from an install listing)
  --cap N               file sizes are reduced to (size mod N) + 1 bytes (default 4096) to keep the mock small
  --real name=path      this disc file is a copy of a real one from the user's machine (dx7z.dll, which the
                        template installer checks to know the disc); it stays in the test's work folder only
"""
import json
import os
import sys

DISC_ONLY_DIRS = {"setup", "directx", "support"}
DISC_ONLY_FILES = {"nbawin.exe", "autorun.exe", "autorun.inf", "nba_uninst.exe", "nbawin.ico", "secdrv.sys",
                   "drvmgt.dll"}


def disc_only(name):
    top = name.split("/")[0].lower()
    if "/" in name:
        return top in DISC_ONLY_DIRS
    return top in DISC_ONLY_DIRS or top in DISC_ONLY_FILES or (len(top) == 12 and top[:8].isdigit())


def load(path):
    out = []
    for e in json.load(open(path)):
        out.append((e["name"].replace("\\", "/"), e["type"], e.get("size", 0)))
    return out


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    out, entries = argv[1], load(argv[2])
    cap, drop, real = 4096, set(), {}
    i = 3
    while i < len(argv):
        if argv[i] == "--add":
            only = "--only-disc" in argv[i + 2:i + 3]
            entries += [e for e in load(argv[i + 1]) if not only or disc_only(e[0])]
            i += 3 if only else 2
        elif argv[i] == "--drop":
            drop = set(x.lower() for x in argv[i + 1].split(","))
            i += 2
        elif argv[i] == "--real":
            k, v = argv[i + 1].split("=", 1)
            real[k.lower()] = v
            i += 2
        elif argv[i] == "--cap":
            cap = int(argv[i + 1])
            i += 2
        else:
            sys.exit("unknown argument " + argv[i])
    files = dirs = 0
    for name, kind, size in entries:
        if name.split("/")[0].lower() in drop:
            continue
        path = os.path.join(out, *name.split("/"))
        if kind == "dir":
            os.makedirs(path, exist_ok=True)
            dirs += 1
            continue
        if kind != "file":
            continue
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if name.lower() in real:
            with open(real[name.lower()], "rb") as r, open(path, "wb") as f:
                f.write(r.read())
            files += 1
            continue
        n = size % cap + 1
        pat = ("mock:" + name + "\n").encode()
        with open(path, "wb") as f:
            f.write((pat * (n // len(pat) + 1))[:n])
        files += 1
    print("mock disc: %d files, %d folders in %s" % (files, dirs, out))


main(sys.argv)
