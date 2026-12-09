#!/bin/sh
# Installer tests in Wine, on mock discs (tests/mockdisc.py: the disc's names, dummy contents, no EA files).
#
#   installer_test.sh <work folder> <NLSC nbawin.exe> <early disc listing.json> <late install listing.json>
#
# The listings are directory listings of the user's own disc copy (earlier pressing) and of an install made
# from the later pressing; they and the NLSC exe stay on the user's machine. Needs: wine (32-bit prefix in
# WINEPREFIX, WINEARCH=win32, /run/user/0 present), an X display (Xvfb), xdotool, python3.
#
# Checks (roadmap, Release 1):
#   R1.1 file set: both pressings install the same game files, none of the disc-only items, none of the later
#        pressing's extras (automenu.*, ndat, eDocs); the 12 folders, the exe and the log are there
#   R1.2 refusals: unknown exe (3), not the disc (2), drive root (4), existing install without /overwrite (4),
#        missing arguments (1)
#   R1.3 cancel mid-copy from the window: no partial file, and a second run over the same folder completes
#   R1.4 install folder with spaces
#   0.3.0: the fix files the installer carries are written and match dist/Main by SHA-256; no ultnbalive2001.ini
#   0.3.0: the disc as a Joliet .iso and as a raw .bin with its .cue installs the same files, byte for byte; a
#          file that is not a CD image and another CD image are refused (needs genisoimage)
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$1; EXE=$2; EARLY=$3; LATE=$4
SETUP=$(ls "$HERE"/../dist/Setup/ultnbalive2001-*-setup.exe)
FAIL=0
ok()   { echo "PASS  $1"; }
bad()  { echo "FAIL  $1"; FAIL=1; }
check() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got $2, expected $3)"; fi; }
wp()   { winepath -w "$1" 2>/dev/null; }

rm -rf "$W"; mkdir -p "$W"
python3 "$HERE/mockdisc.py" "$W/disc early" "$EARLY"
python3 "$HERE/mockdisc.py" "$W/disc late" "$LATE" --drop nbawin.exe,logs --add "$EARLY" --only-disc

# the game files a disc should install: everything but the disc-only items and the later pressing's extras
expect() {   # $1 disc folder
    (cd "$1" && find . -type f | sed 's|^\./||' | grep -viE \
        '^(setup|directx|support|autorun|ndat|edocs)/|^(nbawin\.exe|autorun\.exe|autorun\.inf|nba_uninst\.exe|nbawin\.ico|secdrv\.sys|drvmgt\.dll|automenu\.(exe|apm|ico)|[0-9]{8}\.(tmp|016|256))$' \
        | sort)
}
FIX="dinput.dll ultnbalive2001_core.dll ddraw.dll ultnbalive2001.ini.default SDL3.dll SDL3-LICENSE.txt CRT-SHADERS-LICENSE.txt"
installed() { (cd "$1" && find . -type f | sed 's|^\./||' | grep -vE '^(nbawin\.exe|logs/install\.log|dinput\.dll|ultnbalive2001_core\.dll|ddraw\.dll|ultnbalive2001\.ini\.default|SDL3\.dll|SDL3-LICENSE\.txt|CRT-SHADERS-LICENSE\.txt)$' | sort); }
run() { wine "$SETUP" "$@" >/dev/null 2>&1; echo $?; }

