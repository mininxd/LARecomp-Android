package io.github.mininxd.mclarecomp;

import android.app.Activity;
import android.content.Intent;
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

    @Override protected void onCreate(Bundle state) {
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            StringWriter sw = new StringWriter();
            throwable.printStackTrace(new PrintWriter(sw));
            String ts = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss z", Locale.US).format(new Date());
            String block = "=== MCLA PRE-LAUNCH CRASH ===\nTime: " + ts + "\nThread: " + thread.getName()
                    + "\nDevice: " + Build.MANUFACTURER + " " + Build.MODEL
                    + " (API " + Build.VERSION.SDK_INT + ")\n" + sw + "\n";
            Log.e(TAG, block);
            try {
                File out = new File(getFilesDir(), "crash_log.txt");
                try (FileWriter fw = new FileWriter(out, true)) {
                    fw.write(block);
                }
            } catch (Throwable ignored) {
            }
            if (previous != null) {
                previous.uncaughtException(thread, throwable);
            }
        });
        super.onCreate(state);
        continueToGame();
    }

    @Override protected void onResume() {
        super.onResume();
        if (Environment.isExternalStorageManager()) continueToGame();
    }

    private void continueToGame() {
        if (isFinishing()) return;
        if (!Environment.isExternalStorageManager()) {
            Toast.makeText(this, "Allow MCLA to access /sdcard/mcla, then return here", Toast.LENGTH_LONG).show();
            try {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            } catch (Exception error) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
            return;
        }
        startActivity(new Intent(this, MclaActivity.class));
        finish();
    }
}
