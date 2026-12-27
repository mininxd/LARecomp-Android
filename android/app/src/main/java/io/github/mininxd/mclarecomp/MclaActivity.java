package io.github.mininxd.mclarecomp;

import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import org.libsdl.app.SDLActivity;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileWriter;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

public final class MclaActivity extends SDLActivity {
    private static final String TAG = "MCLA";
    private boolean nativeLoaded = false;

    static native void nativeRecordCrash(String category, String details);
    static native void nativeSetRuntimeInfo(
            String filesDir,
            String cacheDir,
            String nativeLibDir,
            String abi,
            String deviceModel,
            int sdkInt,
            String versionName,
            boolean pluginStaged,
            String pluginStage,
            long pluginStageMs,
            String pluginError);

    @Override protected String[] getLibraries() {
        return new String[] {
            "c++_shared",
            "SDL3",
            "rexruntime",
            "main"
        };
    }

    @Override protected void onCreate(Bundle state) {
        installUncaughtExceptionHandler();

        File source = new File(getApplicationInfo().nativeLibraryDir, "librexgpu-xenos.so");
        File target = new File(getFilesDir(), "librexgpu-xenos.so");
        File stamp = new File(getFilesDir(), "librexgpu-xenos.stage");
        boolean pluginStaged = false;
        String pluginStage = "failed";
        String pluginError = "";
        long pluginStageStart = SystemClock.elapsedRealtime();
        long packageVersionCode = 0;
        try {
            if (!source.isFile() || source.length() == 0) {
                throw new IOException("Missing or empty Xenos Vulkan plugin: " + source);
            }
            try {
                PackageInfo packageInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
                packageVersionCode = packageInfo.getLongVersionCode();
            } catch (Exception ignored) {
            }

            if (isStagedPluginCurrent(source, target, stamp, packageVersionCode)) {
                pluginStaged = true;
                pluginStage = "cached";
            } else {
                File stagedTemp = new File(getFilesDir(), "librexgpu-xenos.so.tmp");
                File stampTemp = new File(getFilesDir(), "librexgpu-xenos.stage.tmp");
                try (FileInputStream pluginInput = new FileInputStream(source);
                     FileOutputStream output = new FileOutputStream(stagedTemp)) {
                    byte[] buffer = new byte[65536];
                    int count;
                    while ((count = pluginInput.read(buffer)) != -1) {
                        output.write(buffer, 0, count);
                    }
                    output.getFD().sync();
                }
                moveReplacing(stagedTemp, target);
                pluginStaged = target.isFile() && target.length() == source.length();
                if (!pluginStaged) {
                    throw new IOException("Staged plugin size does not match APK plugin");
                }
                pluginStage = "copied";
                try {
                    try (FileOutputStream output = new FileOutputStream(stampTemp)) {
                        output.write(pluginStamp(source, packageVersionCode)
                                .getBytes(StandardCharsets.UTF_8));
                        output.getFD().sync();
                    }
                    moveReplacing(stampTemp, stamp);
                } catch (Exception error) {
                    Log.w(TAG, "Cannot save the Xenos plugin staging stamp", error);
                    pluginStage = "copied-no-stamp";
                }
            }
        } catch (Throwable error) {
            pluginError = error.getClass().getSimpleName() + ": " + error.getMessage();
            Log.e(TAG, "Cannot stage the Xenos Vulkan plugin", error);
        }
        long pluginStageMs = SystemClock.elapsedRealtime() - pluginStageStart;
        Log.i(TAG, "Xenos plugin stage=" + pluginStage + " elapsed_ms=" + pluginStageMs +
                " bytes=" + source.length());

        super.onCreate(state);
        if (!mBrokenLibraries) {
            nativeLoaded = true;
            try {
                String abi = (Build.SUPPORTED_ABIS != null && Build.SUPPORTED_ABIS.length > 0)
                        ? Build.SUPPORTED_ABIS[0]
                        : "arm64-v8a";
                String model = (Build.MANUFACTURER != null ? Build.MANUFACTURER : "") + " " +
                        (Build.MODEL != null ? Build.MODEL : "Android");
                String versionName = "0.1";
                try {
                    PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
                    if (pi != null && pi.versionName != null) {
                        versionName = pi.versionName;
                    }
                } catch (Throwable ignored) {
                }
                nativeSetRuntimeInfo(
                        getFilesDir().getAbsolutePath(),
                        getCacheDir().getAbsolutePath(),
                        getApplicationInfo().nativeLibraryDir,
                        abi,
                        model.trim(),
                        Build.VERSION.SDK_INT,
                        versionName,
                        pluginStaged,
                        pluginStage,
                        pluginStageMs,
                        pluginError);
            } catch (Throwable error) {
                Log.e(TAG, "nativeSetRuntimeInfo failed", error);
            }
        } else {
            writeFallbackCrashLog("JAVA_NATIVE_LOAD",
                    "SDLActivity failed to load native libraries (mBrokenLibraries=true)\n" +
                    "nativeLibDir=" + getApplicationInfo().nativeLibraryDir + "\n" +
                    "pluginStaged=" + pluginStaged + " pluginError=" + pluginError);
        }
        applyImmersive();
    }