for P in early late; do
    T="$W/install $P"
    rc=$(run "/source=$(wp "$W/disc $P")" "/target=$(wp "$T")" "/exe=$(wp "$EXE")" /quiet)
    check "$P pressing: quiet install into a folder with spaces returns 0" "$rc" 0
    expect "$W/disc $P" > "$W/$P.expect"; installed "$T" > "$W/$P.got"
    if cmp -s "$W/$P.expect" "$W/$P.got"; then ok "$P pressing: file set exact ($(wc -l < "$W/$P.got") game files)"
    else bad "$P pressing: file set differs"; diff "$W/$P.expect" "$W/$P.got" | head -20; fi
    sizes=0
    while read -r f; do [ "$(stat -c %s "$W/disc $P/$f")" = "$(stat -c %s "$T/$f")" ] || sizes=1; done < "$W/$P.got"
    check "$P pressing: every file's size matches the disc" "$sizes" 0
    for x in automenu.exe automenu.apm automenu.ico ndat eDocs setup DirectX Support autorun AutoRun.exe secdrv.sys; do
        [ -e "$T/$x" ] && bad "$P pressing: $x was installed"
    done
    miss=0
    for d in media saves userfaces db/curdb db/dbtemp db/temp db/profiles db/workdb stat/player stat/team stat/user logs; do
        [ -d "$T/$d" ] || { miss=1; echo "      missing folder $d"; }
    done
    check "$P pressing: the 12 folders exist" "$miss" 0
    [ "$(sha256sum < "$T/nbawin.exe")" = "$(sha256sum < "$EXE")" ] && ok "$P pressing: nbawin.exe is the NLSC exe" || bad "$P pressing: nbawin.exe"
    grep -q "install complete" "$T/logs/install.log" && ok "$P pressing: log says complete" || bad "$P pressing: log"
    fx=0; for f in $FIX; do cmp -s "$T/$f" "$HERE/../dist/Main/$f" || { fx=1; echo "      fix file $f missing or not dist/Main's"; }; done
    check "$P pressing: the 7 fix files written, each the same as dist/Main's" "$fx" 0
    [ -e "$T/ultnbalive2001.ini" ] && bad "$P pressing: ultnbalive2001.ini was written" || ok "$P pressing: no ultnbalive2001.ini (the loader makes it)"
    ro=$(find "$T" -type f ! -perm -u+w | wc -l)
    check "$P pressing: no read-only files" "$ro" 0
done
if cmp -s "$W/early.got" "$W/late.got"; then ok "both pressings install the same file names"; else bad "pressings differ"; fi
n=$(grep -ciE 'skip (file|folder) \(disc only\): (automenu\.(exe|apm|ico)|ndat|edocs).?$' "$W/install late/logs/install.log")
check "late pressing: log lists the five extras as skipped" "$n" 5

# 0.3.0: the disc as an image file. A Joliet .iso of the earlier pressing's mock (genisoimage), and the same as
# a raw 2,352-byte .bin with its .cue (tests/rawimage.py); each must install what the folder did, byte for byte
if command -v genisoimage >/dev/null; then
    genisoimage -quiet -J -joliet-long -iso-level 2 -V NBA2001 -o "$W/disc early.iso" "$W/disc early"
    python3 "$HERE/rawimage.py" "$W/disc early.iso" "$W/disc early.bin" "$W/disc early.cue"
    for I in iso cue; do
        T="$W/install from $I"
        check "image: install from the .$I returns 0" "$(run "/source=$(wp "$W/disc early.$I")" "/target=$(wp "$T")" "/exe=$(wp "$EXE")" /quiet)" 0
        installed "$T" > "$W/$I.got"
        cmp -s "$W/early.expect" "$W/$I.got" && ok "image .$I: file set exact" || { bad "image .$I: file set differs"; diff "$W/early.expect" "$W/$I.got" | head -10; }
        same=0; while read -r f; do cmp -s "$W/disc early/$f" "$T/$f" || { same=1; echo "      differs: $f"; break; }; done < "$W/$I.got"
        check "image .$I: every file the same as on the disc" "$same" 0
        fx=0; for f in $FIX; do cmp -s "$T/$f" "$HERE/../dist/Main/$f" || fx=1; done
        check "image .$I: the 7 fix files written" "$fx" 0
    done
    grep -q "2352-byte sectors (data at +16), Joliet names" "$W/install from cue/logs/install.log" && ok "image .cue: read as raw Mode 1 with Joliet names" || bad "image .cue: log"
    head -c 1000000 /dev/urandom > "$W/not a disc.iso"
    check "image: a file that is not a CD image refused (2)" "$(run "/source=$(wp "$W/not a disc.iso")" "/target=$(wp "$W/r5")" "/exe=$(wp "$EXE")" /quiet)" 2
    genisoimage -quiet -J -o "$W/other.iso" "$HERE"
    check "image: another CD image refused (2)" "$(run "/source=$(wp "$W/other.iso")" "/target=$(wp "$W/r6")" "/exe=$(wp "$EXE")" /quiet)" 2
else bad "image tests: genisoimage is not installed"; fi

