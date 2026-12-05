#!/bin/sh
# R3.8: the harness plays a match with an SDL virtual pad, sound on SDL's dummy driver (Debug build).
#
#   GAME=<harness game copy> DIST=<src/dist> sh tests/pad_route.sh <output folder>
#
# Needs what tests/harness.sh needs. The pad is the Debug build's test pad: [pads] TestPad=<file>, and
# the file holds "<SDL button mask, hex> <stick x> <stick y>" (bit 0 Cross, 6 Start, 30 try the motors, 31 unplugged).
# The menus are driven with the mouse (pad menus are Release 3.1). What it does: the pad's Start skips
# the intro movie; Controller Select must show the pad; in the match Cross passes the ball in, Start
# pauses, Cross resumes; the pad is unplugged in play (the game must pause) and plugged in again; then
# 90 s of random stick and buttons; quit to the menu; exit. Screenshots and logs go to the output folder,
# and the checks below are made from the logs. The pictures are for the eye.
set -u
O=$1; rm -rf "$O"; mkdir -p "$O"
HERE=$(cd "$(dirname "$0")" && pwd)
PADFILE="$O/pad.txt"
pad() { echo "$1 ${2:-0} ${3:-0}" > "$PADFILE"; }
press() { pad "$1"; sleep 0.4; pad 0; }
INI="$GAME/nba2001fix.ini"; [ -f "$INI" ] && cp "$INI" "$O/ini.before"
printf '[launcher]\r\nQuiet=1\r\n[sound]\r\nDriver=dummy\r\n[pads]\r\nTestPad=%s\r\n' "$(winepath -w "$PADFILE" 2>/dev/null)" > "$INI"
pad 0
rm -rf "$GAME/logs"; mkdir -p "$GAME/logs"
. "$HERE/harness.sh"

# start without the harness's own movie skip: the pad's Start does it
SZ=1280x720; echo "$SZ" > /tmp/harness_size; geom
pgrep Xvfb >/dev/null || (Xvfb "$DISPLAY" -screen 0 1920x1080x24 >/dev/null 2>&1 &); sleep 1
wineserver -k 2>/dev/null; sleep 3
rm -f "$GAME/thrashlog.dll" "$GAME/ddrawlog.dll"; cp "$DIST/Debug"/* "$GAME/"
(cd "$GAME" && WINEDLLOVERRIDES="ddraw=n,b" WINEDEBUG="err+all,fixme-all" \
    nohup wine explorer "/desktop=nba$DW,$SZ" "$(winepath -w "$GAME")\\NBALive2001.exe" > "$GAME/wine.log" 2>&1 &)
sleep 10; for n in 1 2 3 4 5 6 7 8; do press 40; sleep 3; done; sleep 8
                                              shot "$O/1-menu.png"
c 152 201; sleep 6; c 625 456; sleep 7; c 625 456; sleep 8
                                              shot "$O/2-controller-select.png"
c 625 456; sleep 8; c 625 456; sleep 14; c 625 456; sleep 55; press 1; sleep 20
                                              shot "$O/3-match.png"
press 1; sleep 3;                             shot "$O/4-after-pass.png"
press 40; sleep 4;                            shot "$O/5-paused-by-start.png"
press 1; sleep 8;                             shot "$O/6-resumed-by-cross.png"
press 40000000; sleep 2
pad 80000000; sleep 5;                        shot "$O/7-unplugged.png"
pad 0; sleep 3; press 1; sleep 8;             shot "$O/8-plugged-in-again.png"
end=$(( $(date +%s) + 90 ))
while [ "$(date +%s)" -lt $end ]; do
    case $(( $(od -An -N1 -tu1 /dev/urandom) % 4 )) in 0) x=-32768; y=0;; 1) x=32767; y=0;; 2) x=0; y=-32768;; *) x=0; y=32767;; esac
    case $(( $(od -An -N1 -tu1 /dev/urandom) % 4 )) in 0) m=1;; 1) m=2;; 2) m=24;; *) m=0;; esac
    pad $m $x $y; sleep 0.45; pad 0 $x $y; sleep 0.35
done
pad 0;                                        shot "$O/9-after-play.png"
quitmatch;                                    shot "$O/10-menu-again.png"
exitgame; sleep 5
L=$(logd); cp "$L"/*.log "$O/" 2>/dev/null; cp "$L"/*.txt "$O/" 2>/dev/null
pgrep -f nbawin.exe >/dev/null && RUNNING=1 || RUNNING=0
stop
[ -f "$O/ini.before" ] && cp "$O/ini.before" "$INI"

FAIL=0
has() { if grep -q "$2" "$O/$3" 2>/dev/null; then echo "PASS  $1"; else echo "FAIL  $1"; FAIL=1; fi; }
hasnot() { if grep -q "$2" "$O/$3" 2>/dev/null; then echo "FAIL  $1"; FAIL=1; else echo "PASS  $1"; fi; }
[ $RUNNING = 0 ] && echo "PASS  the game has ended" || { echo "FAIL  the game is still running"; FAIL=1; }
has "exit code 0" "exit code 0x00000000" launcher.log
has "sound on SDL's dummy driver" 'sound: SDL3 driver "dummy"' core.log
hasnot "SDL never ran out of sound" "ran dry [1-9]" core.log
has "the test pad is pad 1" '"Test Pad" is pad 1' core.log
has "the pad skipped the intro movie" "a button during a movie" core.log
has "unplugged in play: paused, place kept" "unplugged during play" core.log
has "the dunk pattern reached the test pad's motors" "test pad motors: big 100%, small 66%" core.log
has "six rumble events hooked" "rumble: 6 of 6" core.log
hasnot "no call the wrapper lacks" "NOT IMPLEMENTED" ddraw.log
[ -f "$O/crash.txt" ] && { echo "FAIL  crash report written"; FAIL=1; } || echo "PASS  no crash report"
echo "rumble started: $(grep -c 'pads: rumble "' "$O/core.log") time(s); events seen: $(grep -c 'rumble event:' "$O/core.log")"
[ $FAIL = 0 ] && echo "ALL PASS" || echo "FAILED"
exit $FAIL
