#!/bin/sh
# Cross-compile the Windows on ARM64 build (Surface and other Snapdragon
# PCs) with llvm-mingw:
#   LLVM_MINGW=/path/to/llvm-mingw ./build-windows-arm64.sh  ->  build-winarm/src/*.exe
set -e
cd "$(dirname "$0")"
: "${LLVM_MINGW:?set LLVM_MINGW to the llvm-mingw folder}"
export LLVM_MINGW
tools/check-shaders.sh
touch src/doom/c_console.c src/i_video.c
[ -f win-deps-arm64/lib/libfluidsynth.a ] || win-deps-arm64/setup.sh
[ -f "win-deps/soundfonts/GeneralUser GS.sf2" ] || win-deps/fluidsynth.sh
D=$PWD/win-deps-arm64
cmake -B build-winarm -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-arm64-toolchain.cmake -DLLVM_MINGW=$LLVM_MINGW \
  -DCMAKE_BUILD_TYPE=Release -DENABLE_SDL2_NET=OFF \
  -DSDL2_INCLUDE_DIR=$D/include/SDL2 -DSDL2_LIBRARY=$D/lib/libSDL2.dll.a -DSDL2_MAIN_LIBRARY=$D/lib/libSDL2main.a \
  -DSDL2_MIXER_INCLUDE_DIR=$D/include/SDL2 -DSDL2_MIXER_LIBRARY=$D/lib/libSDL2_mixer.dll.a \
  -DFluidSynth_DIR=$D \
  "-DCMAKE_EXE_LINKER_FLAGS=-static" \
  "-DCMAKE_C_FLAGS=-Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=return-mismatch" \
  -DCMAKE_DISABLE_FIND_PACKAGE_PNG=ON \
  -DCMAKE_DISABLE_FIND_PACKAGE_SampleRate=ON -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON
cmake --build build-winarm -j8 --target daniel-doom daniel-heretic daniel-hexen daniel-strife
# the launcher
B=build-winarm
$LLVM_MINGW/bin/aarch64-w64-mingw32-windres launcher/launcher.rc -O coff -o $B/launcher-res.o
$LLVM_MINGW/bin/aarch64-w64-mingw32-clang -O2 -Wall -municode -mwindows -o $B/src/daniel-doom-launcher.exe \
  launcher/launcher.c src/launcher/alphadata.c src/launcher/inflate.c $B/launcher-res.o -lcomctl32 -lcomdlg32 -lshell32 -lgdi32 -luser32 -static
cp $D/bin/SDL2.dll $D/bin/SDL2_mixer.dll $B/src/
cp data/doom12/doom12.deh data/doom12/doom12.txt $B/src/
mkdir -p $B/src/soundfonts
cp win-deps/soundfonts/* $B/src/soundfonts/
echo "build-winarm/src is ready"
