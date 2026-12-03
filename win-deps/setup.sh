#!/bin/sh
# Recreate the mingw-w64 SDL2 dependencies used by the Windows cross build.
# Needs: pip, mingw-w64, Linux SDL2 + SDL2_mixer dev headers (libsdl2-dev, libsdl2-mixer-dev).
set -e
cd "$(dirname "$0")"
mkdir -p include lib bin dl
pip download --no-deps --only-binary=:all: --platform win_amd64 --python-version 3.12 \
    pysdl2-dll==2.32.10 -d dl
python3 -I -c "
import glob, zipfile
z = zipfile.ZipFile(glob.glob('dl/pysdl2_dll-*.whl')[0])
for n in z.namelist():
    if n.endswith(('SDL2.dll', 'SDL2_mixer.dll')): open('bin/' + n.split('/')[-1], 'wb').write(z.read(n))
"
rm -rf include/SDL2 && cp -r /usr/include/SDL2 include/SDL2
rm -f include/SDL2/_real_SDL_config.h
cp SDL_config_mingw.h include/SDL2/SDL_config.h
for dll in SDL2 SDL2_mixer; do
    { echo "LIBRARY $dll.dll"; echo EXPORTS
      x86_64-w64-mingw32-objdump -p bin/$dll.dll | awk '/\[Ordinal\/Name Pointer\] Table/{f=1;next} f&&/^\t\[/{print $NF} f&&/^$/{if(c++)f=0}'
    } > lib/$dll.def
    x86_64-w64-mingw32-dlltool -d lib/$dll.def -l lib/lib$dll.dll.a -D $dll.dll
done
x86_64-w64-mingw32-gcc -O2 -c -Iinclude/SDL2 sdl2main.c -o sdl2main.o
rm -f lib/libSDL2main.a && x86_64-w64-mingw32-ar rcs lib/libSDL2main.a sdl2main.o && rm sdl2main.o
echo "win-deps ready"
