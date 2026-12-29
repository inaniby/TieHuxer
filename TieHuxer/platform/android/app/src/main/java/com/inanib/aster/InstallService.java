package com.inanib.aster;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.content.res.AssetManager;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * P2 compiler payload + install bridge (DECISIONS D-2).
 *
 * Payload: assets/compiler/** (runtime+hal siblings, stdlib-t,
 * extra_java, extra_xml, 依赖库, android.jar, VERSION) is extracted to
 * filesDir/compiler/ on first use, preserving the relative layout the
 * basic-library annotations resolve against. Re-extracts only when the
 * VERSION stamp changes.
 *
 * Install: PackageInstaller session; the result lands in
 * InstallResultReceiver, which drives the system confirmation prompt
 * and launches the installed package on success. All entry points are
 * static and called from native code via JNI; state transitions are
 * logged to logcat tag TieHuxerProbe for device verification.
 */
public final class InstallService {
    private static final String TAG = "TieHuxerProbe";
    private static WeakReference<Activity> activityRef;
    private static String pendingApkPath;
    private static String pendingPackage;

    private InstallService() {
    }

    static void attach(Activity activity) {
        activityRef = new WeakReference<>(activity);
    }

    private static Context context() {
        Activity activity = activityRef == null ? null : activityRef.get();
        if (activity != null) return activity;
        try {
            Class<?> activityThread = Class.forName("android.app.ActivityThread");
            return (Context) activityThread.getMethod("currentApplication").invoke(null);
        } catch (Exception e) {
            return null;
        }
    }

    /** ApplicationInfo.nativeLibraryDir: where libaster.so is extracted. */
    public static String nativeLibraryDir() {
        Context context = context();
        if (context == null) return "";
        return context.getApplicationInfo().nativeLibraryDir;
    }

    /**
     * Ensures the compiler payload is extracted. Returns
     * "ok <elapsed_ms> <version> <filesDir>", "cached 0 <version>
     * <filesDir>" or "error <message>". filesDir is authoritative for
     * the native side's payload root (filesDir/compiler).
     */
    public static synchronized String ensurePayload() {
        Context context = context();
        if (context == null) return "error no context";
        long started = SystemClock.elapsedRealtime();
        try {
            String assetVersion = readAssetText(context, "compiler/VERSION").trim();
            File root = new File(context.getFilesDir(), "compiler");
            File versionFile = new File(root, "VERSION");
            if (versionFile.isFile()) {
                String current = new String(Files.readAllBytes(versionFile.toPath()),
                        StandardCharsets.UTF_8).trim();
                if (current.equals(assetVersion)
                        && new File(root, "android.jar").isFile()
                        && new File(root, "stdlib-t").isDirectory()
                        && new File(root, "runtime").isDirectory()) {
                    Log.i(TAG, "payload_cached version=" + assetVersion);
                    return "cached 0 " + assetVersion + " " + context.getFilesDir().getAbsolutePath();
                }
            }
            File staging = new File(context.getFilesDir(), "compiler-staging");
            deleteRecursively(staging);
            copyAssetTree(context.getAssets(), "compiler", staging);
            deleteRecursively(root);
            if (!staging.renameTo(root)) {
                return "error cannot move payload into place";
            }
            long elapsed = SystemClock.elapsedRealtime() - started;
            Log.i(TAG, "payload_extracted ms=" + elapsed + " version=" + assetVersion);
            return "ok " + elapsed + " " + assetVersion + " " + context.getFilesDir().getAbsolutePath();
        } catch (Exception e) {
            Log.w(TAG, "payload_extract_failed " + e);
            return "error " + e.getMessage();
        }
    }

    private static String readAssetText(Context context, String path) throws IOException {
        try (InputStream in = context.getAssets().open(path)) {
            byte[] buffer = new byte[4096];
            int count = in.read(buffer);
            return count <= 0 ? "" : new String(buffer, 0, count, StandardCharsets.UTF_8);
        }
    }

