#!/bin/sh
# Installer tests in Wine, on mock discs (tests/mockdisc.py: the disc's names, dummy contents, no EA files).
#
#   installer_test.sh <work folder> <NLSC nbawin.exe> <early disc listing.json> <late install listing.json> <dx7z.dll>
#
# 0.4.1: the template installer (src/installer, from ulttemplate). It knows the disc by dx7z.dll (the game's
# renderer, the same in both pressings), so the mock discs carry a copy of the user's own (never committed).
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
W=$1; EXE=$2; EARLY=$3; LATE=$4; DX=$5
SETUP=$(ls "$HERE"/../dist/Setup/ultnbalive2001-*-setup.exe)
FAIL=0
ok()   { echo "PASS  $1"; }
bad()  { echo "FAIL  $1"; FAIL=1; }
check() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got $2, expected $3)"; fi; }
wp()   { winepath -w "$1" 2>/dev/null; }

rm -rf "$W"; mkdir -p "$W"
python3 "$HERE/mockdisc.py" "$W/disc early" "$EARLY" --real "dx7z.dll=$DX"
python3 "$HERE/mockdisc.py" "$W/disc late" "$LATE" --drop nbawin.exe,logs --add "$EARLY" --only-disc --real "dx7z.dll=$DX"

# the game files a disc should install: everything but the disc-only items and the later pressing's extras
expect() {   # $1 disc folder
    (cd "$1" && find . -type f | sed 's|^\./||' | grep -viE \
        '^(setup|directx|support|autorun|ndat|edocs)/|^(nbawin\.exe|autorun\.exe|autorun\.inf|nba_uninst\.exe|nbawin\.ico|secdrv\.sys|drvmgt\.dll|automenu\.(exe|apm|ico)|[0-9]{8}\.(tmp|016|256))$' \
        | sort)
}
FIX="dinput.dll ultnbalive2001_core.dll ddraw.dll ultnbalive2001.ini.default SDL3.dll SDL3-LICENSE.txt CRT-SHADERS-LICENSE.txt gamecontrollerdb.txt gamecontrollerdb-LICENSE.txt THIRD-PARTY-NOTICES.txt"
installed() { (cd "$1" && find . -type f | sed 's|^\./||' | grep -vE '^backup/' | grep -vE '^(nbawin\.exe|logs/install\.log|ultnbalive2001-install\.txt|dinput\.dll|ultnbalive2001_core\.dll|ddraw\.dll|ultnbalive2001\.ini\.default|SDL3\.dll|SDL3-LICENSE\.txt|CRT-SHADERS-LICENSE\.txt|gamecontrollerdb\.txt|gamecontrollerdb-LICENSE\.txt|THIRD-PARTY-NOTICES\.txt)$' | sort); }
run() { wine "$SETUP" "$@" >/dev/null 2>&1; echo $?; }
inst() { run /source "$1" /dest "$2" /extra1 "$3" /silent; }       # source, folder, nbawin.exe (Windows paths)

for P in early late; do
    T="$W/install $P"
    rc=$(inst "$(wp "$W/disc $P")" "$(wp "$T")" "$(wp "$EXE")")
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
    grep -q "Done. NBA Live 2001 is in" "$T/logs/install.log" && ok "$P pressing: log says complete" || bad "$P pressing: log"
    fx=0; for f in $FIX; do cmp -s "$T/$f" "$HERE/../dist/Main/$f" || { fx=1; echo "      fix file $f missing or not dist/Main's"; }; done
    check "$P pressing: the 9 fix files written, each the same as dist/Main's" "$fx" 0
    [ -e "$T/ultnbalive2001.ini" ] && bad "$P pressing: ultnbalive2001.ini was written" || ok "$P pressing: no ultnbalive2001.ini (the loader makes it)"
    ro=$(find "$T" -type f ! -perm -u+w | wc -l)
    check "$P pressing: no read-only files" "$ro" 0
done
if cmp -s "$W/early.got" "$W/late.got"; then ok "both pressings install the same file names"; else bad "pressings differ"; fi
for x in automenu.exe automenu.apm automenu.ico ndat eDocs; do [ -e "$W/install late/$x" ] && bad "late pressing: $x installed"; done
ok "late pressing: none of the five extras installed"