# refusals
head -c 3575808 /dev/zero > "$W/unknown.exe"
SRC=$(wp "$W/disc early"); NL=$(wp "$EXE")
check "unknown exe refused (3)"        "$(run "/source=$SRC" "/target=$(wp "$W/r1")" "/exe=$(wp "$W/unknown.exe")" /quiet)" 3
check "not the disc refused (2)"       "$(run "/source=$(wp "$W/install early")" "/target=$(wp "$W/r2")" "/exe=$NL" /quiet)" 2
check "drive root refused (4)"         "$(run "/source=$SRC" '/target=Z:\' "/exe=$NL" /quiet)" 4
check "existing install refused (4)"   "$(run "/source=$SRC" "/target=$(wp "$W/install early")" "/exe=$NL" /quiet)" 4
echo "a save" > "$W/install early/saves/mine.sav"; mkdir -p "$W/install early/db/workdb"; echo "x" > "$W/install early/db/workdb/a.dbf"
check "existing install, /overwrite (0)" "$(run "/source=$SRC" "/target=$(wp "$W/install early")" "/exe=$NL" /quiet /overwrite)" 0
b=$(ls -d "$W/install early/backup/"*" before "* 2>/dev/null | head -1)
[ -n "$b" ] && cmp -s "$b/saves/mine.sav" "$W/install early/saves/mine.sav" && [ -f "$b/db/workdb/a.dbf" ] && ok "existing install: saves backed up first (standard 40)" || bad "existing install: no backup of the saves"
check "missing arguments (1)"          "$(run "/source=$SRC" /quiet)" 1
[ -e "$W/r1/nbawin.exe" ] && bad "refused exe was copied"

# cancel from the window: a mock with full-size files so the copy takes long enough to cancel
python3 "$HERE/mockdisc.py" "$W/disc big" "$EARLY" --cap 1000000000 > /dev/null
T="$W/install cancel"
wine "$SETUP" "/source=$(wp "$W/disc big")" "/target=$(wp "$T")" "/exe=$NL" >/dev/null 2>&1 &
WID=""; for i in 1 2 3 4 5 6 7 8 9 10; do
    WID=$(xdotool search --name "NBA Live 2001 fix: install from disc" 2>/dev/null | head -1); [ -n "$WID" ] && break; sleep 1; done
if [ -z "$WID" ]; then bad "cancel: the window did not appear"; else
    [ -n "${SHOT:-}" ] && import -window root "$SHOT-window.png" 2>/dev/null
    # Install, then Cancel a moment later, in one xdotool run (the whole copy can take under a second)
    xdotool mousemove --window "$WID" 382 255 click 1 sleep "${CANCEL_AFTER:-0.2}" mousemove --window "$WID" 477 255 click 1
    sleep 3
    [ -n "${SHOT:-}" ] && import -window root "$SHOT-cancelled.png" 2>/dev/null
    xdotool key Return; sleep 1                                 # the "Cancelled" message box
    xdotool mousemove --window "$WID" 477 255 click 1          # Close
    sleep 1; wineserver -k 2>/dev/null
    grep -q "cancelled" "$T/logs/install.log" && ok "cancel: log says cancelled" || bad "cancel: log has no cancelled line (copy finished first?)"
    got=$(installed "$T" | wc -l)
    [ "$got" -gt 0 ] && [ "$got" -lt 606 ] && ok "cancel: stopped part way ($got files copied)" || bad "cancel: $got files copied"
    part=0
    installed "$T" | while read -r f; do
        [ "$(stat -c %s "$W/disc big/$f")" = "$(stat -c %s "$T/$f")" ] || echo "$f"; done > "$W/cancel.partial"
    check "cancel: no partial file left" "$(wc -l < "$W/cancel.partial")" 0
    [ -e "$T/nbawin.exe" ] && bad "cancel: nbawin.exe was copied" || ok "cancel: nbawin.exe not copied, so the folder does not count as an install"
    check "cancel: second run over the same folder completes (0)" "$(run "/source=$(wp "$W/disc big")" "/target=$(wp "$T")" "/exe=$NL" /quiet)" 0
    installed "$T" > "$W/cancel.got"
    cmp -s "$W/early.expect" "$W/cancel.got" && ok "cancel: second run's file set exact" || bad "cancel: second run's file set differs"
fi
[ $FAIL = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $FAIL
