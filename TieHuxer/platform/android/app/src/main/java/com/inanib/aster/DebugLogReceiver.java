package com.inanib.aster;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.util.Log;

import java.io.File;
import java.io.FileWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;

/**
 * Debug-app runtime log channel, host side (research:
 * research/DEBUG-LOG-CHANNEL.md). The debug-packaged app sends
 * explicit broadcasts (setPackage host) with log lines / crash
 * stacks; this manifest receiver wakes the host process even when
 * it was killed, validates the debug-session token, and appends
 * to a host-readable log file so the 日志页 can backfill on return
 * instead of losing lines broadcast while the host UI was away --
 * the original host's broadcast-only channel drops lines
 * intermittently (user report 2026-12-17), so every line is
 * persisted first, UI second.
 *
 * Hardening vs the original: own action prefix (no cross-talk
 * with the original host on the same device), receiver exported
 * only behind a declared permission, session-token check when a
 * token file exists, batched lines extra (producer merges bursts
 * to avoid broadcast-storm throttling), crash stack persisted by
 * the same append path before any UI work.
 *
 * Per-project filing (user 2026-12-19: 日志按当前项目获取): the
 * producer embeds its project id at build time and sends it as
 * the "project" extra; lines land in app-<id>.log and validate
 * against token-<id>.txt, so two projects' logs never mix and
 * building one does not cut off the other's running app. A
 * missing/invalid id (older product) keeps the legacy
 * app.log/token.txt.
 */
public final class DebugLogReceiver extends BroadcastReceiver {
    public static final String ACTION_SEND_LOG_LINE =
            "com.inanib.aster.debug.SEND_LOG_LINE";
    public static final String ACTION_SEND_STACKTRACE =
            "com.inanib.aster.debug.SEND_STACKTRACE";
    private static final String TAG = "TieHuxerProbe";
    private static final long MAX_LOG_BYTES = 1024 * 1024;

    @Override
    public void onReceive(Context context, Intent intent) {
        // Unconditional heartbeat (Claude plan 2026-12-18):
        // distinguishes "broadcast never sent" from "sent but
        // dropped" in logcat without a debugger.
        Log.e("AsterDebugLog", "receiver onReceive action="
                + (intent == null ? null : intent.getAction()));
        if (intent == null) return;
        String action = intent.getAction();
        if (!ACTION_SEND_LOG_LINE.equals(action)
                && !ACTION_SEND_STACKTRACE.equals(action)) {
            return;
        }
        String project = validProjectId(
                intent.getStringExtra("project"));
        if (!tokenAccepted(context, intent, project)) {
            Log.w(TAG, "debug_log dropped: token mismatch");
            return;
        }
        String pkg = intent.getStringExtra("package");
        StringBuilder out = new StringBuilder();
        ArrayList<String> lines = intent.getStringArrayListExtra("lines");
        if (lines != null) {
            for (String line : lines) {
                appendLine(out, pkg, line);
            }
        }
        String message = intent.getStringExtra("message");
        if (message != null) {
            String level = intent.getStringExtra("level");
            String tag = intent.getStringExtra("tag");
            StringBuilder one = new StringBuilder();
            if (level != null) one.append(level).append(' ');
            if (tag != null) one.append(tag).append(": ");
            one.append(message);
            appendLine(out, pkg, one.toString());
        }
        if (out.length() == 0) return;
        if (ACTION_SEND_STACKTRACE.equals(action)
                && crashAlreadySeen(context, project,
                        intent.getStringExtra("crash_id"))) {
            // Producer persists the crash before broadcasting and
            // resends on next start; the same crash_id arriving
            // twice is one crash, not two.
            Log.i(TAG, "debug_log duplicate crash dropped");
            return;
        }
        persist(context, project, out.toString());
        Log.i(TAG, "debug_log received bytes=" + out.length()
                + " action=" + action + " project=" + project);
    }

    private static void appendLine(StringBuilder out, String pkg,
                                   String line) {
        if (line == null) return;
        if (pkg != null) out.append('[').append(pkg).append("] ");
        out.append(line);
        if (!line.endsWith("\n")) out.append('\n');
    }

