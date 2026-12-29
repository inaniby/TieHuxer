package com.inanib.aster;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;

import java.lang.ref.WeakReference;
import android.provider.Settings;

import org.huxerui.HuxerUIActivity;

public final class MainActivity extends HuxerUIActivity {

    private static WeakReference<MainActivity> current;

    // Pinch bridge: HuxerUI 0.8.0 Android touch collapses
    // multi-touch to one pointer_id=0 sequence, so native gestures
    // never see two fingers. Intercept 2-pointer events here and
    // forward incremental scale + pinch-centre Y fraction; native
    // routes editor vs terminal font by page/position. Single
    // finger passes through.
    private native void nativePinch(float scale, boolean ended,
                                    float centerXFraction,
                                    float centerYFraction,
                                    float deltaXFraction,
                                    float deltaYFraction);
    private float pinchLastDistance = 0f;
    private float pinchLastCenterX = 0f;
    private float pinchLastCenterY = 0f;

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event.getPointerCount() >= 2) {
            float dx = event.getX(0) - event.getX(1);
            float dy = event.getY(0) - event.getY(1);
            float distance = (float) Math.hypot(dx, dy);
            int action = event.getActionMasked();
            float cx = centerX(event);
            float cy = centerY(event);
            if (action == MotionEvent.ACTION_POINTER_DOWN) {
                pinchLastDistance = distance;
                pinchLastCenterX = cx;
                pinchLastCenterY = cy;
                nativePinch(1f, false, cx, cy, 0f, 0f);
            } else if (action == MotionEvent.ACTION_MOVE) {
                if (pinchLastDistance > 1f && distance > 1f) {
                    nativePinch(distance / pinchLastDistance, false,
                                cx, cy, cx - pinchLastCenterX,
                                cy - pinchLastCenterY);
                }
                pinchLastDistance = distance;
                pinchLastCenterX = cx;
                pinchLastCenterY = cy;
            } else if (action == MotionEvent.ACTION_POINTER_UP
                    || action == MotionEvent.ACTION_UP
                    || action == MotionEvent.ACTION_CANCEL) {
                pinchLastDistance = 0f;
                nativePinch(1f, true, cx, cy, 0f, 0f);
            }
            return true;  // consume: framework cannot handle 2 pointers
        }
        if (pinchLastDistance > 0f
                && (event.getActionMasked() == MotionEvent.ACTION_UP
                    || event.getActionMasked()
                            == MotionEvent.ACTION_CANCEL)) {
            pinchLastDistance = 0f;
            nativePinch(1f, true, 0.5f, centerY(event), 0f, 0f);
        }
        return super.dispatchTouchEvent(event);
    }

    private float centerX(MotionEvent event) {
        View decor = getWindow() == null ? null
                : getWindow().getDecorView();
        int width = decor == null ? 0 : decor.getWidth();
        if (width <= 0 || event.getPointerCount() < 2) return 0.5f;
        return (event.getX(0) + event.getX(1)) * 0.5f / width;
    }

    private float centerY(MotionEvent event) {
        View decor = getWindow() == null ? null
                : getWindow().getDecorView();
        int height = decor == null ? 0 : decor.getHeight();
        if (height <= 0 || event.getPointerCount() < 2) return 0.5f;
        return (event.getY(0) + event.getY(1)) * 0.5f / height;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        current = new WeakReference<>(this);
        InstallService.attach(this);
        noteOpenLogPage(getIntent());
        noteOpenFile(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        noteOpenLogPage(intent);
        noteOpenFile(intent);
    }

    /** Debug-log notification tap: drop the flag the native UI
     *  consumes to open the log page (app.cpp RootScreen). */
    private void noteOpenLogPage(Intent intent) {
        if (intent == null
                || !intent.getBooleanExtra("open_log_page", false)) {
            return;
        }
        try {
            java.io.File flag = new java.io.File(getFilesDir(),
                    "open-log-page");
            try (java.io.FileWriter writer =
                         new java.io.FileWriter(flag, false)) {
                writer.write("1\n");
            }
        } catch (Exception ignored) {
            // Log page still reachable from the panel tabs.
        }
    }

    /** File association (.rmx/.tlb/.tsp/.rsz): copy the viewed
     *  content into private staging and drop the path flag the
     *  native UI consumes (same pattern as open-log-page). The
     *  native side routes by extension to plugin approval /
     *  rope-package install / a named not-supported message. */
    private void noteOpenFile(Intent intent) {
        if (intent == null
                || !Intent.ACTION_VIEW.equals(intent.getAction())) {
            return;
        }
        Uri uri = intent.getData();
        if (uri == null) return;
        try {
            String name = null;
            try (android.database.Cursor cursor = getContentResolver()
                    .query(uri, null, null, null, null)) {
                if (cursor != null && cursor.moveToFirst()) {
                    int idx = cursor.getColumnIndex(
                            android.provider.OpenableColumns.DISPLAY_NAME);
                    if (idx >= 0) name = cursor.getString(idx);
                }
            }
            if (name == null || name.isEmpty()) {
                String segment = uri.getLastPathSegment();
                name = segment == null ? "open-file" : segment;
            }
            name = name.replaceAll("[^A-Za-z0-9._\\-\\u4e00-\\u9fff]", "_");
            java.io.File dir = new java.io.File(getFilesDir(), "open-file");
            //noinspection ResultOfMethodCallIgnored
            dir.mkdirs();
            java.io.File dest = new java.io.File(dir, name);
            long total = 0;
            try (java.io.InputStream in =
                         getContentResolver().openInputStream(uri);
                 java.io.FileOutputStream out =
                         new java.io.FileOutputStream(dest)) {
                if (in == null) throw new java.io.IOException("no stream");
                byte[] buffer = new byte[65536];
                int count;
                while ((count = in.read(buffer)) > 0) {
                    total += count;
                    if (total > 128L * 1024 * 1024) {
                        throw new java.io.IOException("file too large");
                    }
                    out.write(buffer, 0, count);
                }
            }
            java.io.File flag = new java.io.File(getFilesDir(),
                    "open-file-path");
            try (java.io.FileWriter writer =
                         new java.io.FileWriter(flag, false)) {
                writer.write(dest.getAbsolutePath() + "\n");
            }
        } catch (Exception e) {
            try {
                java.io.File flag = new java.io.File(getFilesDir(),
                        "open-file-error");
                try (java.io.FileWriter writer =
                             new java.io.FileWriter(flag, false)) {
                    writer.write(String.valueOf(e.getMessage()) + "\n");
                }
            } catch (Exception ignored) {
            }
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        current = new WeakReference<>(this);
        InstallService.attach(this);
        // Returning from the unknown-sources grant page resumes a
        // pending compiler-output install (P2).
        InstallService.resumePendingInstall();
    }

    /**
     * Immersive system bars from native state: each bar is painted
     * opaque with the color of the page surface it touches (status
     * = top bar, navigation = bottom bar/content), computed per
     * page in native RootScreen. Icon brightness follows the bar.
     * Transparent bars over the root background left a mismatched
     * band on create/editor/settings pages (user 2026-12-18).
     */
    public static void setSystemBars(final int statusColor,
                                     final int navigationColor,
                                     final boolean lightStatusIcons,
                                     final boolean lightNavIcons) {
        WeakReference<MainActivity> ref = current;
        final MainActivity activity = ref == null ? null : ref.get();
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            Window window = activity.getWindow();
            if (window == null) return;
            window.setStatusBarColor(statusColor);
            window.setNavigationBarColor(navigationColor);
            if (Build.VERSION.SDK_INT >= 29) {
                window.setNavigationBarContrastEnforced(false);
                window.setStatusBarContrastEnforced(false);
            }
            View decor = window.getDecorView();
            int flags = decor.getSystemUiVisibility()
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE;
            if (lightStatusIcons) {
                flags &= ~View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            } else {
                flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            }
            if (Build.VERSION.SDK_INT >= 27) {
                if (lightNavIcons) {
                    flags &= ~View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                } else {
                    flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                }
            }
            decor.setSystemUiVisibility(flags);
        });
    }

    /** True when all-files access is granted (shared project storage, D-5). */
    public static boolean isStorageManager() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }

    /**
     * Opens the system all-files-access page for this app, mirroring the
     * original host's permission flow. Called from native code via JNI
     * when the user taps the storage-permission entry; without the grant
     * the app falls back to its private directory.
     */
    public static void requestStorageAccess() {
        try {
            Class<?> activityThread = Class.forName("android.app.ActivityThread");
            Context context = (Context) activityThread
                    .getMethod("currentApplication").invoke(null);
            if (context == null) return;
            Intent intent = new Intent(
                    Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + context.getPackageName()));
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            context.startActivity(intent);
        } catch (Exception ignored) {
            // Fallback stays on private storage; UI reports the state.
        }
    }
}
