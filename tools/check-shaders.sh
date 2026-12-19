#!/bin/sh
# Compile every GLSL shader in the hardware renderer with glslang, as
# strict GLSL 3.30 core. Some drivers (Mesa) accept code that others
# (NVIDIA) reject, such as a reserved word used as a name.
set -e
cd "$(dirname "$0")/.."
command -v glslangValidator >/dev/null || { echo "check-shaders: no glslangValidator, skipped"; exit 0; }
T=$(mktemp -d)
trap 'rm -rf "${T:?}"' EXIT
CFLAGS=$(sdl2-config --cflags)
# each renderer copy with its game's headers; shaders land in their own folder
K=0
for PAIR in src/doom/r_gl.c:doom src/heretic/r_gl.c:heretic src/hexen/r_gl.c:hexen \
            src/i_glvideo.c:doom; do
    SRC=${PAIR%%:*}; GAME=${PAIR##*:}
    K=$((K + 1)); mkdir -p "$T/$K"
    gcc -E -P $CFLAGS -Isrc -Isrc/$GAME -Ibuild "$SRC" > "$T/pre.i"
    NAMES=$(sed -n 's/^static const char \([a-z_]*_[vf]s\)\[\] =.*/\1/p' "$T/pre.i")
    {
        echo '#include <stdio.h>'
        for N in $NAMES; do
            awk -v n="$N" '$0 ~ "static const char "n"\\[\\] =" {p=1} p {print} p && /;[ \t]*$/ {p=0}' "$T/pre.i"
        done
        printf '%s\n' 'static void w(const char *n, const char *s) { FILE *f = fopen(n, "w"); fputs("#version 330 core\n", f); fputs(s, f); fclose(f); }'
        echo 'int main(void) {'
        for N in $NAMES; do
            case $N in *_vs) E=vert ;; *) E=frag ;; esac
            echo "    w(\"$T/$K/$N.$E\", $N);"
        done
        echo '    return 0; }'
    } > "$T/x.c"
    gcc -o "$T/x" "$T/x.c"
    "$T/x"
done
FAIL=0
for F in "$T"/*/*.vert "$T"/*/*.frag; do
    if ! glslangValidator "$F" > "$T/out" 2>&1; then
        echo "check-shaders: $F failed:"; grep -i error "$T/out"; FAIL=1
    fi
done
# the Vulkan backend's SPIR-V must match the GLSL
if command -v python3 >/dev/null && command -v spirv-dis >/dev/null; then
    python3 tools/gen-vkgl-shaders.py --check || FAIL=1
fi
[ $FAIL = 0 ] && echo "check-shaders: all $(ls "$T"/*/*.vert "$T"/*/*.frag | wc -l) shaders compile"
exit $FAIL