    private static String pluginStamp(File source, long packageVersionCode) {
        return "1\n" + packageVersionCode + "\n" + source.length() + "\n" +
                source.lastModified() + "\n";
    }

    private static boolean isStagedPluginCurrent(
            File source, File target, File stamp, long packageVersionCode) {
        if (!source.isFile() || !target.isFile() || !stamp.isFile() ||
                target.length() != source.length()) {
            return false;
        }
        try {
            String saved = new String(Files.readAllBytes(stamp.toPath()), StandardCharsets.UTF_8);
            return saved.equals(pluginStamp(source, packageVersionCode));
        } catch (Exception ignored) {
            return false;
        }
    }

    private static void moveReplacing(File source, File target) throws Exception {
        try {
            Files.move(source.toPath(), target.toPath(),
                    StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
        } catch (AtomicMoveNotSupportedException ignored) {
            Files.move(source.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
    }

    private void installUncaughtExceptionHandler() {
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            StringWriter sw = new StringWriter();
            throwable.printStackTrace(new PrintWriter(sw));
            String details = "Thread: " + thread.getName() + " (id=" + thread.getId() + ")\n"
                    + "Device: " + Build.MANUFACTURER + " " + Build.MODEL
                    + " (Android " + Build.VERSION.RELEASE + " API " + Build.VERSION.SDK_INT + ")\n\n"
                    + sw.toString();
            Log.e(TAG, "Uncaught exception:\n" + details);
            writeFallbackCrashLog("JAVA_UNCAUGHT", details);
            if (nativeLoaded) {
                try {
                    nativeRecordCrash("JAVA_UNCAUGHT", details);
                } catch (Throwable ignored) {
                }
            }
            if (previous != null) {
                previous.uncaughtException(thread, throwable);
            }
        });
    }

    private void writeFallbackCrashLog(String category, String details) {
        String ts = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss z", Locale.US).format(new Date());
        String block = "=== MCLA CRASH REPORT ===\n"
                + "Time:     " + ts + "\n"
                + "Category: " + category + "\n"
                + details + "\n\n";
        File[] candidates = new File[] {
            new File("/storage/emulated/0/mcla/crash_log.txt"),
            new File("/sdcard/mcla/crash_log.txt"),
            new File(getFilesDir(), "crash_log.txt")
        };
        for (File out : candidates) {
            try {
                File parent = out.getParentFile();
                if (parent != null && !parent.exists()) {
                    parent.mkdirs();
                }
                try (FileWriter fw = new FileWriter(out, true)) {
                    fw.write(block);
                    fw.flush();
                }
                break;
            } catch (Throwable ignored) {
            }
        }
    }

    @Override public void setRequestedOrientation(int orientation) {
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) applyImmersive();
    }

    private void applyImmersive() {
        getWindow().setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
        View decor = getWindow().getDecorView();
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController controller = decor.getWindowInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
            }
        } else {
            decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
                    View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                    View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }
}
