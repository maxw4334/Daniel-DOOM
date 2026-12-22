#!/bin/sh
# Build Daniel DOOM's native libraries for Android (arm64-v8a):
# libSDL2.so, libSDL2_mixer.so and libmain.so (Doom; Heretic, Hexen and
# Strife in libmain_<game>.so; FluidSynth linked in statically), and put them, with GeneralUser GS, where Gradle finds them.
#
# Needs: the Android NDK (ANDROID_NDK_HOME, or $ANDROID_HOME/ndk/<version>),
# cmake, curl, and FluidSynth's sources fetched by ../win-deps/fluidsynth.sh.
set -e
cd "$(dirname "$0")"
A=$PWD
ROOT=$(cd .. && pwd)
touch "$ROOT/src/doom/c_console.c"   # the console shows this build's date and time
ABI=${ABI:-arm64-v8a}      # x86_64 for an emulator (then gradle -Pabi=x86_64)
API=24
: "${ANDROID_HOME:=$HOME/android-sdk}"
if [ -z "$ANDROID_NDK_HOME" ]; then
    ANDROID_NDK_HOME=$(ls -d "$ANDROID_HOME"/ndk/* | sort -V | tail -1)
fi
TC=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake
P=$A/deps/prefix-$ABI
JOBS=${JOBS:-8}
mkdir -p deps/dl "$P"

NDKFLAGS="-DCMAKE_TOOLCHAIN_FILE=$TC -DANDROID_ABI=$ABI \
  -DANDROID_PLATFORM=android-$API -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$P \
  -DCMAKE_FIND_ROOT_PATH=$P -DCMAKE_PREFIX_PATH=$P"

# SOURCES_CACHE: a folder that may already hold the tarballs.
fetch() {
    [ -f "deps/dl/$2" ] && return
    if [ -n "$SOURCES_CACHE" ] && [ -f "$SOURCES_CACHE/$2" ]; then
        cp "$SOURCES_CACHE/$2" deps/dl/
    else
        curl -fsSL --retry 4 -o "deps/dl/$2" "$1/$2"
    fi
}

SDL=SDL2-2.32.10
MIX=SDL2_mixer-2.8.0
fetch https://www.libsdl.org/release $SDL.tar.gz
fetch https://www.libsdl.org/projects/SDL_mixer/release $MIX.tar.gz
[ -d deps/$SDL ] || tar xzf deps/dl/$SDL.tar.gz -C deps
[ -d deps/$MIX ] || tar xzf deps/dl/$MIX.tar.gz -C deps

# SDL's own Java glue goes with the library it was written for.
rm -rf app/src/main/java/org/libsdl
mkdir -p app/src/main/java/org/libsdl
cp -r deps/$SDL/android-project/app/src/main/java/org/libsdl/app \
      app/src/main/java/org/libsdl/

if [ ! -f "$P/lib/libSDL2.so" ]; then
    cmake -S deps/$SDL -B deps/build-sdl-$ABI $NDKFLAGS \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
    cmake --build deps/build-sdl-$ABI -j$JOBS
    cmake --install deps/build-sdl-$ABI
fi

if [ ! -f "$P/lib/libSDL2_mixer.so" ]; then
    cmake -S deps/$MIX -B deps/build-mixer-$ABI $NDKFLAGS \
        -DSDL2_DIR=$P/lib/cmake/SDL2 -DBUILD_SHARED_LIBS=ON \
        -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_SAMPLES=OFF \
        -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_MOD=OFF -DSDL2MIXER_OPUS=OFF \
        -DSDL2MIXER_WAVPACK=OFF -DSDL2MIXER_GME=OFF \
        -DSDL2MIXER_VORBIS=STB -DSDL2MIXER_FLAC_LIBFLAC=OFF \
        -DSDL2MIXER_MP3_MPG123=OFF
    cmake --build deps/build-mixer-$ABI -j$JOBS
    cmake --install deps/build-mixer-$ABI
fi

FS=$ROOT/win-deps/dl/fluidsynth-2.6.3
[ -d "$FS" ] || "$ROOT/win-deps/fluidsynth.sh"
if [ ! -f "$P/lib/libfluidsynth.a" ]; then
    cmake -S $FS -B deps/build-fluidsynth-$ABI $NDKFLAGS \
        -DBUILD_SHARED_LIBS=OFF -Dosal=cpp11 \
        -Denable-libsndfile=OFF -Denable-aufile=OFF -Denable-opensles=OFF \
        -Denable-oboe=OFF -Denable-sdl3=OFF -Denable-readline=OFF \
        -Denable-network=OFF -Denable-ladspa=OFF -Denable-openmp=OFF \
        -Denable-dbus=OFF -Denable-jack=OFF -Denable-pulseaudio=OFF \
        -Denable-pipewire=OFF -Denable-midishare=OFF -Denable-oss=OFF \
        -Denable-alsa=OFF -Denable-signalsmith=OFF -Denable-native-dls=OFF \
        -Denable-threads=ON
    cmake --build deps/build-fluidsynth-$ABI -j$JOBS --target libfluidsynth
    mkdir -p $P/include/fluidsynth
    cp deps/build-fluidsynth-$ABI/include/fluidsynth.h $P/include/
    cp $FS/include/fluidsynth/*.h \
       deps/build-fluidsynth-$ABI/include/fluidsynth/version.h \
       $P/include/fluidsynth/
    cp deps/build-fluidsynth-$ABI/src/libfluidsynth*.a $P/lib/libfluidsynth.a
fi

cmake -S "$ROOT" -B deps/build-game-$ABI $NDKFLAGS \
    -DSDL2_DIR=$P/lib/cmake/SDL2 -DSDL2_mixer_DIR=$P/lib/cmake/SDL2_mixer \
    -DENABLE_SDL2_NET=OFF -DFluidSynth_DIR=$P \
    -DCMAKE_DISABLE_FIND_PACKAGE_PNG=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_SampleRate=ON
cmake --build deps/build-game-$ABI -j$JOBS --target main main_heretic main_hexen main_strife

L=app/src/main/jniLibs/$ABI
mkdir -p $L
cp $P/lib/libSDL2.so $P/lib/libSDL2_mixer.so deps/build-game-$ABI/src/libmain.so \
   deps/build-game-$ABI/src/libmain_heretic.so deps/build-game-$ABI/src/libmain_hexen.so \
   deps/build-game-$ABI/src/libmain_strife.so $L/
"$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip $L/*.so

# The SoundFont travels as an asset; the app copies it out on first run.
mkdir -p app/src/main/assets/soundfonts
SF="$ROOT/win-deps/soundfonts"
cp "$SF/GeneralUser GS.sf2" "$SF/GeneralUser GS LICENSE.txt" \
   "$SF/FluidSynth-LICENSE.txt" app/src/main/assets/soundfonts/
cp "$ROOT/data/doom12/doom12.deh" app/src/main/assets/
echo "Native libraries ready in android/$L"
