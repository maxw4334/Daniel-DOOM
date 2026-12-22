#!/bin/bash
# Build the UZDoom that comes with the Windows packages, from its source:
#   LLVM_MINGW=/path/to/llvm-mingw tools/uzdoom/build.sh x86_64|aarch64 [work folder]
# -> WORK/uzdoom-ARCH, the folder that goes beside daniel-doom.exe as "uzdoom".
#
# UZDoom (GPLv3) and the libraries it loads for sound (OpenAL Soft and
# libsndfile, LGPL; mpg123, LGPL; Ogg, Vorbis, FLAC, Opus, BSD) are fetched
# from their own repositories.  uzdoom-daniel.patch has what UZDoom needs to
# build with llvm-mingw, a setting for the brightness of white in HDR, and
# a relaxed script check that MyHouse needs.
# Needs: cmake, ninja, git, curl, a compiler for this machine, nasm and
# UZDoom's own Linux build dependencies (for the tools it runs while building).
set -e
here=$(cd "$(dirname "$0")" && pwd)
arch=${1:?x86_64 or aarch64}
mkdir -p "${2:-$here/../../build-uzdoom}"
W=$(cd "${2:-$here/../../build-uzdoom}" && pwd)
bin=${LLVM_MINGW:?folder of llvm-mingw}/bin
J=${JOBS:-$(nproc)}
A=$W/audio I=$W/audio/inst-$arch
export PKG_CONFIG_LIBDIR=/nonexistent     # nothing of this machine's

get() { # repository tag folder
    [ -d "$3" ] || git clone -q --depth 1 -b "$2" "https://github.com/$1" "$3"
}

mkdir -p "$A" "$W/shims"
if [ ! -d "$W/uz504" ]; then
    get UZDoom/UZDoom 5.0.4 "$W/uz504"
    git -C "$W/uz504" apply "$here/uzdoom-daniel.patch"
fi
get kthohr/gcem v1.18.0 "$W/gcem"
get webmproject/libvpx v1.15.2 "$W/libvpx"
get kcat/openal-soft 1.24.3 "$A/openal124"
get libsndfile/libsndfile 1.2.2 "$A/sndfile"
get xiph/ogg v1.3.6 "$A/ogg"
get xiph/vorbis v1.3.7 "$A/vorbis"
get xiph/flac 1.5.0 "$A/flac"
get xiph/opus v1.6.1 "$A/opus"
if [ ! -d "$A/mpg123-1.33.4" ]; then
    curl -sSfL https://www.mpg123.de/download/mpg123-1.33.4.tar.bz2 | tar xj -C "$A"
fi

# Headers under the names Windows' own SDK has.
for h in DbgHelp Shlobj Shlwapi VersionHelpers Windows; do
    echo "#include <$(echo $h | tr A-Z a-z).h>" > "$W/shims/$h.h"
done