# 0.3.0: the disc as an image file. A Joliet .iso of the earlier pressing's mock (genisoimage), and the same as
# a raw 2,352-byte .bin with its .cue (tests/rawimage.py); each must install what the folder did, byte for byte
if command -v genisoimage >/dev/null; then
    genisoimage -quiet -J -joliet-long -iso-level 2 -V NBA2001 -o "$W/disc early.iso" "$W/disc early"
    python3 "$HERE/rawimage.py" "$W/disc early.iso" "$W/disc early.bin" "$W/disc early.cue"
    for I in iso cue; do
        T="$W/install from $I"
        check "image: install from the .$I returns 0" "$(inst "$(wp "$W/disc early.$I")" "$(wp "$T")" "$(wp "$EXE")")" 0
        installed "$T" > "$W/$I.got"
        cmp -s "$W/early.expect" "$W/$I.got" && ok "image .$I: file set exact" || { bad "image .$I: file set differs"; diff "$W/early.expect" "$W/$I.got" | head -10; }
        same=0; while read -r f; do cmp -s "$W/disc early/$f" "$T/$f" || { same=1; echo "      differs: $f"; break; }; done < "$W/$I.got"
        check "image .$I: every file the same as on the disc" "$same" 0
        fx=0; for f in $FIX; do cmp -s "$T/$f" "$HERE/../dist/Main/$f" || fx=1; done
        check "image .$I: the 9 fix files written" "$fx" 0
    done
    head -c 1000000 /dev/urandom > "$W/not a disc.iso"
    check "image: a file that is not a CD image refused (2)" "$(inst "$(wp "$W/not a disc.iso")" "$(wp "$W/r5")" "$(wp "$EXE")")" 2
    genisoimage -quiet -J -o "$W/other.iso" "$HERE"
    check "image: another CD image refused (2)" "$(inst "$(wp "$W/other.iso")" "$(wp "$W/r6")" "$(wp "$EXE")")" 2
else bad "image tests: genisoimage is not installed"; fi

# refusals
head -c 3575808 /dev/zero > "$W/unknown.exe"
SRC=$(wp "$W/disc early"); NL=$(wp "$EXE")
check "unknown exe refused (3)"        "$(inst "$SRC" "$(wp "$W/r1")" "$(wp "$W/unknown.exe")")" 3
python3 "$HERE/mockdisc.py" "$W/other disc" "$EARLY" > /dev/null          # every file a dummy, dx7z.dll too
check "another disc refused (2)"       "$(inst "$(wp "$W/other disc")" "$(wp "$W/r2")" "$NL")" 2
check "missing nbawin.exe refused (3)" "$(run /source "$SRC" /dest "$(wp "$W/r3")" /silent)" 3
mkdir -p "$W/r4"; echo mine > "$W/r4/letter.txt"
check "a folder holding other files: the game goes in a folder inside it (0)" "$(inst "$SRC" "$(wp "$W/r4")" "$NL")" 0
[ -f "$W/r4/NBA Live 2001/nbawin.exe" ] && [ "$(ls "$W/r4" | tr '\n' ' ')" = "NBA Live 2001 letter.txt " ] && ok "  ... into r4\\NBA Live 2001, the letter left alone" || bad "  ... not in r4\\NBA Live 2001"
check "/update where nothing is installed refused (4)" "$(run /dest "$(wp "$W/r7")" /update /silent)" 4
for r in r1 r2 r3; do [ -e "$W/$r/nbawin.exe" ] && bad "refused install $r wrote nbawin.exe"; done
# 0.4.1 (template 9aae400): a part copy of the disc is refused before anything is written (kNeeded)
mkdir -p "$W/part"; (cd "$W/disc early" && tar cf - --exclude='db' .) | (cd "$W/part" && tar xf -)
check "a part copy of the disc (no db folder) refused (2)" "$(inst "$(wp "$W/part")" "$(wp "$W/r8")" "$NL")" 2
[ -e "$W/r8" ] && [ -n "$(ls -A "$W/r8" 2>/dev/null)" ] && bad "part copy: something was written" || ok "part copy: nothing written"
# 0.4.1 RC1 test 3: a copy with art\ left out installed; now one file of every game folder is needed (both pressings)
for d in art music speech; do
  mkdir -p "$W/part-$d"; (cd "$W/disc late" && tar cf - --exclude="./$d" .) | (cd "$W/part-$d" && tar xf -)
  check "a copy of the later disc without $d refused (2)" "$(inst "$(wp "$W/part-$d")" "$(wp "$W/r8$d")" "$NL")" 2
  [ -e "$W/r8$d" ] && [ -n "$(ls -A "$W/r8$d" 2>/dev/null)" ] && bad "  ... something was written" || ok "  ... nothing written"
