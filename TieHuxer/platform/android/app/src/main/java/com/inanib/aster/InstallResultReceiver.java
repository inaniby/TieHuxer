package com.inanib.aster;

import android.app.ActivityOptions;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.widget.Toast;

/**
 * PackageInstaller result receiver: shows the system confirmation
 * prompt (STATUS_PENDING_USER_ACTION), then launches the installed
 * package on success. Timings go to logcat tag TieHuxerProbe
 * (install_prompt / install_success / install_failed with elapsed
 * ms since session commit).
 *
 * A receiver, not a trampoline activity: on the NX789J (SDK 36) the
 * translucent result activity stayed INITIALIZING/unresumed for
 * minutes when the host ran on a virtual display, so the
 * confirmation prompt never surfaced (observed 2026-12-17, three
 * rounds 190/314/614 s). Broadcast delivery does not depend on
 * activity launch scheduling; the confirmation activity is started
 * explicitly on the host activity's display.
 */
public final class InstallResultReceiver extends BroadcastReceiver {
    static final String EXTRA_PACKAGE = "com.inanib.aster.PACKAGE";
    static final String EXTRA_STARTED_MS = "com.inanib.aster.STARTED_MS";
    static final String EXTRA_DISPLAY_ID = "com.inanib.aster.DISPLAY_ID";
    private static final String TAG = "TieHuxerProbe";

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null) return;
        int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, -1);
        String packageName = intent.getStringExtra(EXTRA_PACKAGE);
        if (packageName == null) {
            packageName = intent.getStringExtra(PackageInstaller.EXTRA_PACKAGE_NAME);
        }
        long started = intent.getLongExtra(EXTRA_STARTED_MS, 0);
        long elapsed = started > 0 ? SystemClock.elapsedRealtime() - started : -1;
        int displayId = intent.getIntExtra(EXTRA_DISPLAY_ID, -1);
        switch (status) {
            case PackageInstaller.STATUS_PENDING_USER_ACTION: {
                Log.i(TAG, "install_prompt pkg=" + packageName
                        + " elapsed_ms=" + elapsed + " display=" + displayId);
                Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirm != null) {
                    confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    if (!startOnDisplay(context, confirm, displayId)) {
                        // Named degradation, never a host crash
                        // (2026-12-28 anchor1228: SecurityException
                        // launching the confirmation on a virtual
                        // display killed the host process).
                        Log.w(TAG, "install_prompt_degraded pkg="
                                + packageName + " display=" + displayId);
                        Toast.makeText(context,
                                "安装确认无法打开（当前屏幕无权限），"
                                        + "请在主屏重新运行安装",
                                Toast.LENGTH_LONG).show();
                    }
                }
                break;
            }
            case PackageInstaller.STATUS_SUCCESS: {
                Log.i(TAG, "install_success pkg=" + packageName
                        + " elapsed_ms=" + elapsed);
                Toast.makeText(context, "安装成功，正在启动",
                        Toast.LENGTH_SHORT).show();
                if (packageName != null) {
                    InstallService.launchPackage(context, packageName, displayId);
                }
                break;
            }
            default: {
                String message = intent.getStringExtra(
                        PackageInstaller.EXTRA_STATUS_MESSAGE);
                Log.w(TAG, "install_failed pkg=" + packageName
                        + " status=" + status + " elapsed_ms=" + elapsed
                        + " message=" + message);
                Toast.makeText(context, "安装失败：" + message,
                        Toast.LENGTH_LONG).show();
                break;
            }
        }
    }

    /**
     * Starts the intent on the host's display, degrading by name
     * instead of crashing the host: launching on a virtual /
     * secondary display can throw SecurityException (no permission
     * for that display, display gone, background-launch limits;
     * device-proven 2026-12-28, launchDisplayId=597 killed the
     * host on every Android build). On a display-specific failure
     * retry once on the default display; only when that also
     * fails return false so the caller can name the degradation.
     * RuntimeException is caught whole: ActivityNotFoundException
     * and friends must not take the receiver (and host) down.
     */
    static boolean startOnDisplay(Context context, Intent intent,
                                  int displayId) {
        if (displayId >= 0 && Build.VERSION.SDK_INT >= 26) {
            try {
                Bundle options = ActivityOptions.makeBasic()
                        .setLaunchDisplayId(displayId).toBundle();
                context.startActivity(intent, options);
                return true;
            } catch (RuntimeException e) {
                Log.w(TAG, "start_on_display_failed display=" + displayId
                        + " error=" + e
                        + " fallback=default_display");
            }
        }
        try {
            context.startActivity(intent);
            return true;
        } catch (RuntimeException e) {
            Log.w(TAG, "start_on_default_display_failed display="
                    + displayId + " error=" + e);
            return false;
        }
    }
}
