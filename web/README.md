# Daniel DOOM on the web

A WebAssembly build of Daniel DOOM with a launcher page and touch controls
for phones and tablets. No game data is included: players add their own
WADs, which are kept in the browser's IndexedDB.

## Building

Needs Emscripten and SDL2 + SDL2_mixer built with it. With Emscripten's own
SDL ports available, the stock upstream build works; this tree builds them
from source instead:

    # SDL2 (2.32.x) and SDL2_mixer (2.8.x) sources, then:
    emcmake cmake <SDL2 src> -DSDL_SHARED=OFF -DSDL_STATIC=ON \
        -DCMAKE_INSTALL_PREFIX=$PREFIX "-DCMAKE_C_FLAGS=-D'EM_JS_DEPS(a,b)='"
    emmake make install
    emcmake cmake <SDL2_mixer src> -DBUILD_SHARED_LIBS=OFF \
        -DSDL2_DIR=$PREFIX/lib/cmake/SDL2 -DCMAKE_INSTALL_PREFIX=$PREFIX \
        -DSDL2MIXER_{FLAC,MOD,MP3,MIDI,OPUS,VORBIS,WAVPACK,GME,CMD}=OFF
    emmake make install

    WEB_SDL_PREFIX=$PREFIX web/build.sh

`web/dist` then holds the page; serve it over HTTP(S).

## Touch controls

- Play: floating stick on the left (move/strafe), swipe on the right (turn),
  FIRE, USE, previous/next weapon, MAP, RUN (toggle), MENU.
- Menus, title, intermission: d-pad, OK, Y and N.
- The launcher has turn speed, left-handed layout and a switch to show the
  touch controls on desktop.
