package io.github.mininxd.mclarecomp;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

public final class StorageAccessActivity extends Activity {
    private static final String TAG = "MCLA";
    private static final int STORAGE_REQUEST = 0x426C;
    private static final String[] REQUIRED_FILES = {
        "default.xex",
        "xarchive_audio.rpf",
        "xarchive_audlo.rpf",
        "xarchive_cache.rpf",
        "xarchive_music.rpf"
    };

    private final Handler handler = new Handler(Looper.getMainLooper());
    private GameImporter importer;
    private TextView statusView;
    private TextView countdownView;
    private Button playButton;
    private Button importButton;
    private boolean importing = false;
    private boolean launched = false;
    private boolean storageAsked = false;
    private boolean autoLaunchCancelled = false;
    private Runnable autoLaunchRunnable;

    @Override protected void onCreate(Bundle state) {
        installCrashHandler();
        super.onCreate(state);
        importer = new GameImporter(this);
        buildLauncherUi();
        refreshState(true);
    }

    @Override protected void onResume() {
        super.onResume();
        if (!importing && !launched) {
            refreshState(false);
        }
    }

    @Override protected void onDestroy() {
        cancelAutoLaunch();
        super.onDestroy();
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == STORAGE_REQUEST) {
            refreshState(false);
        }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == GameImporter.REQUEST) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                Uri uri = data.getData();
                importing = true;
                cancelAutoLaunch();
                updateButtons();
                importer.extract(uri, getGameDir(), ok -> {
                    importing = false;
                    refreshState(false);
                    if (ok && isGameReady(getGameDir())) {
                        launchGame();
                    }
                });
            } else {
                importing = false;
                refreshState(false);
            }
        }
    }

    private boolean hasStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private File getGameDir() {
        return new File(Environment.getExternalStorageDirectory(), "mcla");
    }

    private static boolean isGameReady(File dir) {
        if (dir == null || !dir.isDirectory()) return false;
        for (String name : REQUIRED_FILES) {
            File f = new File(dir, name);
            if (!f.isFile() || f.length() <= 0) return false;
        }
        return true;
    }

    private void requestStoragePermission() {
        storageAsked = true;
        if (Build.VERSION.SDK_INT >= 30) {
            Toast.makeText(this, "Allow MCLA to access /sdcard/mcla, then return here", Toast.LENGTH_LONG).show();
            try {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            } catch (Exception error) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] {
                Manifest.permission.READ_EXTERNAL_STORAGE,
                Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, STORAGE_REQUEST);
        }
    }

    private void refreshState(boolean firstOpen) {
        if (launched) return;
        if (!hasStorageAccess()) {
            statusView.setText("Storage permission required to access /sdcard/mcla");
            countdownView.setText("Tap PLAY or Grant Permission to allow access");
            updateButtons();
            if (firstOpen && !storageAsked) {
                requestStoragePermission();
            }
            return;
        }

        File gameDir = getGameDir();
        if (!gameDir.exists()) {
            gameDir.mkdirs();
        }

        if (isGameReady(gameDir)) {
            statusView.setText("Game data ready in /sdcard/mcla\n"
                    + "Logs: app_logs.txt • object_logs.txt • driver_log.txt • crash_log.txt");
            updateButtons();
            if (!autoLaunchCancelled && !importing) {
                scheduleAutoLaunch();
            }
            return;
        }

        // Game files missing: check if an .iso / .xiso is already inside /sdcard/mcla
        cancelAutoLaunch();
        File[] isos = gameDir.listFiles((d, name) -> GameImporter.isDiscImageName(name));
        if (isos != null && isos.length > 0 && !importing && firstOpen) {
            File iso = isos[0];
            for (File f : isos) {
                String lower = f.getName().toLowerCase(Locale.US);
                if (lower.contains("midnight") || lower.contains("mcla")) {
                    iso = f;
                    break;
                }
            }
            final File chosen = iso;
            statusView.setText("Disc image detected in /sdcard/mcla:\n" + chosen.getName());
            countdownView.setText("Tap IMPORT .ISO or extract the detected image");
            updateButtons();
            new AlertDialog.Builder(this)
                    .setTitle("Extract Midnight Club: LA ISO?")
                    .setMessage("Found " + chosen.getName() + " inside /sdcard/mcla.\n\nExtract all game files into /sdcard/mcla now?")
                    .setPositiveButton("Extract Now", (d, w) -> startFileExtraction(chosen, gameDir))
                    .setNeutralButton("Pick Another .ISO", (d, w) -> startIsoPicker())
                    .setNegativeButton("Later", null)
                    .show();
            return;
        }

        StringBuilder missing = new StringBuilder();
        for (String req : REQUIRED_FILES) {
            if (!new File(gameDir, req).isFile()) {
                if (missing.length() > 0) missing.append(", ");
                missing.append(req);
            }
        }
        statusView.setText("Missing game files in /sdcard/mcla:\n" + missing);
        countdownView.setText("Tap IMPORT .ISO to select a Midnight Club: LA .iso / .xiso file and install it into /sdcard/mcla");
        updateButtons();
    }

    private void startFileExtraction(File isoFile, File targetDir) {
        importing = true;
        cancelAutoLaunch();
        updateButtons();
        importer.extract(isoFile, targetDir, ok -> {
            importing = false;
            refreshState(false);
            if (ok && isGameReady(targetDir)) {
                launchGame();
            }
        });
    }

    private void startIsoPicker() {
        autoLaunchCancelled = true;
        cancelAutoLaunch();
        if (!hasStorageAccess()) {
            requestStoragePermission();
            return;
        }
        File gameDir = getGameDir();
        if (!gameDir.exists()) gameDir.mkdirs();
        if (importer.pick()) {
            importing = true;
            countdownView.setText("Waiting for .iso selection...");
            updateButtons();
        }
    }

    private void scheduleAutoLaunch() {
        cancelAutoLaunch();
        countdownView.setText("Starting game automatically... (tap IMPORT .ISO to install a disc image instead)");
        autoLaunchRunnable = () -> {
            if (!importing && !autoLaunchCancelled && !launched && isGameReady(getGameDir())) {
                launchGame();
            }
        };
        handler.postDelayed(autoLaunchRunnable, 1800L);
    }

    private void cancelAutoLaunch() {
        if (autoLaunchRunnable != null) {
            handler.removeCallbacks(autoLaunchRunnable);
            autoLaunchRunnable = null;
        }
    }

    private void launchGame() {
        if (launched || isFinishing()) return;
        if (!hasStorageAccess()) {
            requestStoragePermission();
            return;
        }
        if (!isGameReady(getGameDir())) {
            Toast.makeText(this, "Import a Midnight Club: LA .iso first", Toast.LENGTH_SHORT).show();
            return;
        }
        launched = true;
        cancelAutoLaunch();
        startActivity(new Intent(this, MclaActivity.class));
        finish();
    }

    private void updateButtons() {
        boolean hasPerm = hasStorageAccess();
        boolean ready = hasPerm && isGameReady(getGameDir());
        if (playButton != null) {
            playButton.setEnabled(!importing && (!hasPerm || ready));
            playButton.setText(!hasPerm ? "GRANT STORAGE PERMISSION" : (ready ? "PLAY MCLA" : "WAITING FOR GAME FILES"));
            playButton.setAlpha(playButton.isEnabled() ? 1.0f : 0.45f);
        }
        if (importButton != null) {
            importButton.setEnabled(!importing);
            importButton.setAlpha(!importing ? 1.0f : 0.45f);
        }
    }

    private void buildLauncherUi() {
        float d = getResources().getDisplayMetrics().density;
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.rgb(12, 14, 18));

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        GradientDrawable cardBg = new GradientDrawable();
        cardBg.setColor(Color.rgb(20, 24, 32));
        cardBg.setCornerRadius(16 * d);
        cardBg.setStroke(Math.round(1.5f * d), Color.rgb(55, 65, 85));
        card.setBackground(cardBg);
        int pad = Math.round(28 * d);
        card.setPadding(pad, Math.round(22 * d), pad, Math.round(22 * d));

        TextView title = new TextView(this);
        title.setText("MIDNIGHT CLUB: LOS ANGELES");
        title.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22f);
        title.setGravity(Gravity.CENTER);
        card.addView(title);

        TextView sub = new TextView(this);
        sub.setText("ReXGlue Xbox 360 Recompiled • Android ARM64");
        sub.setTextColor(Color.rgb(155, 170, 195));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        sub.setGravity(Gravity.CENTER);
        sub.setPadding(0, Math.round(4 * d), 0, Math.round(14 * d));
        card.addView(sub);

        statusView = new TextView(this);
        statusView.setTextColor(Color.rgb(220, 228, 242));
        statusView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        statusView.setGravity(Gravity.CENTER);
        card.addView(statusView);

        countdownView = new TextView(this);
        countdownView.setTextColor(Color.rgb(130, 185, 255));
        countdownView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        countdownView.setGravity(Gravity.CENTER);
        countdownView.setPadding(0, Math.round(8 * d), 0, Math.round(18 * d));
        card.addView(countdownView);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER);

        playButton = new Button(this);
        playButton.setText("PLAY MCLA");
        playButton.setTextColor(Color.WHITE);
        playButton.setTypeface(null, Typeface.BOLD);
        GradientDrawable playBg = new GradientDrawable();
        playBg.setColor(Color.rgb(34, 120, 235));
        playBg.setCornerRadius(10 * d);
        playButton.setBackground(playBg);
        playButton.setPadding(Math.round(22 * d), Math.round(10 * d), Math.round(22 * d), Math.round(10 * d));
        playButton.setOnClickListener(v -> {
            if (!hasStorageAccess()) {
                requestStoragePermission();
            } else {
                launchGame();
            }
        });

        importButton = new Button(this);
        importButton.setText("IMPORT .ISO");
        importButton.setTextColor(Color.WHITE);
        importButton.setTypeface(null, Typeface.BOLD);
        GradientDrawable importBg = new GradientDrawable();
        importBg.setColor(Color.rgb(48, 56, 72));
        importBg.setCornerRadius(10 * d);
        importBg.setStroke(Math.round(1 * d), Color.rgb(95, 110, 140));
        importButton.setBackground(importBg);
        importButton.setPadding(Math.round(20 * d), Math.round(10 * d), Math.round(20 * d), Math.round(10 * d));
        importButton.setOnClickListener(v -> startIsoPicker());

        LinearLayout.LayoutParams lp1 = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp1.rightMargin = Math.round(14 * d);
        row.addView(playButton, lp1);
        row.addView(importButton);
        card.addView(row);

        FrameLayout.LayoutParams cardLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        cardLp.leftMargin = Math.round(24 * d);
        cardLp.rightMargin = Math.round(24 * d);
        root.addView(card, cardLp);
        setContentView(root);
    }

    private void installCrashHandler() {
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            StringWriter sw = new StringWriter();
            throwable.printStackTrace(new PrintWriter(sw));
            String ts = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss z", Locale.US).format(new Date());
            String block = "=== MCLA PRE-LAUNCH CRASH ===\nTime: " + ts + "\nThread: " + thread.getName()
                    + "\nDevice: " + Build.MANUFACTURER + " " + Build.MODEL
                    + " (API " + Build.VERSION.SDK_INT + ")\n" + sw + "\n";
            Log.e(TAG, block);
            File[] targets = new File[] {
                new File("/storage/emulated/0/mcla/crash_log.txt"),
                new File(getFilesDir(), "crash_log.txt")
            };
            for (File out : targets) {
                try {
                    File p = out.getParentFile();
                    if (p != null && !p.exists()) p.mkdirs();
                    try (FileWriter fw = new FileWriter(out, true)) {
                        fw.write(block);
                    }
                    break;
                } catch (Throwable ignored) {
                }
            }
            if (previous != null) {
                previous.uncaughtException(thread, throwable);
            }
        });
    }
}
