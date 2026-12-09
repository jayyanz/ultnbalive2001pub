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
    B=$SRC/build/Setup; O=$SRC/dist/Setup
    rm -rf $B $O; mkdir -p $B $O
    DEFS="-DNBA2001_DEBUG=0 -DNBA2001_VERSION_MAJOR=$MAJ -DNBA2001_VERSION_MINOR=$MIN -DNBA2001_VERSION_PATCH=$PAT -DNBA2001_BUILD_STAMP=\"$STAMP\""
    CF="-O2 -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -I$SRC/common $DEFS -s -static-libgcc"
    SETUP=ultnbalive2001-$VERSION-setup.exe
    res $SETUP "NBA Live 2001 fix: install from disc" 1 Setup "1 24 \"$SRC/installer/installer.manifest\""
    $CC $CF -mwindows -o $O/$SETUP installer/installer.cpp $B/$SETUP.res \
        -lcomctl32 -lcomdlg32 -lshell32
    for f in $(cd $O && find . -type f | sed 's|^\./||'); do
        case "$f" in
            "$SETUP") ;;
            *) echo "build: refusing to package $f (not a release file)"; exit 1 ;;
        esac
    done
    # the installer carries the Main release files (built first: ./build.sh main) and writes them after the disc
    M=$SRC/dist/Main
    for f in dinput.dll ultnbalive2001_core.dll ddraw.dll ultnbalive2001.ini.default SDL3.dll SDL3-LICENSE.txt CRT-SHADERS-LICENSE.txt; do
        [ -f $M/$f ] || { echo "build: the installer needs dist/Main/$f (./build.sh main first)"; exit 1; }
    done
    python3 tools/pack_payload.py $O/$SETUP $M/dinput.dll $M/ultnbalive2001_core.dll $M/ddraw.dll \
        $M/ultnbalive2001.ini.default $M/SDL3.dll $M/SDL3-LICENSE.txt $M/CRT-SHADERS-LICENSE.txt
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
    $CC $CF $KIT -shared -o $O/ultnbalive2001_core.dll core/nba2001core.cpp $B/ultnbalive2001_core.dll.res $KITLIB
    res ddraw.dll "NBA Live 2001 fix: DirectX 7 on Direct3D 11" 2 $V
    $CC $CF $KIT -shared -o $O/ddraw.dll ddraw/ddraw.cpp ddraw/ddraw.def $B/ddraw.dll.res -Wl,--enable-stdcall-fixup -ldxguid $KITLIB
    cp common/ultnbalive2001.ini.default $O/
    cp third_party/SDL3.dll third_party/SDL3-LICENSE.txt $O/   # SDL3 (32-bit, 3.2.x) ships with its zlib licence
    cp third_party/CRT-SHADERS-LICENSE.txt $O/                # the CRT filter's shaders (MIT) ship with their licence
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
