# Wine harness for the game itself (roadmap 8, testing approach). Rebuilt each session.
# Source it (". tests/harness.sh") with GAME and DIST set, then use the functions below.
#
# Set-up, once per session (Ubuntu 24.04):
#   dpkg --add-architecture i386 && apt-get update
#   apt-get install g++-mingw-w64-i686 wine wine32:i386 xvfb xdotool imagemagick zip
#   mkdir -p /run/user/0          (otherwise wineserver aborts with free(): invalid pointer)
#   export WINEARCH=win32 WINEPREFIX=<prefix>; wineboot -i
#   printf 'pcm.!default { type plug slave.pcm "null" }\n' > ~/.asoundrc
#       A sound device that plays to nowhere. Without one the game's sound start-up does not run and the
#       game crashes going into a match (DittyFix=0) and on quitting one (docs/investigations.md 5.0.4).
#   GAME=<a copy of the Test Environment, staged from the PC; files made writable (chmod -R u+w)>
#   DIST=<src/dist>
#   $GAME/nba2001fix.ini: "[launcher]" and "Quiet=1" (refusals are logged, not shown), plus what the run needs.
#
# The game needs a Wine virtual desktop: Xvfb cannot change display mode, and dx7z.dll crashes
# (null read at dx7z+0x96D5) when SetDisplayMode(640x480, 16 bits) fails.
# ddraw=n,b makes Wine load our ddraw.dll from the game folder (and lets the launcher read its version).
#
#   start <WxH> [Main|Debug]   copy that build into GAME, start the launcher in a desktop of that size,
#                              skip the movies; returns at the main menu (about 50 s)
#   c <x> <y>                  click, in the game's 640x480 coordinates (mapped to the 4:3 picture)
#   k <key>                    press a key (xdotool name), held long enough for the game to see it
#   shot <file.png>            screenshot of the desktop
#   tomatch                    main menu -> exhibition match, playing (about 2 minutes)
#   pausegame / resume         Escape; the forward button of the pause menu
#   quitmatch                  pause menu -> Quit Game -> confirm; back at the main menu
#   exitgame                   main menu -> Escape -> Exit to Windows
#   away                       another window (Notepad) takes the front for a few seconds, then closes
#   logd                       this start's log folder (launcher.log, core.log, ddraw.log, crash.txt)
#   stop                       end everything (wineserver -k)
# Do not press Escape twice at the main menu: the second answers the exit prompt.
# If the first start of a session takes no clicks (the pointer shows but nothing answers), start again.
# Other places, in game coordinates: Season is c 152 240 (then c 625 456; a team's CPU box, e.g. c 325 225,
# makes it yours; forward again gives the schedule: Simulate c 168 421, Files icon c 480 460, Save c 459 425).
# Pause menu: Instant Replay c 222 307; in the replay, the game's Screenshot c 67 455 and the tick c 219 455.
# Typed letters do not reach the game in Wine (save names cannot be entered).
#
# Runs on Wine's own ddraw (no wrapper; they reach the starting line-ups and no further) need the game's
# registry key in the Wine prefix and, for the spike loggers, the real dx7z.dll kept as dx7zreal.dll:
#   registry                   write the game's key into the Wine prefix (never the PC's registry)
#   loggers <dist/Spike>       thrashlog.dll as dx7z.dll, ddraw_log as ddraw.dll, in GAME

: "${GAME:?set GAME to the harness copy of the game}"
: "${DIST:?set DIST to src/dist}"
export WINEARCH=win32 DISPLAY=${DISPLAY:-:99}
[ -f /tmp/harness_size ] && SZ=$(cat /tmp/harness_size) || SZ=1280x720

geom() { DW=${SZ%x*}; DH=${SZ#*x}; PW=$((DH*4/3)); [ $PW -gt $DW ] && PW=$DW; PH=$((PW*3/4)); PX=$(((DW-PW)/2)); PY=$(((DH-PH)/2)); }
c() { geom; xdotool mousemove $((PX+$1*PW/640)) $((PY+$2*PH/480)); sleep 0.3; xdotool mousedown 1; sleep 0.15; xdotool mouseup 1; }
k() { xdotool keydown "$1"; sleep 0.25; xdotool keyup "$1"; }
shot() { import -window root -crop "${SZ}+0+0" "$1"; }
logd() { echo "$GAME/logs/$(tr -d '\r' < "$GAME/logs/latest.txt")"; }
stop() { wineserver -k; }

start() {
    SZ=$1; echo "$SZ" > /tmp/harness_size; geom
    mkdir -p /run/user/0; pgrep Xvfb >/dev/null || (Xvfb "$DISPLAY" -screen 0 1920x1080x24 >/dev/null 2>&1 &); sleep 1
    wineserver -k 2>/dev/null; sleep 3                      # a start too soon after a stop may not come up
    rm -f "$GAME/thrashlog.dll" "$GAME/ddrawlog.dll"; cp "$DIST/${2:-Debug}"/* "$GAME/"
    (cd "$GAME" && WINEDLLOVERRIDES="ddraw=n,b" WINEDEBUG="${WINEDEBUG:-err+all,fixme-all}" \
        nohup wine explorer "/desktop=nba$DW,$SZ" "$(winepath -w "$GAME")\\NBALive2001.exe" > "$GAME/wine.log" 2>&1 &)
    sleep 16; c 320 240; sleep 2; k Escape; sleep 30
}
tomatch() { c 152 201; sleep 6; c 625 456; sleep 7; c 625 456; sleep 8; c 625 456; sleep 14; c 625 456; sleep 55; k Return; sleep 20; }
pausegame() { k Escape; sleep 5; }
resume() { c 625 456; sleep 20; }
quitmatch() { pausegame; c 335 423; sleep 4; c 277 279; sleep 25; }
exitgame() { k Escape; sleep 4; c 265 281; sleep 12; }
away() {
    geom; (WINEDEBUG=-all nohup wine explorer "/desktop=nba$DW,$SZ" notepad >/dev/null 2>&1 &); sleep 6
    wine taskkill /f /im notepad.exe >/dev/null 2>&1; sleep 4; c 320 20; sleep 2
}

registry() {
    R=$(mktemp --suffix=.reg); E=$(winepath -w "$GAME" | sed 's/\\/\\\\/g')
    printf 'REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\SOFTWARE\\EA SPORTS\\NBA Live 2001]\r\n"DisplayName"="NBA Live 2001"\r\n"Language"="English"\r\n"Install Dir"="%s"\r\n"Installed From"="%s\\\\"\r\n"Thrash Driver"="dx"\r\n"Group"="D3D"\r\n"Thrash Resolution"="640x480"\r\n"3D Card"="Direct3D HAL"\r\n"3D Device Description"="display"\r\n"D3D Device"="0"\r\n"Triple Buffer"="1"\r\n"Hardware Acceleration"="1"\r\n' "$E" "$E" > "$R"
    wine regedit /S "$(winepath -w "$R")"; rm -f "$R"
}
loggers() {
    [ -f "$GAME/dx7zreal.dll" ] || mv "$GAME/dx7z.dll" "$GAME/dx7zreal.dll"
    cp "$1/thrashlog.dll" "$GAME/dx7z.dll"; cp "$1/ddraw.dll" "$GAME/ddraw.dll"
}
