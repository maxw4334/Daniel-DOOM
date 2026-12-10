#!/bin/sh
# Build the Windows on ARM64 dependencies with llvm-mingw:
#   LLVM_MINGW=/path/to/llvm-mingw win-deps-arm64/setup.sh
# SDL2 and SDL2_mixer from the sources the Android build fetches
# (android/deps/dl), FluidSynth from the source win-deps/fluidsynth.sh
# unpacks (run that first). Installs into win-deps-arm64/{bin,include,lib}.
set -e
cd "$(dirname "$0")"
D=$PWD
R=$D/..
: "${LLVM_MINGW:?set LLVM_MINGW to the llvm-mingw folder}"
TC="-DCMAKE_TOOLCHAIN_FILE=$R/cmake/mingw-arm64-toolchain.cmake -DLLVM_MINGW=$LLVM_MINGW -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$D"
mkdir -p src
SDL=SDL2-2.32.10
MIX=SDL2_mixer-2.8.0
FS=fluidsynth-2.6.3
[ -f "$R/android/deps/dl/$SDL.tar.gz" ] || { echo "run android/build-native.sh once to fetch $SDL"; exit 1; }
[ -d "$R/win-deps/dl/$FS" ] || "$R/win-deps/fluidsynth.sh"
[ -d src/$SDL ] || tar xzf "$R/android/deps/dl/$SDL.tar.gz" -C src
[ -d src/$MIX ] || tar xzf "$R/android/deps/dl/$MIX.tar.gz" -C src

if [ ! -f lib/libSDL2.dll.a ]; then
    cmake -S src/$SDL -B src/build-sdl $TC -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
    cmake --build src/build-sdl -j8
    cmake --install src/build-sdl
fi
if [ ! -f lib/libSDL2_mixer.dll.a ]; then
    cmake -S src/$MIX -B src/build-mixer $TC -DSDL2_DIR=$D/lib/cmake/SDL2 \
        -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_SAMPLES=OFF \
        -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_MOD=OFF -DSDL2MIXER_OPUS=OFF \
        -DSDL2MIXER_WAVPACK=OFF -DSDL2MIXER_GME=OFF \
        -DSDL2MIXER_VORBIS=STB -DSDL2MIXER_FLAC_LIBFLAC=OFF \
        -DSDL2MIXER_MP3_MPG123=OFF
    cmake --build src/build-mixer -j8
    cmake --install src/build-mixer
fi
if [ ! -f lib/libfluidsynth.a ]; then
    cmake -S "$R/win-deps/dl/$FS" -B src/build-fluidsynth $TC \
        -DBUILD_SHARED_LIBS=OFF -Dosal=cpp11 \
        -Denable-libsndfile=OFF -Denable-aufile=OFF -Denable-dsound=OFF \
        -Denable-wasapi=OFF -Denable-waveout=OFF -Denable-winmidi=OFF \
        -Denable-sdl3=OFF -Denable-readline=OFF -Denable-network=OFF \
        -Denable-ladspa=OFF -Denable-openmp=OFF -Denable-dbus=OFF \
        -Denable-jack=OFF -Denable-pulseaudio=OFF -Denable-pipewire=OFF \
        -Denable-midishare=OFF -Denable-oss=OFF -Denable-alsa=OFF \
        -Denable-signalsmith=OFF -Denable-native-dls=OFF
    cmake --build src/build-fluidsynth -j8 --target libfluidsynth
    mkdir -p include/fluidsynth
    cp src/build-fluidsynth/include/fluidsynth.h include/
    cp "$R/win-deps/dl/$FS"/include/fluidsynth/*.h src/build-fluidsynth/include/fluidsynth/version.h include/fluidsynth/
    cp src/build-fluidsynth/src/libfluidsynth-3.a lib/libfluidsynth.a
fi
echo "win-deps-arm64 ready"
