package com.genymobile.scrcpy;

import com.genymobile.scrcpy.util.Command;
import com.genymobile.scrcpy.util.Ln;
import com.genymobile.scrcpy.util.Settings;
import com.genymobile.scrcpy.util.SettingsException;

import android.os.Build;
import android.os.Process;
import android.system.Os;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public final class DexSessionManager {

    public static final String SENTINEL_SKIP = "__SKIP__";
    public static final String SENTINEL_UNSET = "__UNSET__";

    private static final String STATE_FILE_PATH = "/data/local/tmp/scrcpy-dex.state";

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
        return start(true);
    }

    public boolean start(boolean registerShutdownHook) {
        int uid = Process.myUid();
        if (uid != 0) {
            Ln.w("dex_mode requested, but running as uid=" + uid + " (expected 0); skipping DeX session setup");
            return false;
        }
        Ln.i("Starting DeX session on " + Build.MANUFACTURER + " " + Build.MODEL
                + " (Android " + Build.VERSION.RELEASE + ", API " + Build.VERSION.SDK_INT + ")");

        protectFromLmk();

        String[] recoveredValues = loadExistingState();
        if (recoveredValues == ALREADY_ACTIVE) {
            return false;
        }

        for (int i = 0; i < GLOBAL_KEYS.length; ++i) {
            String key = GLOBAL_KEYS[i];
            try {
                String currentValue = Settings.getValue(Settings.TABLE_GLOBAL, key);
                if (recoveredValues != null) {
                    originalValues[i] = recoveredValues[i];
                } else {
                    originalValues[i] = currentValue != null ? currentValue : SENTINEL_UNSET;
                }
                if (!"1".equals(currentValue)) {
                    Settings.putValue(Settings.TABLE_GLOBAL, key, "1");
                }
                Ln.i("DeX setting " + key + ": " + currentValue + " -> 1 (restore=" + originalValues[i] + ")");
            } catch (SettingsException e) {
                Ln.e("Could not update global setting \"" + key + "\"", e);
                originalValues[i] = SENTINEL_SKIP;
            }
        }

        saveState(Os.getpid(), originalValues);
        active = true;
        if (registerShutdownHook) {
            Runtime.getRuntime().addShutdownHook(new Thread(this::restore, "dex-session-restore"));
        }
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
        clearStateFile();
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

    public static void clearStateFile() {
        File stateFile = new File(STATE_FILE_PATH);
        if (stateFile.exists() && !stateFile.delete()) {
            Ln.w("Could not remove DeX state file: " + STATE_FILE_PATH);
        }
    }

    private static final String[] ALREADY_ACTIVE = new String[0];

    private static String[] loadExistingState() {
        File stateFile = new File(STATE_FILE_PATH);
        if (!stateFile.exists()) {
            return null;
        }
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(stateFile), StandardCharsets.UTF_8))) {
            String pidLine = reader.readLine();
            if (pidLine == null) {
                return null;
            }
            int ownerPid = Integer.parseInt(pidLine.trim());
            String[] saved = new String[GLOBAL_KEYS.length];
            for (int i = 0; i < GLOBAL_KEYS.length; ++i) {
                String line = reader.readLine();
                saved[i] = line != null ? line.trim() : SENTINEL_SKIP;
            }
            if (ownerPid > 0 && ownerPid != Os.getpid() && isScrcpyProcessAlive(ownerPid)) {
                Ln.w("Another DeX session (pid=" + ownerPid + ") is already active; preserving its Settings.Global snapshot");
                return ALREADY_ACTIVE;
            }
            Ln.i("Recovered stale DeX state from dead pid=" + ownerPid);
            return saved;
        } catch (Exception e) {
            Ln.w("Ignoring unreadable DeX state file: " + e.getMessage());
            return null;
        }
    }

    private static boolean isScrcpyProcessAlive(int pid) {
        File procDir = new File("/proc/" + pid);
        if (!procDir.exists()) {
            return false;
        }
        File cmdlineFile = new File(procDir, "cmdline");
        try (FileInputStream fis = new FileInputStream(cmdlineFile)) {
            byte[] buf = new byte[512];
            int n = fis.read(buf);
            if (n <= 0) {
                return false;
            }
            for (int i = 0; i < n; ++i) {
                if (buf[i] == 0) {
                    buf[i] = ' ';
                }
            }
            String cmdline = new String(buf, 0, n, StandardCharsets.UTF_8);
            return cmdline.contains("app_process") || cmdline.contains("scrcpy");
        } catch (IOException e) {
            return false;
        }
    }

    private static void saveState(int pid, String[] values) {
        StringBuilder sb = new StringBuilder();
        sb.append(pid).append('\n');
        for (String v : values) {
            sb.append(v != null ? v : SENTINEL_SKIP).append('\n');
        }
        try (FileOutputStream fos = new FileOutputStream(STATE_FILE_PATH)) {
            fos.write(sb.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Ln.w("Could not write DeX state file: " + e.getMessage());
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
