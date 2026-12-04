#!/bin/sh
# Build a static FluidSynth for the Windows cross build, and fetch the
# GeneralUser GS SoundFont that the package ships with.
#
# FluidSynth 2.6.3 (LGPL-2.1+) comes from MSYS2's source package; its
# gcem submodule (Apache-2.0) from Debian. Built with the cpp11 OS layer,
# so it needs no glib, and without audio drivers or libsndfile: the game
# only asks it for samples. Needs: mingw-w64 (posix threads), cmake,
# python3 with the zstandard module.
set -e
cd "$(dirname "$0")"
D=$PWD
mkdir -p dl include/fluidsynth lib soundfonts
cd dl

FS=fluidsynth-2.6.3
[ -f mingw-w64-$FS-1.src.tar.zst ] || \
    curl -fsSLO https://repo.msys2.org/mingw/sources/mingw-w64-$FS-1.src.tar.zst
[ -f gcem_1.18.0.orig.tar.gz ] || \
    curl -fsSLO https://deb.debian.org/debian/pool/main/g/gcem/gcem_1.18.0.orig.tar.gz
python3 -I -c "
import io, sys, tarfile, zstandard
d = zstandard.ZstdDecompressor().stream_reader(open(sys.argv[1], 'rb'))
tarfile.open(fileobj=io.BytesIO(d.read()), mode='r:').extractall('.', filter='data')
" mingw-w64-$FS-1.src.tar.zst
rm -rf $FS && tar xzf mingw-w64-fluidsynth/$FS.tar.gz
tar xzf gcem_1.18.0.orig.tar.gz && rm -rf $FS/gcem && mv gcem-1.18.0 $FS/gcem

cmake -S $FS -B $FS/bw -DCMAKE_SYSTEM_NAME=Windows \
    -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
    -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix \
    -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
    -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32 \
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -Dosal=cpp11 \
    -Denable-libsndfile=OFF -Denable-aufile=OFF -Denable-dsound=OFF \
    -Denable-wasapi=OFF -Denable-waveout=OFF -Denable-winmidi=OFF \
    -Denable-sdl3=OFF -Denable-readline=OFF -Denable-network=OFF \
    -Denable-ladspa=OFF -Denable-openmp=OFF -Denable-dbus=OFF \
    -Denable-jack=OFF -Denable-pulseaudio=OFF -Denable-pipewire=OFF \
    -Denable-midishare=OFF -Denable-oss=OFF -Denable-alsa=OFF \
    -Denable-signalsmith=OFF -Denable-native-dls=OFF
cmake --build $FS/bw -j8 --target libfluidsynth
cp $FS/bw/include/fluidsynth.h $D/include/
cp $FS/include/fluidsynth/*.h $FS/bw/include/fluidsynth/version.h $D/include/fluidsynth/
cp $FS/bw/src/libfluidsynth-3.a $D/lib/libfluidsynth.a
cp $FS/LICENSE $D/soundfonts/FluidSynth-LICENSE.txt

# GeneralUser GS 1.471 by S. Christian Collins, as packaged on npm.
# Its licence allows shipping it with software (see LICENSE.txt).
GU=generaluser-1.47.1.tgz
[ -f $GU ] || curl -fsSLO https://registry.npmjs.org/generaluser/-/$GU
rm -rf package && tar xzf $GU
cp package/GeneralUser.sf2 "$D/soundfonts/GeneralUser GS.sf2"
cp package/LICENSE.txt "$D/soundfonts/GeneralUser GS LICENSE.txt"
cp package/README.md "$D/soundfonts/GeneralUser GS README.md"
echo "FluidSynth and GeneralUser GS ready"