    /** "p"+16 lowercase hex (core/debug_log DebugLogProjectId),
     *  else null = legacy unscoped. Never trust it as a path. */
    private static String validProjectId(String project) {
        if (project == null || project.length() != 17
                || project.charAt(0) != 'p') {
            return null;
        }
        for (int i = 1; i < project.length(); i++) {
            char c = project.charAt(i);
            if (!((c >= '0' && c <= '9')
                    || (c >= 'a' && c <= 'f'))) {
                return null;
            }
        }
        return project;
    }

    private static boolean crashAlreadySeen(Context context,
                                            String project,
                                            String crashId) {
        if (crashId == null || crashId.isEmpty()) return false;
        File file = new File(logDir(context), project == null
                ? "last-crash-id.txt"
                : "last-crash-" + project + ".txt");
        try {
            if (file.isFile()) {
                String seen = new String(Files.readAllBytes(
                        file.toPath()), StandardCharsets.UTF_8).trim();
                if (seen.equals(crashId)) return true;
            }
            try (FileWriter writer = new FileWriter(file, false)) {
                writer.write(crashId);
                writer.write('\n');
            }
        } catch (Exception ignored) {
            // Dedupe is best-effort; a repeated crash line beats
            // dropping the only copy.
        }
        return false;
    }

    private static boolean tokenAccepted(Context context,
                                         Intent intent,
                                         String project) {
        // Accept a match in EITHER location: shared dir may be
        // stale/unwritable for the host uid while the compiler
        // wrote the private copy (2026-12-19 token mismatch).
        // Per-project token file first; legacy token.txt still
        // accepted for products built before project scoping.
        String given = intent.getStringExtra("token");
        boolean anyFile = false;
        File[] dirs = {new File("/sdcard/AsterIDE/logs"),
                new File(context.getFilesDir(), "debug-log")};
        String[] names = project == null
                ? new String[]{"token.txt"}
                : new String[]{"token-" + project + ".txt",
                               "token.txt"};
        for (File dir : dirs) {
          for (String name : names) {
            File tokenFile = new File(dir, name);
            try {
                if (!tokenFile.isFile()) continue;
                String expected = new String(Files.readAllBytes(
                        tokenFile.toPath()), StandardCharsets.UTF_8).trim();
                if (expected.isEmpty()) continue;
                anyFile = true;
                if (expected.equals(given)) return true;
            } catch (Exception ignored) {
            }
          }
        }
        return !anyFile;
    }

    static File logDir(Context context) {
        // Shared AsterIDE tree first (host-readable, survives host
        // process death, 日志页 backfills from it); private dir
        // fallback when shared storage is not granted.
        File shared = new File("/sdcard/AsterIDE/logs");
        if (shared.isDirectory() || shared.mkdirs()) return shared;
        File priv = new File(context.getFilesDir(), "debug-log");
        //noinspection ResultOfMethodCallIgnored
        priv.mkdirs();
        return priv;
    }

    private static void persist(Context context, String project,
                                String text) {
        String name = project == null
                ? "app.log" : "app-" + project + ".log";
        if (persistTo(new File(logDir(context), name), text)) return;
        // Shared dir unwritable: private fallback, log page merges.
        persistTo(new File(new File(context.getFilesDir(), "debug-log"),
                name), text);
    }

    private static boolean persistTo(File file, String text) {
        try { file.getParentFile().mkdirs(); } catch (Exception ignored) {}
        try {
            if (file.isFile() && file.length() > MAX_LOG_BYTES) {
                // Ring cap: drop the older half, keep the tail.
                byte[] all = Files.readAllBytes(file.toPath());
                int keep = all.length / 2;
                try (FileWriter w = new FileWriter(file, false)) {
                    w.write(new String(all, all.length - keep, keep,
                            StandardCharsets.UTF_8));
                }
            }
            try (FileWriter w = new FileWriter(file, true)) {
                w.write(text);
            }
            return true;
        } catch (Exception e) {
            Log.w(TAG, "debug_log persist failed: " + e);
            return false;
        }
    }
}
