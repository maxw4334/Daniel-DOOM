#!/bin/sh
# Build Daniel DOOM for the web.
#
# Needs Emscripten plus SDL2 and SDL2_mixer built with it, installed under
# $WEB_SDL_PREFIX (default ../websrc/prefix; see web/README.md).  The page
# ends up in web/dist; serve that directory over HTTP(S).
set -e
cd "$(dirname "$0")/.."
touch src/doom/c_console.c   # the console shows this build's date and time
PREFIX=${WEB_SDL_PREFIX:-$(cd .. && pwd)/websrc/prefix}
mkdir -p build-web
cd build-web
emcmake cmake .. -DCMAKE_BUILD_TYPE=Release -DWEB_OWN_SDL=ON \
    -DENABLE_SDL2_NET=OFF -DCMAKE_PREFIX_PATH="$PREFIX" \
    -DSDL2_DIR="$PREFIX/lib/cmake/SDL2" \
    -DSDL2_mixer_DIR="$PREFIX/lib/cmake/SDL2_mixer" \
    -DCMAKE_DISABLE_FIND_PACKAGE_FluidSynth=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_SampleRate=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_PNG=ON \
    "-DCMAKE_C_FLAGS=-D'EM_JS_DEPS(a,b)='"
emmake make -j8 daniel-doom
cd ..
mkdir -p web/dist
cp web/index.html web/launcher.js web/touch.js web/touch.css web/dist/
cp build-web/src/daniel-doom.js build-web/src/daniel-doom.wasm web/dist/
# Doom 1.0/1.2 emulation patch (CC BY 4.0, Michael Day), served as text.
cp data/doom12/doom12.deh web/dist/doom12.deh.txt
echo "web/dist is ready"
