package io.github.mininxd.mclarecomp;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.widget.Toast;

public final class StorageAccessActivity extends Activity {
    @Override protected void onCreate(Bundle state) {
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
