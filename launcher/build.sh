#!/bin/sh
# Daniel DOOM Launcher for Windows: ./launcher/build.sh -> build-win/src/daniel-doom-launcher.exe
set -e
cd "$(dirname "$0")"
mkdir -p ../build-win/src
x86_64-w64-mingw32-windres launcher.rc -O coff -o ../build-win/launcher-res.o
x86_64-w64-mingw32-gcc -O2 -Wall -municode -mwindows -o ../build-win/src/daniel-doom-launcher.exe \
  launcher.c ../build-win/launcher-res.o -lcomctl32 -lcomdlg32 -lshell32 -lgdi32 -luser32 -static
# The alphas' own launcher (0.3 / 0.4 / 0.5); the main launcher lists the
# alphas only when this sits next to it.
x86_64-w64-mingw32-gcc -O2 -Wall -municode -mwindows -o ../build-win/src/daniel-doom-alphas.exe \
  ../src/launcher/alphas_win.c ../src/launcher/alphadata.c ../src/launcher/inflate.c \
  ../build-win/launcher-res.o -lcomdlg32 -lshell32 -lgdi32 -luser32 -lole32 -static
