package com.danieldoom;

import android.content.Context;
import android.content.Intent;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

// The game itself: SDL's activity, loading the game's library (libmain.so
// for Doom, libmain_heretic.so and so on) with the arguments the launcher
// chose.
public class GameActivity extends SDLActivity {
    private WifiManager.MulticastLock broadcasts;
    private WifiManager.WifiLock wifi;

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

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        for (String a : getArguments()) {
            if (a.equals("-server") || a.equals("-privateserver")
                    || a.equals("-autojoin") || a.equals("-connect")) {
                lockWifi();
                break;
            }
        }
    }

    @Override
    protected void onDestroy() {
        if (broadcasts != null && broadcasts.isHeld()) {
            broadcasts.release();
        }
        if (wifi != null && wifi.isHeld()) {
            wifi.release();
        }
        super.onDestroy();
    }

    // A LAN game: hear the others looking for a host (phones drop
    // broadcasts to save power), and keep Wi-Fi from napping between
    // packets, which would make the game stutter.
    @SuppressWarnings("deprecation")
    private void lockWifi() {
        try {
            WifiManager w = (WifiManager) getApplicationContext()
                    .getSystemService(Context.WIFI_SERVICE);
            if (w == null) {
                return;
            }
            broadcasts = w.createMulticastLock("daniel-doom");
            broadcasts.setReferenceCounted(false);
            broadcasts.acquire();
            wifi = w.createWifiLock(Build.VERSION.SDK_INT >= 29
                    ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                    : WifiManager.WIFI_MODE_FULL_HIGH_PERF, "daniel-doom");
            wifi.setReferenceCounted(false);
            wifi.acquire();
        } catch (RuntimeException e) {
            Log.w("DanielDOOM", "no Wi-Fi locks", e);
        }
    }

    // Called by the game (d_launch.c) as it quits, to start again with
    // these arguments: hosting or joining a LAN game is set up at start.
    // This process ends right after, so another one has to do it.
    public void relaunch(final String[] args) {
        final CountDownLatch done = new CountDownLatch(1);
        runOnUiThread(() -> {
            Intent i = new Intent(this, RelaunchActivity.class);
            i.putExtra("args", args);
            i.putExtra("lib", game());
            startActivity(i);
            finish();
            done.countDown();
        });
        try {
            done.await(3, TimeUnit.SECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }
}
