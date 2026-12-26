#!/bin/sh
# Builds ultnbalive2001 with mingw-w64 (i686, 32-bit), in the restricted C++ subset (README "C++ rules").
#   ./build.sh            everything built so far (the installer)
#   ./build.sh installer  the installer only (ultnbalive2001-<version>-setup.exe), carrying the files in dist/Main (build those first)
#   ./build.sh main | debug   the release files: dinput.dll (loader), ultnbalive2001_core.dll, ddraw.dll
#                         (our DirectX 7 wrapper), ultnbalive2001.ini.default; Debug adds ultnbalive2001_thrashlog.dll
#   ./build.sh spike      the Release 2 spike tools (Debug only, never in a release): ddraw.dll
#                         (ddraw_log, the DirectX 7 call logger) and ultnbalive2001_thrashlog.dll (thrash_log)
# Output: dist/Main, dist/Debug, dist/Setup/ultnbalive2001-<version>-setup.exe; dist/Spike/.
# The installer is one build (no Main/Debug split): it always writes logs\install.log.
set -e
cd "$(dirname "$0")"
SRC=$(pwd)
CC=i686-w64-mingw32-g++
RC=i686-w64-mingw32-windres
VERSION=$(cat VERSION)
MAJ=$(echo $VERSION | cut -d. -f1); MIN=$(echo $VERSION | cut -d. -f2); PAT=$(echo $VERSION | cut -d. -f3)
STAMP=${STAMP:-$(date -u +%Y%m%d.%H%M)}   # STAMP=... in the environment rebuilds one part with an earlier stamp

res() {   # $1 name, $2 description, $3 file type (1 exe, 2 dll), $4 build name, $5 extra rc line
    sed -e "s|@DESC@|$2|" -e "s|@NAME@|$1|" -e "s|@TYPE@|$3|" -e "s|@LINE@|$VERSION $4 ($STAMP)|" -e "s|@BUILD@|$4|" \
        -e "s|@MAJ@|$MAJ|g" -e "s|@MIN@|$MIN|g" -e "s|@PAT@|$PAT|g" -e "s|@DEBUGFLAG@|0|" \
        common/version.rc.in > $B/$1.rc
    [ -n "$5" ] && echo "$5" >> $B/$1.rc
    $RC -O coff -I$SRC -o $B/$1.res $B/$1.rc
}

installer() {
    # The template installer (src/installer, copied from ulttemplate; only src/installer_game is ours). It carries the
    # Main release files (./build.sh main first) as resources and writes them after the disc.
    B=$SRC/build/Setup; O=$SRC/dist/Setup; M=$SRC/dist/Main
    rm -rf $B $O; mkdir -p $B $O
    for f in dinput.dll ultnbalive2001_core.dll ddraw.dll ultnbalive2001.ini.default SDL3.dll SDL3-LICENSE.txt CRT-SHADERS-LICENSE.txt gamecontrollerdb.txt gamecontrollerdb-LICENSE.txt THIRD-PARTY-NOTICES.txt; do
        [ -f $M/$f ] || { echo "build: the installer needs dist/Main/$f (./build.sh main first)"; exit 1; }
    done
    sh tools/build_flac.sh
    SETUP=ultnbalive2001-$VERSION-setup.exe
    ( cd $M && find . -type f | sed 's|^\./||' | LC_ALL=C sort ) > $B/files.txt
    sed 's|/|\\|g' $B/files.txt > $B/payload.txt
    { echo '1 24 "installer/setup.manifest"'; echo "100 10 \"$B/payload.txt\""
      n=101; while IFS= read -r f; do echo "$n 10 \"$M/$f\""; n=$((n+1)); done < $B/files.txt
      echo "1 VERSIONINFO FILEVERSION $MAJ,$MIN,$PAT,0 PRODUCTVERSION $MAJ,$MIN,$PAT,0 BEGIN BLOCK \"StringFileInfo\" BEGIN BLOCK \"0c0904b0\" BEGIN"
      echo "VALUE \"FileDescription\", \"ultnbalive2001 setup for NBA Live 2001 (unofficial)\""; echo "VALUE \"ProductName\", \"ultnbalive2001\""
      echo "VALUE \"FileVersion\", \"$VERSION ($STAMP)\""; echo "VALUE \"ProductVersion\", \"$VERSION\""
      echo 'END END BLOCK "VarFileInfo" BEGIN VALUE "Translation", 0x0c09, 1200 END END'; } > $B/setup.rc
    $RC -o $B/setup_res.o $B/setup.rc
    $CC -std=c++17 -O2 -Wall -s -municode -mwindows -static -Wl,--no-insert-timestamp -ffile-prefix-map="$SRC"=. \
        -D_WIN32_WINNT=0x0A00 -DFLAC__NO_DLL -DULT_PROJECT="\"ultnbalive2001\"" -DULT_VERSION="\"$VERSION\"" -Iinstaller_game -Iinstaller -Ikit -Ibuild/flac/include \
        -o $O/$SETUP installer/setup.cpp installer/install.cpp installer/disc.cpp installer/rip.cpp kit/saves.cpp kit/log.cpp installer_game/game.cpp installer_game/ps2crowd.cpp $B/setup_res.o \
        -Lbuild/flac/lib -lFLAC -lbcrypt -lole32 -lshell32 -lcomctl32 -luuid -ladvapi32 -luser32 -lgdi32
    i686-w64-mingw32-objdump -p $O/$SETUP | grep -iE 'DLL Name: (libstdc|libgcc|libwinpthread)' && { echo "build: the installer needs a MinGW runtime DLL"; exit 1; }
    cp $M/THIRD-PARTY-NOTICES.txt $O/                                  # beside the setup too, for the download alone
    rm -f dist/NBALive2001Setup-*.zip
    echo "Setup $VERSION ($STAMP): $(cd $O && find . -type f | sed 's|^\./||' | tr '\n' ' ')"
}