    private static void copyAssetTree(AssetManager assets, String assetPath, File dest)
            throws IOException {
        String[] children = assets.list(assetPath);
        if (children == null || children.length == 0) {
            // Leaf: a file (empty asset dirs are dropped by aapt2 anyway).
            File parent = dest.getParentFile();
            if (parent != null) parent.mkdirs();
            try (InputStream in = assets.open(assetPath);
                 OutputStream out = new FileOutputStream(dest)) {
                byte[] buffer = new byte[64 * 1024];
                int count;
                while ((count = in.read(buffer)) > 0) {
                    out.write(buffer, 0, count);
                }
            }
            return;
        }
        dest.mkdirs();
        for (String child : children) {
            copyAssetTree(assets, assetPath + "/" + child, new File(dest, child));
        }
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) deleteRecursively(child);
        }
        file.delete();
    }

    public static boolean canRequestInstalls() {
        Context context = context();
        return context != null
                && (Build.VERSION.SDK_INT < 26
                    || context.getPackageManager().canRequestPackageInstalls());
    }

    /** Opens the unknown-sources grant page for this app. */
    public static void requestInstallGrant() {
        Context context = context();
        if (context == null) return;
        Intent intent = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                Uri.parse("package:" + context.getPackageName()));
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(intent);
    }

    /**
     * Installs the APK at apkPath via PackageInstaller. Returns "ok"
     * when the session is committed (confirmation prompt follows),
     * "need_grant" when unknown-sources permission is missing (the
     * grant page is opened and the install resumes on return), or
     * "error <message>".
     */
    public static synchronized String installApk(String apkPath, String packageName) {
        Context context = context();
        if (context == null) return "error no context";
        if (!canRequestInstalls()) {
            pendingApkPath = apkPath;
            pendingPackage = packageName;
            Log.i(TAG, "install_need_grant pkg=" + packageName);
            requestInstallGrant();
            return "need_grant";
        }
        return commitInstall(context, apkPath, packageName);
    }

    /**
     * Debug-log session keep-alive (DebugLogKeepAliveService).
     * Started by native code after a debug build succeeds, before
     * install; stopped on release build. Two-arg form matches the
     * native CallInstallService bridge.
     */
    public static String startDebugLogKeepAlive(String packageName,
                                                String unused) {
        Context context = context();
        if (context == null) return "error no context";
        // The keep-alive notification (with its stop action) needs
        // POST_NOTIFICATIONS on Android 13+; the service runs
        // without it, but the user then has no visible stop.
        if (Build.VERSION.SDK_INT >= 33
                && context instanceof Activity
                && context.checkSelfPermission(
                        "android.permission.POST_NOTIFICATIONS")
                        != android.content.pm.PackageManager
                                .PERMISSION_GRANTED) {
            ((Activity) context).requestPermissions(
                    new String[]{
                            "android.permission.POST_NOTIFICATIONS"},
                    0xD10C);
        }
        return DebugLogKeepAliveService.start(context, packageName);
    }

    public static String stopDebugLogKeepAlive(String unusedA,
                                               String unusedB) {
        Context context = context();
        if (context == null) return "error no context";
        return DebugLogKeepAliveService.stop(context);
    }

    /** Called from MainActivity.onResume after the grant page. */
    static synchronized void resumePendingInstall() {
        if (pendingApkPath == null || !canRequestInstalls()) return;
        Context context = context();
        if (context == null) return;
        String apkPath = pendingApkPath;
        String packageName = pendingPackage;
        pendingApkPath = null;
        pendingPackage = null;
        Log.i(TAG, "install_resume_after_grant pkg=" + packageName);
        commitInstall(context, apkPath, packageName);
    }

    private static String commitInstall(Context context, String apkPath,
                                        String packageName) {
        long started = SystemClock.elapsedRealtime();
        File apk = new File(apkPath);
        if (!apk.isFile()) return "error apk not found: " + apkPath;
        PackageInstaller installer = context.getPackageManager().getPackageInstaller();
        PackageInstaller.Session session = null;
        try {
            PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(
                    PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(packageName);
            params.setSize(apk.length());
            int sessionId = installer.createSession(params);
            session = installer.openSession(sessionId);
            try (InputStream in = new FileInputStream(apk);
                 OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                byte[] buffer = new byte[64 * 1024];
                int count;
                while ((count = in.read(buffer)) > 0) {
                    out.write(buffer, 0, count);
                }
                session.fsync(out);
            }
            Intent resultIntent = new Intent(context, InstallResultReceiver.class);
            resultIntent.putExtra(InstallResultReceiver.EXTRA_PACKAGE, packageName);
            resultIntent.putExtra(InstallResultReceiver.EXTRA_STARTED_MS, started);
            resultIntent.putExtra(InstallResultReceiver.EXTRA_DISPLAY_ID,
                    hostDisplayId());
            int flags = PendingIntent.FLAG_UPDATE_CURRENT;
            if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
            PendingIntent pending = PendingIntent.getBroadcast(
                    context, sessionId, resultIntent, flags);
            session.commit(pending.getIntentSender());
            Log.i(TAG, "install_committed pkg=" + packageName
                    + " bytes=" + apk.length()
                    + " write_ms=" + (SystemClock.elapsedRealtime() - started));
            return "ok";
        } catch (Exception e) {
            Log.w(TAG, "install_commit_failed pkg=" + packageName + " " + e);
            if (session != null) {
                try {
                    session.abandon();
                } catch (Exception ignored) {
                }
            }
            return "error " + e.getMessage();
        } finally {
            if (session != null) session.close();
        }
    }

    /** Display the host activity is on, or -1 when unknown. */
    private static int hostDisplayId() {
        Activity activity = activityRef == null ? null : activityRef.get();
        if (activity != null && Build.VERSION.SDK_INT >= 30
                && activity.getDisplay() != null) {
            return activity.getDisplay().getDisplayId();
        }
        return -1;
    }

    /**
     * Launches an installed package's launcher activity on the given
     * display (the host's, so a build run from a secondary display
     * opens there too); displayId -1 means the default display.
     */
    public static boolean launchPackage(Context from, String packageName,
                                        int displayId) {
        Context context = from != null ? from : context();
        if (context == null) return false;
        Intent intent = context.getPackageManager()
                .getLaunchIntentForPackage(packageName);
        if (intent == null) {
            Log.w(TAG, "launch_no_intent pkg=" + packageName);
            return false;
        }
        if (!(context instanceof Activity)) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }
        if (!InstallResultReceiver.startOnDisplay(context, intent,
                                                  displayId)) {
            Log.w(TAG, "launch_degraded pkg=" + packageName
                    + " display=" + displayId);
            return false;
        }
        Log.i(TAG, "launch pkg=" + packageName + " display=" + displayId);
        return true;
    }
}
