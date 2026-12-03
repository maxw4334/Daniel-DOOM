/* Minimal SDL2main for mingw-w64: GUI-subsystem entry that forwards UTF-8 argv to SDL_main. */
#include <windows.h>
#include <shellapi.h>
#include <stdlib.h>
#include "SDL.h"
#ifdef main
#undef main
#endif
static int run(void) {
    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **argv = calloc((size_t)argc + 1, sizeof *argv);
    for (int i = 0; i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = malloc((size_t)n);
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL);
    }
    LocalFree(wargv);
    SDL_SetMainReady();
    return SDL_main(argc, argv);
}
int WINAPI WinMain(HINSTANCE a, HINSTANCE b, LPSTR c, int d) { (void)a; (void)b; (void)c; (void)d; return run(); }
