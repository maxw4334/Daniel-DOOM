#!/bin/sh
# Cross-compile the Windows build: ./build-windows.sh  ->  build-win/src/*.exe
set -e
cd "$(dirname "$0")"
tools/check-shaders.sh   # NVIDIA rejects GLSL that Mesa lets through
touch src/doom/c_console.c src/i_video.c   # the console and title show this build's date and time
[ -f win-deps/lib/libSDL2.dll.a ] || win-deps/setup.sh
[ -f win-deps/lib/libfluidsynth.a ] && [ -f "win-deps/soundfonts/GeneralUser GS.sf2" ] || win-deps/fluidsynth.sh
D=$PWD/win-deps
cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw64-toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
  -DENABLE_SDL2_NET=OFF \
  -DSDL2_INCLUDE_DIR=$D/include/SDL2 -DSDL2_LIBRARY=$D/lib/libSDL2.dll.a -DSDL2_MAIN_LIBRARY=$D/lib/libSDL2main.a \
  -DSDL2_MIXER_INCLUDE_DIR=$D/include/SDL2 -DSDL2_MIXER_LIBRARY=$D/lib/libSDL2_mixer.dll.a \
  -DFluidSynth_DIR=$D \
  "-DCMAKE_EXE_LINKER_FLAGS=-static-libgcc -static-libstdc++" \
  "-DCMAKE_C_STANDARD_LIBRARIES=-Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32" \
  "-DCMAKE_CXX_STANDARD_LIBRARIES=-Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32" \
  -DCMAKE_DISABLE_FIND_PACKAGE_PNG=ON \
  -DCMAKE_DISABLE_FIND_PACKAGE_SampleRate=ON -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON
cmake --build build-win -j8 --target daniel-doom daniel-doom-alpha05 daniel-heretic daniel-hexen daniel-strife
launcher/build.sh
# The alphas: 0.5 is built above; 0.4 and 0.3 come from the recompiler,
# whose generated code (from id's executables) stays outside this repo.
cp build-win/src/alpha05/daniel-doom-alpha05.exe build-win/src/
if [ -d ../recomp ] && [ -d ../rc04/gen ] && [ -d ../rc03/gen ]; then
  make -s -C ../recomp GEN=../rc04/gen build/daniel-doom-alpha04.exe
  make -s -C ../recomp GEN=../rc03/gen build/daniel-doom-alpha03.exe
  x86_64-w64-mingw32-strip -o build-win/src/daniel-doom-alpha04.exe ../recomp/build/daniel-doom-alpha04.exe
  x86_64-w64-mingw32-strip -o build-win/src/daniel-doom-alpha03.exe ../recomp/build/daniel-doom-alpha03.exe
else
  echo "build-windows.sh: ../recomp not found, the 0.3 and 0.4 alphas are not built" >&2
fi
cp win-deps/bin/SDL2.dll win-deps/bin/SDL2_mixer.dll build-win/src/
# Doom 1.0/1.2 emulation patch (CC-BY 4.0, Michael Day) goes next to the exe.
cp data/doom12/doom12.deh data/doom12/doom12.txt build-win/src/
# GeneralUser GS (S. Christian Collins) and FluidSynth's licence.
mkdir -p build-win/src/soundfonts
cp win-deps/soundfonts/* build-win/src/soundfonts/
