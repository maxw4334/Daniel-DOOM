package com.danieldoom;

import org.libsdl.app.SDLActivity;

// The game itself: SDL's activity, loading the game's library (libmain.so
// for Doom, libmain_heretic.so and so on) with the arguments the launcher
// chose.
public class GameActivity extends SDLActivity {
    private String game() {
        String lib = getIntent().getStringExtra("lib");
        return lib != null ? lib : "main";
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "SDL2_mixer", game() };
    }

    @Override
    protected String getMainSharedObject() {
        return getContext().getApplicationInfo().nativeLibraryDir + "/lib" + game() + ".so";
    }

    @Override
    protected String[] getArguments() {
        String[] args = getIntent().getStringArrayExtra("args");
        return args != null ? args : new String[0];
    }
}
