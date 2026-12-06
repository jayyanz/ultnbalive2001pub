#!/usr/bin/env python3
"""Turns a 2,048-byte-sector .iso into a raw 2,352-byte-sector Mode 1 .bin and its .cue, for the installer's
image tests (sync, header with the sector address, the data, EDC/ECC left zero: the installer does not check them).

Usage: rawimage.py <in.iso> <out.bin> <out.cue>
"""
import os, sys
src, out, cue = sys.argv[1:4]
sync = b"\x00" + b"\xff" * 10 + b"\x00"
bcd = lambda v: bytes([(v // 10) << 4 | (v % 10)])
with open(src, "rb") as f, open(out, "wb") as o:
    lba = 0
    while True:
        d = f.read(2048)
        if not d:
            break
        a = lba + 150
        o.write(sync + bcd(a // 4500) + bcd(a // 75 % 60) + bcd(a % 75) + b"\x01" + d.ljust(2048, b"\0") + b"\0" * 288)
        lba += 1
open(cue, "w").write('FILE "%s" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n' % os.path.basename(out))