done
# a first install stopped half way leaves nothing behind: an .iso cut short, so the copy fails part way
if command -v genisoimage >/dev/null; then
    genisoimage -quiet -J -joliet-long -iso-level 2 -V NBA2001 -o "$W/cut.iso" "$W/disc early"
    truncate -s $(( $(stat -c %s "$W/cut.iso") * 7 / 10 )) "$W/cut.iso"
    rc=$(inst "$(wp "$W/cut.iso")" "$(wp "$W/r9")" "$NL")
    [ "$rc" != 0 ] && ok "first install from a cut .iso stops (returns $rc)" || bad "first install from a cut .iso returned 0"
    left=$(find "$W/r9" -type f ! -path '*/logs/*' 2>/dev/null | wc -l)
    check "failed first install: nothing left behind (but its log)" "$left" 0
fi

# repair and update over an install (0.4.1: the template's modes)
T="$W/install early"
echo "a save" > "$T/saves/mine.sav"; mkdir -p "$T/db/workdb"; echo "x" > "$T/db/workdb/a.dbf"; echo mine > "$T/ultnbalive2001.ini"
echo old > "$T/NBALive2001.exe"; echo old > "$T/nba2001core.dll"; echo keep > "$T/nba2001fix.ini"
f=$(installed "$T" | grep -iE '^(art|anims|sfxbanks)/' | head -1); echo 0.0.0 > "$T/backup/version.txt"; printf damaged > "$T/$f"; rm -f "$T/dx7z.dll"
check "repair over an install, the exe already there (0)" "$(run /source "$SRC" /dest "$(wp "$T")" /silent)" 0
cmp -s "$W/disc early/$f" "$T/$f" && cmp -s "$W/disc early/dx7z.dll" "$T/dx7z.dll" && ok "repair: damaged and missing game files mended" || bad "repair: $f or dx7z.dll not mended"
[ "$(cat "$T/saves/mine.sav" "$T/ultnbalive2001.ini" "$T/nba2001fix.ini" | tr '\n' ' ')" = "a save mine keep " ] && ok "repair: saves and settings kept" || bad "repair: saves or settings changed"
b=$(ls -d "$T/backup/"*" before "* 2>/dev/null | head -1)
[ -n "$b" ] && cmp -s "$b/saves/mine.sav" "$T/saves/mine.sav" && [ -f "$b/db/workdb/a.dbf" ] && [ -f "$b/ultnbalive2001.ini" ] && ok "repair: saves and settings backed up first (standard 40)" || bad "repair: no backup of the saves"
[ -e "$T/NBALive2001.exe" ] && [ -e "$T/nba2001core.dll" ] && ok "repair: files of older versions left where they are (as 0.4.0)" || bad "repair: an older version's file was removed"
echo old > "$T/ddraw.dll"
check "update: our files only (0)" "$(run /dest "$(wp "$T")" /update /silent)" 0
cmp -s "$T/ddraw.dll" "$HERE/../dist/Main/ddraw.dll" && ok "update: our ddraw.dll written again" || bad "update: ddraw.dll"
grep -q "$(basename "$(dirname "$W")")" "$T/logs/install.log" && bad "the install log names folders" || ok "the install log has no folder names in it"

[ $FAIL = 0 ] && echo "ALL PASS" || echo "FAILURES"
exit $FAIL
