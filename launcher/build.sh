#!/bin/sh
# Daniel DOOM Launcher for Windows: ./launcher/build.sh -> build-win/src/daniel-doom-launcher.exe
set -e
cd "$(dirname "$0")"
mkdir -p ../build-win/src
x86_64-w64-mingw32-windres launcher.rc -O coff -o ../build-win/launcher-res.o
x86_64-w64-mingw32-gcc -O2 -Wall -municode -mwindows -o ../build-win/src/daniel-doom-launcher.exe \
  launcher.c ../src/launcher/alphadata.c ../src/launcher/inflate.c ../build-win/launcher-res.o -lcomctl32 -lcomdlg32 -lshell32 -lgdi32 -luser32 -static
