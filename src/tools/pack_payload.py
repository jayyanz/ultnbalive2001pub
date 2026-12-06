#!/usr/bin/env python3
"""Appends our release files to NBALive2001Setup.exe, which writes them into the game folder after the disc
(installer.cpp, "The fix files the installer carries"). Our own files only: never an EA file.

Usage: pack_payload.py <NBALive2001Setup.exe> <file> [<file> ...]

Layout, after the exe's last byte: for each file a 64-byte name (NUL padded), its size (4 bytes, little
endian), its SHA-256 as 64 hex digits, then its bytes; then a 32-byte footer: "NBA2001FIXFILES1", the count,
the size of everything before the footer, and 8 zero bytes. Windows ignores data after a PE image.
"""
import hashlib, os, struct, sys

ALLOWED = {"NBALive2001.exe", "nba2001core.dll", "ddraw.dll", "nba2001fix.ini.default",
           "SDL3.dll", "SDL3-LICENSE.txt", "CRT-SHADERS-LICENSE.txt"}

exe, files = sys.argv[1], sys.argv[2:]
body = b""
for f in files:
    name = os.path.basename(f)
    if name not in ALLOWED:
        sys.exit("pack_payload: refusing to carry %s (not a release file)" % name)
    data = open(f, "rb").read()
    body += name.encode().ljust(64, b"\0") + struct.pack("<I", len(data)) + hashlib.sha256(data).hexdigest().encode() + data
with open(exe, "rb") as x:
    if b"NBA2001FIXFILES1" in x.read()[-32:]:
        sys.exit("pack_payload: %s already carries files" % exe)
with open(exe, "ab") as x:
    x.write(body + b"NBA2001FIXFILES1" + struct.pack("<II", len(files), len(body)) + b"\0" * 8)
print("pack_payload: %d files, %d bytes carried" % (len(files), len(body)))