tc=$W/tc-$arch-llvm.cmake
cat > "$tc" <<EOF
set(ENV{PKG_CONFIG_LIBDIR} /nonexistent)
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR $arch)
set(CMAKE_C_COMPILER $bin/$arch-w64-mingw32-clang)
set(CMAKE_CXX_COMPILER $bin/$arch-w64-mingw32-clang++)
set(CMAKE_RC_COMPILER $bin/$arch-w64-mingw32-windres)
set(CMAKE_AR $bin/llvm-ar CACHE FILEPATH "")
set(CMAKE_RANLIB $bin/llvm-ranlib CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH $bin/../$arch-w64-mingw32 \$ENV{XROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF

# --- the sound libraries -------------------------------------------------

lib() { # name source options...
    local n=$1 s=$2 b=$A/d-$arch-$1 log=$A/$1-$arch.log
    shift 2
    XROOT=$I cmake -S "$s" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$tc" -DCMAKE_INSTALL_PREFIX="$I" \
        -DCMAKE_PREFIX_PATH=/ -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_TESTING=OFF "$@" > "$log" 2>&1 \
      && XROOT=$I ninja -C "$b" -j"$J" install >> "$log" 2>&1 \
      || { echo "$n failed: see $log" >&2; return 1; }
}
static=-DBUILD_SHARED_LIBS=OFF
dll="-DBUILD_SHARED_LIBS=ON -DCMAKE_SHARED_LINKER_FLAGS=-static"
opus= mpg=
if [ "$arch" = aarch64 ]; then
    # their ways of asking an ARM processor what it can do are not Windows'
    opus=-DOPUS_DISABLE_INTRINSICS=ON
    mpg="-DHAVE_ARCH_IS_ARM64=0 -DARCH_IS_ARM64=0"
fi
lib ogg "$A/ogg" $static
lib vorbis "$A/vorbis" $static
lib flac "$A/flac" $static -DENABLE_MULTITHREADING=OFF -DBUILD_PROGRAMS=OFF \
    -DBUILD_EXAMPLES=OFF -DBUILD_TESTS=OFF -DBUILD_DOCS=OFF \
    -DINSTALL_MANPAGES=OFF -DBUILD_CXXLIBS=OFF -DWITH_STACK_PROTECTOR=OFF
lib opus "$A/opus" $static -DOPUS_BUILD_PROGRAMS=OFF $opus
lib sndfile "$A/sndfile" $dll -DCMAKE_C_FLAGS=-DFLAC__NO_DLL \
    -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DENABLE_MPEG=OFF -DENABLE_CPACK=OFF
lib mpg123 "$A/mpg123-1.33.4/ports/cmake" $dll -DBUILD_LIBOUT123=OFF \
    -DBUILD_PROGRAMS=OFF $mpg
lib openal "$A/openal124" $dll "-DCMAKE_CXX_FLAGS=-include cstdlib" \
    -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF

# --- libvpx, for the films some mods play --------------------------------

V=$W/vpx-$arch
if [ ! -f "$V/inst/lib/libvpx.a" ]; then
    mkdir -p "$V"
    t=x86_64-win64-gcc; [ "$arch" = aarch64 ] && t=arm64-win64-gcc
    (cd "$V" && CROSS=$bin/$arch-w64-mingw32- "$W/libvpx/configure" --target=$t \
        --prefix="$V/inst" --disable-examples --disable-tools --disable-docs \
        --disable-unit-tests --disable-vp8-encoder --disable-vp9-encoder \
        --enable-static --disable-shared --disable-multithread \
        --disable-spatial-resampling \
        --as=$([ "$arch" = aarch64 ] && echo auto || echo nasm) \
      && make -j"$J" && make install) > "$W/vpx-$arch.log" 2>&1
fi

# --- UZDoom --------------------------------------------------------------

# its own tools (lemon, re2c), for this machine
if [ ! -f "$W/bl/ImportExecutables.cmake" ]; then
    env -u PKG_CONFIG_LIBDIR cmake -S "$W/uz504" -B "$W/bl" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DFORCE_NO_LTO=ON > "$W/bl.log" 2>&1
fi
ninja -C "$W/bl" -j"$J" lemon re2c >> "$W/bl.log" 2>&1

B=$W/${BUILD_DIR:-win-$arch}
# It takes the address of the first item of lists that may be empty, which
# clang takes as proof that they are not (it then hangs without a controller).
F="-I$W/shims -fno-delete-null-pointer-checks"
cmake -S "$W/uz504" -B "$B" -G Ninja "-DCMAKE_C_FLAGS=$F" "-DCMAKE_CXX_FLAGS=$F" \
    -DCMAKE_BUILD_TYPE=Release -DFORCE_NO_LTO=ON -DPK3_QUIET_ZIPDIR=ON \
    -DCMAKE_TOOLCHAIN_FILE="$tc" \
    -DIMPORT_EXECUTABLES="$W/bl/ImportExecutables.cmake" \
    -DVPX_INCLUDE_DIR="$V/inst/include" -DVPX_LIBRARIES="$V/inst/lib/libvpx.a" \
    -Denable-openmp=OFF -DGCEM_INCLUDE_DIR="$W/gcem/include" \
    "-DCMAKE_EXE_LINKER_FLAGS=-static -mwindows" > "$B.log" 2>&1
ninja -C "$B" -j"$J" >> "$B.log" 2>&1 || { echo "UZDoom failed: see $B.log" >&2; exit 1; }

# --- the folder ----------------------------------------------------------

O=$W/uzdoom-$arch
mkdir -p "$O/soundfonts" "$O/fm_banks" "$O/licenses"
"$bin/llvm-strip" --strip-all -o "$O/uzdoom.exe" "$B/uzdoom.exe"
for l in OpenAL32:soft_oal libsndfile:sndfile libmpg123:libmpg123-0; do
    "$bin/llvm-strip" --strip-all -o "$O/${l#*:}.dll" "$I/bin/${l%:*}.dll"
done
cp "$B"/*.pk3 "$O/"
cp "$W/uz504"/soundfont/* "$O/soundfonts/"
cp "$W/uz504"/fm_banks/* "$O/fm_banks/"
cp "$W/uz504"/docs/licenses/* "$O/licenses/"
cp "$W/uz504/LICENSE" "$O/licenses/UZDoom.txt"
cp "$W/uz504/branding/BRANDING-LICENSE.md" "$O/licenses/UZDoom-branding.txt"
cp "$A/openal124/COPYING" "$O/licenses/OpenAL-Soft.txt"
cp "$A/sndfile/COPYING" "$O/licenses/libsndfile.txt"
cp "$A/mpg123-1.33.4/COPYING" "$O/licenses/mpg123.txt"
cp "$A/ogg/COPYING" "$O/licenses/ogg.txt"
cp "$A/vorbis/COPYING" "$O/licenses/vorbis.txt"
cp "$A/flac/COPYING.Xiph" "$O/licenses/FLAC.txt"
cp "$A/opus/COPYING" "$O/licenses/opus.txt"
cp "$W/libvpx/LICENSE" "$O/licenses/libvpx.txt"
cp "$W/gcem/LICENSE" "$O/licenses/gcem.txt"
cat > "$O/SOURCE.txt" <<EOF
UZDoom 5.0.4, built from its source (https://github.com/UZDoom/UZDoom, tag
5.0.4) for Daniel DOOM, with the changes in tools/uzdoom/uzdoom-daniel.patch of
https://github.com/maxw4334/Daniel-DOOM; tools/uzdoom/build.sh there builds
this folder.  They make it compile with llvm-mingw, add a brightness for HDR
(vk_hdr_paperwhite) and accept the scripts of MyHouse.  UZDoom is under the
GNU GPL version 3; the licenses folder has its and its libraries' licences.
EOF
echo "$O"
