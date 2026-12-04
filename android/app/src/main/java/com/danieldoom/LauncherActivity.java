package com.danieldoom;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.res.AssetManager;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

// Daniel DOOM's first screen: the games found among the player's WADs,
// mods to load with them, and a way to bring WADs in. Everything lives in
// the app's folder on shared storage (Android/data/com.danieldoom/files),
// which a computer can also reach over USB.
public class LauncherActivity extends Activity {
    private static final int PICK_FILES = 1;

    // File name, label, kind.
    private static final String[][] IWADS = {
        {"doompres.wad", "Press Release Beta (1993)", "beta"},
        {"doom.wad", "Doom / Ultimate Doom", ""},
        {"doom2.wad", "Doom II", ""},
        {"doom1.wad", "Doom (shareware)", ""},
        {"tnt.wad", "TNT: Evilution", ""},
        {"plutonia.wad", "The Plutonia Experiment", ""},
        {"freedoom1.wad", "Freedoom: Phase 1", ""},
        {"freedoom2.wad", "Freedoom: Phase 2", ""},
    };
    // Any of these gives the press beta its sounds and music.
    private static final String[] RELEASE_WADS = {
        "doom.wad", "doom2.wad", "freedoom1.wad", "freedoom2.wad",
        "doomu.wad", "tnt.wad", "plutonia.wad",
    };

