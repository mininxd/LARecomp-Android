package io.github.mininxd.mclarecomp;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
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

    private GameImporter importer;
    private AlertDialog promptDialog;
    private boolean importing = false;
    private boolean launched = false;
    private boolean storageAsked = false;

    @Override protected void onCreate(Bundle state) {
        installCrashHandler();
        super.onCreate(state);
        importer = new GameImporter(this);
        checkAndProceed(true);
    }

    @Override protected void onResume() {
        super.onResume();
        if (!importing && !launched) {
            checkAndProceed(false);
        }
    }

    @Override protected void onDestroy() {
        dismissPrompt();
        super.onDestroy();
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == STORAGE_REQUEST) {
            checkAndProceed(false);
        }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == GameImporter.REQUEST) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                Uri uri = data.getData();
                importing = true;
                dismissPrompt();
                importer.extract(uri, getGameDir(), ok -> {
                    importing = false;
                    if (ok && isGameReady(getGameDir())) {
                        launchGame();
                    } else {
                        checkAndProceed(false);
                    }
                });
            } else {
                importing = false;
                checkAndProceed(false);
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

    private void checkAndProceed(boolean firstOpen) {
        if (launched || importing || isFinishing()) return;

        if (!hasStorageAccess()) {
            if (firstOpen && !storageAsked) {
                requestStoragePermission();
            } else if (promptDialog == null || !promptDialog.isShowing()) {
                promptDialog = new AlertDialog.Builder(this)
                        .setTitle("Storage Permission Required")
                        .setMessage("MCLA requires access to /sdcard/mcla to read or install game files.")
                        .setCancelable(false)
                        .setPositiveButton("Grant Access", (d, w) -> requestStoragePermission())
                        .setNegativeButton("Exit", (d, w) -> finish())
                        .show();
            }
            return;
        }

        File gameDir = getGameDir();
        if (!gameDir.exists()) {
            gameDir.mkdirs();
        }

        // Game files already installed -> launch directly without any prompt.
        if (isGameReady(gameDir)) {
            launchGame();
            return;
        }

        if (promptDialog != null && promptDialog.isShowing()) {
            return;
        }

        // Check if a .iso / .xiso is already inside /sdcard/mcla.
        File[] isos = gameDir.listFiles((d, name) -> GameImporter.isDiscImageName(name));
        if (isos != null && isos.length > 0) {
            File iso = isos[0];
            for (File f : isos) {
                String lower = f.getName().toLowerCase(Locale.US);
                if (lower.contains("midnight") || lower.contains("mcla")) {
                    iso = f;
                    break;
                }
            }
            final File chosen = iso;
            promptDialog = new AlertDialog.Builder(this)
                    .setTitle("Extract Game ISO")
                    .setMessage("Found " + chosen.getName() + " in /sdcard/mcla.\n\nInstall game files into /sdcard/mcla now?")
                    .setCancelable(false)
                    .setPositiveButton("Extract", (d, w) -> startFileExtraction(chosen, gameDir))
                    .setNeutralButton("Choose .ISO", (d, w) -> startIsoPicker())
                    .setNegativeButton("Exit", (d, w) -> finish())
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

        promptDialog = new AlertDialog.Builder(this)
                .setTitle("Import MCLA Game File")
                .setMessage("Missing game files in /sdcard/mcla:\n" + missing
                        + "\n\nSelect a Midnight Club: Los Angeles Xbox 360 disc image (.iso / .xiso) to extract and install into /sdcard/mcla.")
                .setCancelable(false)
                .setPositiveButton("Import .ISO", (d, w) -> startIsoPicker())
                .setNeutralButton("Re-check", (d, w) -> checkAndProceed(false))
                .setNegativeButton("Exit", (d, w) -> finish())
                .show();
    }

    private void startFileExtraction(File isoFile, File targetDir) {
        importing = true;
        dismissPrompt();
        importer.extract(isoFile, targetDir, ok -> {
            importing = false;
            if (ok && isGameReady(targetDir)) {
                launchGame();
            } else {
                checkAndProceed(false);
            }
        });
    }

    private void startIsoPicker() {
        dismissPrompt();
        if (importer.pick()) {
            importing = true;
        } else {
            checkAndProceed(false);
        }
    }

    private void dismissPrompt() {
        if (promptDialog != null) {
            try {
                if (promptDialog.isShowing()) {
                    promptDialog.dismiss();
                }
            } catch (Exception ignored) {
            }
            promptDialog = null;
        }
    }

    private void launchGame() {
        if (launched || isFinishing()) return;
        launched = true;
        dismissPrompt();
        startActivity(new Intent(this, MclaActivity.class));
        finish();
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
