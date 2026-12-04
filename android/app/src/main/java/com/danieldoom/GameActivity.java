package com.danieldoom;

import org.libsdl.app.SDLActivity;

// The game itself: SDL's activity, loading libmain.so with the arguments
// the launcher chose.
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "SDL2_mixer", "main" };
    }

    @Override
    protected String[] getArguments() {
        String[] args = getIntent().getStringArrayExtra("args");
        return args != null ? args : new String[0];
    }
}
