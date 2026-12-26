package com.genymobile.scrcpy;

import com.genymobile.scrcpy.util.Command;
import com.genymobile.scrcpy.util.Ln;
import com.genymobile.scrcpy.util.Settings;
import com.genymobile.scrcpy.util.SettingsException;

import android.os.Process;

import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public final class DexSessionManager {

    public static final String SENTINEL_SKIP = "__SKIP__";
    public static final String SENTINEL_UNSET = "__UNSET__";

    public static final String[] GLOBAL_KEYS = {
            "enable_freeform_support",
            "force_desktop_mode_on_external_displays",
            "enable_non_resizable_multi_window",
    };

    private final String[] originalValues = new String[GLOBAL_KEYS.length];
    private boolean active;
    private boolean restored;

    public DexSessionManager() {
        Arrays.fill(originalValues, SENTINEL_SKIP);
    }

    public boolean start() {
        int uid = Process.myUid();
        if (uid != 0) {
            Ln.w("dex_mode requested, but running as uid=" + uid + " (expected 0); skipping DeX session setup");
            return false;
        }

        protectFromLmk();

        for (int i = 0; i < GLOBAL_KEYS.length; ++i) {
            String key = GLOBAL_KEYS[i];
            try {
                String oldValue = Settings.getValue(Settings.TABLE_GLOBAL, key);
                originalValues[i] = oldValue != null ? oldValue : SENTINEL_UNSET;
                if (!"1".equals(oldValue)) {
                    Settings.putValue(Settings.TABLE_GLOBAL, key, "1");
                }
                Ln.i("DeX setting " + key + ": " + oldValue + " -> 1");
            } catch (SettingsException e) {
                Ln.e("Could not update global setting \"" + key + "\"", e);
                originalValues[i] = SENTINEL_SKIP;
            }
        }

        active = true;
        Runtime.getRuntime().addShutdownHook(new Thread(this::restore, "dex-session-restore"));
        return true;
    }

    public String[] getRestoreArgs() {
        String[] args = new String[GLOBAL_KEYS.length];
        if (!active) {
            Arrays.fill(args, SENTINEL_SKIP);
        } else {
            System.arraycopy(originalValues, 0, args, 0, GLOBAL_KEYS.length);
        }
        return args;
    }

    public synchronized void restore() {
        if (!active || restored) {
            return;
        }
        restored = true;
        for (int i = 0; i < GLOBAL_KEYS.length; ++i) {
            restoreKey(GLOBAL_KEYS[i], originalValues[i]);
        }
    }

    public static void restoreKey(String key, String originalValue) {
        if (originalValue == null || SENTINEL_SKIP.equals(originalValue)) {
            return;
        }
        try {
            if (SENTINEL_UNSET.equals(originalValue)) {
                Ln.i("Deleting DeX setting \"" + key + "\"");
                Command.exec("settings", "delete", "global", key);
            } else {
                Ln.i("Restoring DeX setting \"" + key + "\" -> " + originalValue);
                Settings.putValue(Settings.TABLE_GLOBAL, key, originalValue);
            }
        } catch (Exception e) {
            Ln.e("Could not restore global setting \"" + key + "\"", e);
        }
    }

    private static void protectFromLmk() {
        try (FileOutputStream fos = new FileOutputStream("/proc/self/oom_score_adj")) {
            fos.write("-500\n".getBytes(StandardCharsets.US_ASCII));
            Ln.d("Set /proc/self/oom_score_adj to -500");
        } catch (IOException e) {
            Ln.d("Could not set /proc/self/oom_score_adj: " + e.getMessage());
        }
    }
}
