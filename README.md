# Daniel DOOM

A Doom source port that picks up where id Software's **press release pre-beta**
(`NEWDOOM.EXE`, 4 October 1993) left off. It plays the beta's levels with the
beta's own rules, alongside *The Ultimate Doom*, *Doom II* and modern WADs.

Daniel DOOM is built on [Chocolate Doom](https://github.com/chocolate-doom/chocolate-doom)
3.1.1, which is id Software's GPL Doom source made to behave exactly like the
DOS executables. That exactness is what keeps original demos in sync.

## Goals

- **Press release beta as a first-class game.** `DOOMPRES.WAD` is detected and
  runs under beta rules (weapons, items, status bar, renderer quirks). Those
  rules are checked against a static recompilation of the real `NEWDOOM.EXE`.
- **Sound for the beta.** The beta shipped silent. Sounds and music come from a
  release IWAD you own (Freedoom as a fallback).
- **Bug fixes without broken demos.** Compatibility levels: beta, Doom 1.9
  (all variants) and a "fixed" level. Demos always play under the rules they
  were recorded with.
- **Smooth play above 35 fps.** Rendering is interpolated, so the 35 Hz game
  simulation and demo playback are unaffected.
- Widescreen and high-resolution rendering, WASD defaults with full rebinding,
  XInput/game controllers through SDL.
- Raised limits and performance work, then mod support in stages (PWADs,
  DeHackEd, UMAPINFO, ...).
- **Old 1994 mods.** Binary DeHackEd patches (written before DeHackEd 2.3,
  e.g. the Simpsons mod's SIMPSONS.DEH) are read: things, frames, sounds,
  sprite names, ammo, weapons and the text they rewrote in place. Empty
  stub sprites and 0-byte sounds in such mods fall back to the IWAD's.

## Game data

No id Software data is included or will be committed. You need your own:

| Game | Files |
|---|---|
| Press release beta | `DOOMPRES.WAD` (+ `TEXTURE2.LMP`). If you only have id's original `DEMO.1`/`DEMO.2`, join and unpack them first. |
| The Ultimate Doom / Doom | `DOOM.WAD` |
| Doom II | `DOOM2.WAD` |

## Console

Press `` ` `` (the key left of 1; rebindable as `key_console`), pick
**Options > Console** (works from a controller; B closes it), or tap **CON**
on the touch controls. The game pauses while it is open. Tab completes,
Up/Down recall earlier lines, PgUp/PgDn scroll. `HELP` lists everything:

| Command | Does |
|---|---|
| `map E1M3` / `map 7` / `map 2 3` | go to a level |
| `next`, `prev`, `restart` | next, previous or the same level |
| `skill [1-5]` | show or change the skill |
| `freeze` | stop every monster and projectile (you still move) |
| `resurrect`, `die` | come back to life where you fell; die |
| `god`, `noclip`, `give all`/`health`/`ammo`/..., `kill` | cheats |
| `spawn imp` / `spawn spectre` / `spawn 3001` | put a monster or thing in front of you |
| `pos`, `tp X Y [ANGLE]`, `fps` | where you are; go somewhere; FPS counter |
| `pad` | the gamepad as SDL sees it, what each button is bound to, and whether DualSense trigger effects get through |
| `fov [DEGREES]` | field of view, 60 to 130 (Doom's own is 90); also in Crispness, page 1 |
| `daniel-doom.exe` with no arguments (Windows; also `-launcher`, and Options > Change Game) | pick game, version, level, skill, renderer, monster options and mods (with load order); keyboard, mouse or Xbox controller. **Engine** runs the choice in Daniel DOOM or in the UZDoom that comes with it; the **...** buttons add a disc, an alpha or another GZDoom / UZDoom, take an entry off the list and bring it back; ticking a mod with DECORATE or ZScript (Brutal Doom, MyHouse) switches to it by itself, with the keys, controller, mouse, sound and HDR settings carried over |
| Options > Crispness, page 6 | hardware look, each part on its own: colors (true / palette), texture filter, anisotropic filter, light falloff, look up/down (true 3D / sheared), sky (dome / tiled), sprites in floors |
| `-nolauncher` | start without the launcher |
| `-viewtest FILE` | for each `X Y ANGLE [PITCH]` line, stand there and save `VT0000.png`..., then quit (renderer comparisons) |
| `-noglsectorflats` | hardware renderer: build floors per subsector (the old way) instead of whole-sector outlines |
| `-glstats` / `-noglcull` | hardware renderer: print what is drawn each 2 s / turn visibility culling off (to compare) |
| `set NAME VALUE`, `cvarlist [part]`, or just `NAME [VALUE]` | any config setting |

Cheats and level changes are off in net games and demos, so demos stay in sync.

## Building

Linux:

    cmake -B build && cmake --build build --target daniel-doom

Windows (cross-compiled with mingw-w64 from Linux):

    ./build-windows.sh        # -> build-win/src/daniel-doom.exe + SDL2 DLLs

Windows on ARM64 (e.g. Surface Pro X / Snapdragon), with llvm-mingw:

    export LLVM_MINGW=/path/to/llvm-mingw-<version>-ucrt-ubuntu-x86_64
    win-deps-arm64/setup.sh   # SDL2, SDL2_mixer, FluidSynth for aarch64
    ./build-windows-arm64.sh  # -> build-winarm/src/daniel-doom.exe

The UZDoom for mods is built from its own source, with the small patch in
`tools/uzdoom`:

    LLVM_MINGW=/path/to/llvm-mingw tools/uzdoom/build.sh x86_64   # or aarch64

## Testing

`tests/demo-regress.sh` plays every built-in demo of the IWADs in `$IWAD_DIR`
with `-tichash`. That option hashes the whole simulation state every tic. The
script compares the result with the golden hashes in `tests/demos/golden`,
which were recorded from the unmodified engine. A change that alters demo
playback fails at the exact tic where it diverges.

    IWAD_DIR=~/iwads tests/demo-regress.sh

## Licence

GNU General Public License, version 2 (see `COPYING.md`). Doom source code ©
id Software; Chocolate Doom © its contributors (see `AUTHORS`).
