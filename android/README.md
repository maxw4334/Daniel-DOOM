# Daniel DOOM for Android

An arm64 APK built from the same engine as the desktop and web versions:
Doom (libmain.so), and Heretic, Hexen and Strife (libmain_heretic.so,
libmain_hexen.so, libmain_strife.so); the launcher starts the one that
goes with the chosen IWAD. With Vulkan (most phones since Android 7)
both renderers run as on the desktop: the hardware renderer, and the
software one presented through Vulkan, with HDR on phones that offer
it; the presenter draws the touch controls. Without Vulkan it falls
back to the software renderer on SDL's renderer. Multiplayer is the desktop's:
bots, split screen with controllers, and LAN games with PCs and phones.

## Building

Needs the Android SDK (platform 35, build-tools 35, NDK r29), CMake, Java
17+ and Gradle 8.9+.

    ANDROID_HOME=~/android-sdk ./build-native.sh   # SDL2, SDL2_mixer, FluidSynth, libmain.so
    gradle assembleRelease                         # app/build/outputs/apk/release/

`build-native.sh` fetches SDL2 and SDL2_mixer from libsdl.org (or copies
them from `$SOURCES_CACHE`), uses FluidSynth from `../win-deps`, and puts
the libraries, GeneralUser GS and `doom12.deh` where Gradle picks them up.

For an emulator: `ABI=x86_64 ./build-native.sh`, then `gradle assembleRelease
-Pabi=x86_64`. Without hardware virtualization the emulator still starts with
`ANDROID_I_WANT_MY_TCG=yes` and `-accel off` (Android 9 boots in minutes).

The APK is signed with `daniel-doom.keystore` when it is here (it is kept
out of the repository). Android only installs an update signed with the
same key as the installed app, so keep that file: with a new key the old
app has to be uninstalled first.

## On the phone

- WADs, mods, SoundFonts, settings, saves and `daniel-doom.log` live in
  `Android/data/com.danieldoom/files`. The launcher imports files with the
  system file picker; a computer reaches the folder over USB.
- Touch: floating stick on the left; drag on the right to turn and look
  (dragging from FIRE aims while firing); FIRE, USE, RUN (toggle), weapon
  arrows, MAP, MENU. Menus get a d-pad, OK, BACK, Y and N. Back opens the
  menu.
- Menus: tapping a row picks it.
- LAN games: hosting or joining starts the game again (`GameActivity.relaunch`
  and `RelaunchActivity`), as one process can run the engine only once.
- Controllers work through SDL's game controller support, rumble included;
  the touch buttons hide while one is in use and return at the next touch.

The same overlay runs on a desktop with `-touch` (a Windows tablet), and
`-touchmouse` lets the mouse stand in for a finger, for testing.