    private File dir;
    private LinearLayout games, mods, files;
    private TextView status;
    private final List<CheckBox> modBoxes = new ArrayList<>();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        dir = getExternalFilesDir(null);
        if (dir == null) {
            dir = getFilesDir();
        }
        dir.mkdirs();
        setContentView(buildUi());
        status.setText("Getting ready…");
        new Thread(() -> {
            copyBundledFiles();
            runOnUiThread(() -> {
                status.setText("");
                refresh();
            });
        }).start();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (games != null) {
            refresh();
        }
    }

    // --- Layout -----------------------------------------------------------

    private int dp(float v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v,
                getResources().getDisplayMetrics());
    }

    private TextView text(String s, float size, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        t.setPadding(0, dp(4), 0, dp(4));
        return t;
    }

    private TextView heading(String s) {
        TextView t = text(s, 18, Color.rgb(230, 60, 40));
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setPadding(0, dp(18), 0, dp(6));
        return t;
    }

    private Button button(String s) {
        Button b = new Button(this);
        b.setText(s);
        b.setAllCaps(false);
        b.setTextSize(17);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(4);
        b.setLayoutParams(lp);
        return b;
    }

    private View buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(24), dp(20), dp(24), dp(32));

        TextView title = text("DANIEL DOOM", 30, Color.rgb(200, 40, 30));
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        root.addView(text("Your WAD files go in this app's folder: import them "
                + "below, or copy them over USB to\nAndroid/data/" + getPackageName()
                + "/files", 14, Color.LTGRAY));

        Button add = button("Import WAD files…");
        add.setOnClickListener(v -> pickFiles());
        root.addView(add);

        status = text("", 14, Color.YELLOW);
        root.addView(status);

        root.addView(heading("Play"));
        games = new LinearLayout(this);
        games.setOrientation(LinearLayout.VERTICAL);
        root.addView(games);

        root.addView(heading("Load mods with it"));
        mods = new LinearLayout(this);
        mods.setOrientation(LinearLayout.VERTICAL);
        root.addView(mods);

        root.addView(heading("Your files"));
        files = new LinearLayout(this);
        files.setOrientation(LinearLayout.VERTICAL);
        root.addView(files);

        root.addView(text("\nTouch: left thumb moves, drag on the right to turn "
                + "and look (FIRE turns too). The back button opens the menu. "
                + "A controller works as soon as it is connected; the touch "
                + "buttons hide while it is in use.", 13, Color.GRAY));

        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.addView(root);
        return scroll;
    }

    // --- Files ------------------------------------------------------------

    private File[] listFiles() {
        File[] all = dir.listFiles();
        if (all == null) {
            return new File[0];
        }
        List<File> out = new ArrayList<>();
        for (File f : all) {
            if (f.isFile()) {
                out.add(f);
            }
        }
        File[] arr = out.toArray(new File[0]);
        Arrays.sort(arr, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        return arr;
    }

    private File find(String name) {
        for (File f : listFiles()) {
            if (f.getName().equalsIgnoreCase(name)) {
                return f;
            }
        }
        return null;
    }

    private static boolean isIwad(String name) {
        for (String[] i : IWADS) {
            if (i[0].equalsIgnoreCase(name)) {
                return true;
            }
        }
        return false;
    }

    private static String lower(String s) {
        return s.toLowerCase(Locale.ROOT);
    }

    private static boolean isMod(String name) {
        String n = lower(name);
        return !isIwad(n) && !n.equals("doom12.deh")
                && (n.endsWith(".wad") || n.endsWith(".deh") || n.endsWith(".bex"));
    }

    private static String size(long bytes) {
        return bytes > 1048576 ? String.format(Locale.ROOT, "%.1f MB", bytes / 1048576.0)
                               : ((bytes + 1023) / 1024) + " KB";
    }

    private void refresh() {
        games.removeAllViews();
        mods.removeAllViews();
        files.removeAllViews();
        modBoxes.clear();

        File release = null;
        for (String r : RELEASE_WADS) {
            if ((release = find(r)) != null) {
                break;
            }
        }

        for (String[] i : IWADS) {
            final File f = find(i[0]);
            if (f == null) {
                continue;
            }
            Button b = button(i[1]);
            final boolean beta = i[2].equals("beta");
            final File rel = release;
            if (beta && release == null) {
                b.setEnabled(false);
                b.setText(i[1] + "\n(also needs DOOM.WAD, DOOM2.WAD or Freedoom)");
            }
            b.setOnClickListener(v -> start(f, beta ? rel : null));
            games.addView(b);
        }
        if (games.getChildCount() == 0) {
            games.addView(text("Add an IWAD (DOOM.WAD, DOOM2.WAD, TNT.WAD, "
                    + "PLUTONIA.WAD…) to play.", 15, Color.WHITE));
        }

        for (File f : listFiles()) {
            if (!isMod(f.getName())) {
                continue;
            }
            CheckBox c = new CheckBox(this);
            c.setText(f.getName());
            c.setTextColor(Color.WHITE);
            c.setTag(f);
            modBoxes.add(c);
            mods.addView(c);
        }
        if (modBoxes.isEmpty()) {
            mods.addView(text("None. Extra .wad and .deh files show up here.",
                    14, Color.GRAY));
        }

        for (final File f : listFiles()) {
            String n = lower(f.getName());
            if (!n.endsWith(".wad") && !n.endsWith(".deh") && !n.endsWith(".bex")
                    || n.equals("doom12.deh")) {
                continue;
            }
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            TextView t = text(f.getName() + "  (" + size(f.length()) + ")", 15, Color.WHITE);
            row.addView(t, new LinearLayout.LayoutParams(0,
                    ViewGroup.LayoutParams.WRAP_CONTENT, 1));
            Button del = new Button(this);
            del.setText("Remove");
            del.setAllCaps(false);
            del.setOnClickListener(v -> new AlertDialog.Builder(this)
                    .setMessage("Remove " + f.getName() + " from the app?")
                    .setPositiveButton("Remove", (d, w) -> {
                        f.delete();
                        refresh();
                    })
                    .setNegativeButton("Keep", null)
                    .show());
            row.addView(del);
            files.addView(row);
        }
        if (files.getChildCount() == 0) {
            files.addView(text("None yet.", 14, Color.GRAY));
        }
    }

    // --- Starting the game ------------------------------------------------

    private void start(File iwad, File betaSource) {
        List<String> args = new ArrayList<>();
        args.add("-iwad");
        args.add(iwad.getAbsolutePath());
        if (betaSource != null) {
            args.add("-betasounds");
            args.add(betaSource.getAbsolutePath());
        }
        List<String> wads = new ArrayList<>(), dehs = new ArrayList<>();
        for (CheckBox c : modBoxes) {
            if (!c.isChecked()) {
                continue;
            }
            File f = (File) c.getTag();
            (lower(f.getName()).endsWith(".wad") ? wads : dehs).add(f.getAbsolutePath());
        }
        if (!wads.isEmpty()) {
            args.add("-file");
            args.addAll(wads);
        }
        if (!dehs.isEmpty()) {
            args.add("-deh");
            args.addAll(dehs);
        }
        Intent i = new Intent(this, GameActivity.class);
        i.putExtra("args", args.toArray(new String[0]));
        startActivity(i);
    }

    // --- Importing --------------------------------------------------------

    private void pickFiles() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        startActivityForResult(i, PICK_FILES);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_FILES || result != RESULT_OK || data == null) {
            return;
        }
        final List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) {
            for (int i = 0; i < data.getClipData().getItemCount(); i++) {
                uris.add(data.getClipData().getItemAt(i).getUri());
            }
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        new Thread(() -> {
            int done = 0;
            StringBuilder failed = new StringBuilder();
            for (Uri u : uris) {
                String name = displayName(u);
                final String shown = name;
                runOnUiThread(() -> status.setText("Importing " + shown + "…"));
                try (InputStream in = getContentResolver().openInputStream(u)) {
                    copy(in, new File(dir, name));
                    done++;
                } catch (IOException | RuntimeException e) {
                    failed.append(name).append(' ');
                }
            }
            final String msg = failed.length() > 0
                    ? "Could not import: " + failed
                    : "Imported " + done + " file" + (done == 1 ? "" : "s") + ".";
            runOnUiThread(() -> {
                status.setText(msg);
                refresh();
            });
        }).start();
    }

    private String displayName(Uri u) {
        String name = null;
        try (Cursor c = getContentResolver().query(u,
                new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                name = c.getString(0);
            }
        } catch (RuntimeException e) {
            // fall through
        }
        if (name == null) {
            name = u.getLastPathSegment();
        }
        // Keep it a plain file name in the app's folder.
        name = new File(name == null ? "imported.wad" : name).getName();
        return name.isEmpty() ? "imported.wad" : name;
    }

    private static void copy(InputStream in, File to) throws IOException {
        if (in == null) {
            throw new IOException("no data");
        }
        File tmp = new File(to.getPath() + ".part");
        try (OutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[1 << 16];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
        }
        if (!tmp.renameTo(to)) {
            to.delete();
            if (!tmp.renameTo(to)) {
                throw new IOException("rename failed");
            }
        }
    }

    // The SoundFont and the Doom 1.2 patch ship inside the app; the game
    // reads them as files, so they are copied out once (again if a new
    // version of the app brings a different size).
    private void copyBundledFiles() {
        AssetManager am = getAssets();
        String[][] items = {
            {"doom12.deh", "doom12.deh"},
            {"soundfonts/GeneralUser GS.sf2", "soundfonts/GeneralUser GS.sf2"},
            {"soundfonts/GeneralUser GS LICENSE.txt", "soundfonts/GeneralUser GS LICENSE.txt"},
            {"soundfonts/FluidSynth-LICENSE.txt", "soundfonts/FluidSynth-LICENSE.txt"},
        };
        for (String[] it : items) {
            File to = new File(dir, it[1]);
            to.getParentFile().mkdirs();
            try (InputStream in = am.open(it[0])) {
                long len = -1;
                try {
                    len = am.openFd(it[0]).getLength();
                } catch (IOException e) {
                    // compressed asset: no length known
                }
                if (to.exists() && (len < 0 || to.length() == len)) {
                    continue;
                }
                copy(in, to);
            } catch (IOException e) {
                // missing from this build: the game copes without it
            }
        }
    }
}
