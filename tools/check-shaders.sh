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
for SRC in src/doom/r_gl.c src/i_glvideo.c; do
    gcc -E -P $CFLAGS -Isrc -Isrc/doom -Ibuild "$SRC" > "$T/pre.i"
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
            echo "    w(\"$T/$N.$E\", $N);"
        done
        echo '    return 0; }'
    } > "$T/x.c"
    gcc -o "$T/x" "$T/x.c"
    "$T/x"
done
FAIL=0
for F in "$T"/*.vert "$T"/*.frag; do
    if ! glslangValidator "$F" > "$T/out" 2>&1; then
        echo "check-shaders: $(basename "$F") failed:"; grep -i error "$T/out"; FAIL=1
    fi
done
[ $FAIL = 0 ] && echo "check-shaders: all shaders compile"
exit $FAIL
