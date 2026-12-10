#!/bin/sh
# libFLAC 1.4.3 (BSD licence), static, for the installer's CD music rip. Output: out/flac. From ultdaytonausa.
# -mstackrealign: its SSE code runs on worker threads whose stacks Windows aligns to 4 bytes.
set -e
cd "$(dirname "$0")/.."
OUT="$PWD/build/flac"; TAG=1.4.3; COMMIT=28e4f0528c76b296c561e922ba67d43751990599
[ -f "$OUT/lib/libFLAC.a" ] && exit 0
mkdir -p build
cat > build/mingw32.cmake <<C
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i686)
set(CMAKE_C_COMPILER i686-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER i686-w64-mingw32-g++)
set(CMAKE_RC_COMPILER i686-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/i686-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
C
[ -d build/flac-src ] || git -c advice.detachedHead=false clone -q --depth 1 --branch $TAG https://github.com/xiph/flac build/flac-src
got=$(git -C build/flac-src rev-parse HEAD)
[ "$got" = "$COMMIT" ] || { echo "libFLAC is at $got, not the pinned $COMMIT" >&2; exit 1; }
cmake -S build/flac-src -B build/flac-build -DCMAKE_TOOLCHAIN_FILE="$PWD/build/mingw32.cmake" -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF -DWITH_OGG=OFF -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF -DBUILD_DOCS=OFF \
  -DINSTALL_MANPAGES=OFF -DBUILD_CXXLIBS=OFF -DWITH_FORTIFY_SOURCE=OFF -DWITH_STACK_PROTECTOR=OFF -DCMAKE_INSTALL_PREFIX="$OUT" \
  -DCMAKE_C_FLAGS="-mstackrealign -ffile-prefix-map=$PWD/build/flac-src=flac" > build/flac.log 2>&1
cmake --build build/flac-build -j2 >> build/flac.log 2>&1 && cmake --install build/flac-build >> build/flac.log 2>&1
echo "libFLAC $TAG built"