spike() {
    B=$SRC/build/Spike; O=$SRC/dist/Spike
    rm -rf $B $O; mkdir -p $B $O
    python3 tools/gen_thrash_thunks.py thrash_log
    python3 tools/gen_ddraw_thunks.py ddraw_log
    DEFS="-DNBA2001_DEBUG=1 -DNBA2001_VERSION_MAJOR=$MAJ -DNBA2001_VERSION_MINOR=$MIN -DNBA2001_VERSION_PATCH=$PAT -DNBA2001_BUILD_STAMP=\"$STAMP\""
    CF="-O2 -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -I$SRC/common $DEFS -s -static-libgcc"
    $CC $CF -shared -o $O/ultnbalive2001_thrashlog.dll thrash_log/thrash_log.cpp thrash_log/thrash.def -Wl,--enable-stdcall-fixup
    $CC $CF -shared -o $O/ddraw.dll ddraw_log/ddraw_log.cpp ddraw_log/ddraw.def -Wl,--enable-stdcall-fixup
    echo "Spike $VERSION ($STAMP): $(cd $O && find . -type f | sed 's|^\./||' | sort | tr '\n' ' ')"
}

game() {   # $1 Main or Debug
    V=$1; [ $V = Debug ] && D=1 || D=0
    B=$SRC/build/$V; O=$SRC/dist/$V
    rm -rf $B $O; mkdir -p $B $O
    python3 tools/gen_ddraw_stubs.py ddraw_log ddraw
    DEFS="-DNBA2001_DEBUG=$D -DNBA2001_VERSION_MAJOR=$MAJ -DNBA2001_VERSION_MINOR=$MIN -DNBA2001_VERSION_PATCH=$PAT -DNBA2001_BUILD_STAMP=\"$STAMP\""
    CF="-O2 -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -I$SRC/common $DEFS -s -static-libgcc"
    res dinput.dll "NBA Live 2001 fix: loader" 2 $V
    $CC $CF -shared -o $O/dinput.dll loader/loader.cpp loader/dinput.def $B/dinput.dll.res -Wl,--enable-stdcall-fixup -lversion
    # the shared ult kit (src/kit, from the ulttemplate project; tools/ult/kit_update.sh): built with its own settings, in the
    # core and the wrapper only (they need Windows 10 or 11 anyway); never in the loader, which keeps to Windows 98
    mkdir -p $B/kit
    for k in kit/*.cpp; do $CC -std=c++17 -O2 -Wall -D_WIN32_WINNT=0x0A00 -Ikit -c -o $B/kit/$(basename $k .cpp).o $k; done
    i686-w64-mingw32-ar rcs $B/libkit.a $B/kit/*.o
    KIT="-DNBA2001_KIT -Ikit"; KITLIB="$B/libkit.a -Wl,--exclude-libs,ALL -static -lole32 -luuid -lwindowscodecs -lgdi32 -luser32 -ladvapi32"
    res ultnbalive2001_core.dll "NBA Live 2001 fix: core" 2 $V
    $CC $CF -msse2 -mfpmath=sse -c -o $B/mpeg2dec.o core/mpeg2dec.cpp     # the PS2 movies' decoder: SSE2 maths (investigations 12.1)
    i686-w64-mingw32-ar rcs $B/libmpeg2dec.a $B/mpeg2dec.o                  # an archive, so --exclude-libs keeps its names out of the exports
    $CC $CF $KIT -shared -o $O/ultnbalive2001_core.dll core/nba2001core.cpp $B/ultnbalive2001_core.dll.res $B/libmpeg2dec.a $KITLIB
    res ddraw.dll "NBA Live 2001 fix: DirectX 7 on Direct3D 11" 2 $V
    $CC $CF $KIT -shared -o $O/ddraw.dll ddraw/ddraw.cpp ddraw/ddraw.def $B/ddraw.dll.res -Wl,--enable-stdcall-fixup -ldxguid $KITLIB
    cp common/ultnbalive2001.ini.default $O/
    cp third_party/SDL3.dll third_party/SDL3-LICENSE.txt $O/   # SDL3 (32-bit, 3.2.x) ships with its zlib licence
    cp third_party/CRT-SHADERS-LICENSE.txt $O/                # the CRT filter's shaders (MIT) ship with their licence
    # the community controller database (standard 14), pinned: SDL_GameControllerDB c0f11d40, zlib licence
    echo "016addb4a67beb8254c5347522a0a04b8ab8d801  third_party/gamecontrollerdb.txt" | sha1sum -c --quiet - || { echo "build: gamecontrollerdb.txt is not the pinned file"; exit 1; }
    cp third_party/gamecontrollerdb.txt third_party/gamecontrollerdb-LICENSE.txt $O/
    cp third_party/THIRD-PARTY-NOTICES.md $O/THIRD-PARTY-NOTICES.txt     # libFLAC's BSD notice: the installer carries libFLAC
    if [ $V = Debug ]; then
        python3 tools/gen_thrash_thunks.py thrash_log
        python3 tools/gen_ddraw_thunks.py ddraw_log
        res ultnbalive2001_ddrawlog.dll "NBA Live 2001 fix: DirectX 7 call logger (Debug)" 2 $V
        $CC $CF -shared -o $O/ultnbalive2001_ddrawlog.dll ddraw_log/ddraw_log.cpp ddraw_log/ultnbalive2001_ddrawlog.def $B/ultnbalive2001_ddrawlog.dll.res -Wl,--enable-stdcall-fixup
        res ultnbalive2001_thrashlog.dll "NBA Live 2001 fix: THRASH call logger (Debug)" 2 $V
        $CC $CF -shared -o $O/ultnbalive2001_thrashlog.dll thrash_log/thrash_log.cpp thrash_log/thrash.def $B/ultnbalive2001_thrashlog.dll.res -Wl,--enable-stdcall-fixup
    fi
    for f in $(cd $O && find . -type f | sed 's|^\./||'); do
        case "$f" in
            dinput.dll|ultnbalive2001_core.dll|ddraw.dll|ultnbalive2001.ini.default|SDL3.dll|SDL3-LICENSE.txt|CRT-SHADERS-LICENSE.txt) ;;
            gamecontrollerdb.txt|gamecontrollerdb-LICENSE.txt|THIRD-PARTY-NOTICES.txt) ;;
            ultnbalive2001_thrashlog.dll|ultnbalive2001_ddrawlog.dll) [ $V = Debug ] || { echo "build: the loggers are Debug only"; exit 1; } ;;
            *) echo "build: refusing to package $f (not a release file)"; exit 1 ;;
        esac
    done
    ls $O/*.exe 2>/dev/null && { echo "build: no exe of ours but the installer"; exit 1; }
    for f in $O/*.dll; do
        [ $(basename $f) = SDL3.dll ] && continue
        if i686-w64-mingw32-objdump -p $f | grep -qiE "DLL Name: (libstdc|libgcc|libwinpthread)"; then echo "build: $f needs a mingw runtime DLL"; exit 1; fi
    done
    echo "$V $VERSION ($STAMP): $(cd $O && find . -type f | sed 's|^\./||' | sort | tr '\n' ' ')"
}

case "${1:-all}" in
    installer) installer ;;
    all) game Main; game Debug; installer ;;
    main) game Main ;;
    debug) game Debug ;;
    spike) spike ;;
    *) echo "usage: $0 [installer|main|debug|spike]"; exit 1 ;;
esac
