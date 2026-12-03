#!/bin/sh
# Demo regression test.  Plays every built-in demo of each IWAD found in
# $IWAD_DIR with -tichash and compares the per-tic state hashes with the
# golden files in tests/demos/golden (recorded from the unmodified engine).
#   IWAD_DIR=/path/to/iwads tests/demo-regress.sh [binary] [--record]
# IWADs are never committed; only the hash files are.
cd "$(dirname "$0")/.."
BIN=${1:-build/src/daniel-doom}
REC=$2
G=tests/demos/golden
OUT=$(mktemp -d)
fail=0; ran=0
run() {   # iwad demo
    name=$(echo "$1" | tr 'A-Z' 'a-z' | sed 's/\.wad$//')-$2
    SDL_AUDIODRIVER=dummy timeout 300 xvfb-run -a "$BIN" -iwad "$IWAD_DIR/$1" -nosound -nodraw -nogui \
        -timedemo "$2" -tichash "$OUT/$name.txt" > "$OUT/$name.log" 2>&1
    ran=$((ran + 1))
    if [ "$REC" = --record ]; then cp "$OUT/$name.txt" "$G/$name.txt"; echo "recorded $name ($(wc -l < "$G/$name.txt") tics)"; return; fi
    if [ ! -f "$G/$name.txt" ]; then echo "SKIP $name (no golden file)"; return; fi
    if cmp -s "$OUT/$name.txt" "$G/$name.txt"; then echo "ok   $name ($(wc -l < "$G/$name.txt") tics)"
    else
        fail=1
        echo "FAIL $name: first difference at"
        diff "$G/$name.txt" "$OUT/$name.txt" | head -3
    fi
}
for d in DEMO1 DEMO2 DEMO3 DEMO4; do [ -f "$IWAD_DIR/DOOM.WAD" ] && run DOOM.WAD $d; done
for d in DEMO1 DEMO2 DEMO3; do [ -f "$IWAD_DIR/DOOM2.WAD" ] && run DOOM2.WAD $d; done
rm -rf "$OUT"
[ $ran -gt 0 ] || { echo "no IWADs found in IWAD_DIR=$IWAD_DIR"; exit 2; }
exit $fail
