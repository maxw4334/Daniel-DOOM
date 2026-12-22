package com.danieldoom;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;

import java.util.List;

// A black screen between two runs of the game: waits for the first one's
// process to end (the engine cannot start twice in one), then starts the
// next.  In the launcher's process.
public class RelaunchActivity extends Activity {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private int tries;
    private boolean started;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null || getIntent().getStringArrayExtra("args") == null) {
            finish();       // brought back from history: nothing to start
            return;
        }
        handler.postDelayed(this::check, 100);
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    private void check() {
        int pid = gameProcess();
        if (pid != 0 && ++tries < 60) {
            if (tries == 40) {
                Process.killProcess(pid);   // four seconds: it hangs
            }
            handler.postDelayed(this::check, 100);
            return;
        }
        if (started) {
            return;
        }
        started = true;
        Intent i = new Intent(this, GameActivity.class);
        i.putExtra("args", getIntent().getStringArrayExtra("args"));
        i.putExtra("lib", getIntent().getStringExtra("lib"));
        startActivity(i);
        finish();
    }

    private int gameProcess() {
        ActivityManager am = (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
        List<ActivityManager.RunningAppProcessInfo> all = am.getRunningAppProcesses();
        if (all != null) {
            for (ActivityManager.RunningAppProcessInfo p : all) {
                if (p.processName.equals(getPackageName() + ":game")) {
                    return p.pid;
                }
            }
        }
        return 0;
    }
}
