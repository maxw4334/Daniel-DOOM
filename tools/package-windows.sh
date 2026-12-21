#!/bin/sh
# Put a Windows build into its package folder:
#   tools/package-windows.sh build-win/src FOLDER strip-program
# Only the four games go in (no tools or setup program), without debug
# information; the unstripped ones stay in the build folder.
set -e
src=${1:?build folder}; dst=${2:?package folder}; strip=${3:?strip program}
for g in daniel-doom daniel-heretic daniel-hexen daniel-strife; do
    "$strip" --strip-all -o "$dst/$g.exe" "$src/$g.exe"
done
cp "$src/SDL2.dll" "$src/SDL2_mixer.dll" "$src/doom12.deh" "$src/doom12.txt" "$dst/"
