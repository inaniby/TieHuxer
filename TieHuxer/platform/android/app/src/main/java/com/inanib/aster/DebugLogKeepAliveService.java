package com.inanib.aster;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;

import java.io.File;
import java.io.FileWriter;
import java.security.SecureRandom;

/**
 * Foreground-service keep-alive for a debug-log session
 * (research/DEBUG-LOG-CHANNEL.md hardening item 6). Measured on
 * NX789J: with the host stopped, explicit log broadcasts do not
 * arrive even with FLAG_INCLUDE_STOPPED_PACKAGES -- the original
 * host's intermittent log loss. While a debug session runs, this
 * service keeps the host process alive so DebugLogReceiver keeps
 * receiving; it does no log work itself.
 *
 * Lifecycle: started from the foreground host UI after a debug
 * build succeeds, before install is triggered (background FGS
 * start restrictions therefore do not apply); stopped on release
 * build, from the notification stop action, or after the session
 * timeout. Stopping invalidates the session token (rotates
 * token.txt to a value no product holds) so a stale debug app
 * cannot keep writing into the log page.
 *
 * Type choice (targetSdk 36): specialUse, not dataSync. dataSync
 * is for user-initiated data transfer and is capped at 6 hours
 * per 24h on Android 15+ with a system timeout callback;
 * receiving a debug app's log stream during an IDE session is
 * not a data-transfer job and must not die mid-session.
 * specialUse carries no time cap and requires the subtype
 * property declared in the manifest.
 */
public final class DebugLogKeepAliveService extends Service {
    private static final String TAG = "TieHuxerProbe";
    private static final String ACTION_START =
            "com.inanib.aster.debug.KEEPALIVE_START";
    private static final String ACTION_STOP =
            "com.inanib.aster.debug.KEEPALIVE_STOP";
    private static final String EXTRA_PACKAGE = "package";
    private static final String CHANNEL_ID = "debug-log-session";
    private static final int NOTIFICATION_ID = 0xD10C;
    /** Session timeout backstop: a forgotten session must not
     *  hold the process (and a valid token) forever. */
    static final long SESSION_TIMEOUT_MS = 2L * 60 * 60 * 1000;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable timeout = new Runnable() {
        @Override
        public void run() {
            Log.i(TAG, "debug_log keepalive timeout, stopping");
            stopSession(true);
        }
    };
    private String sessionPackage = "";

    static String start(Context context, String packageName) {
        try {
            Intent intent = new Intent(context,
                    DebugLogKeepAliveService.class);
            intent.setAction(ACTION_START);
            intent.putExtra(EXTRA_PACKAGE, packageName);
            if (Build.VERSION.SDK_INT >= 26) {
                context.startForegroundService(intent);
            } else {
                context.startService(intent);
            }
            return "ok";
        } catch (Exception e) {
            Log.w(TAG, "debug_log keepalive start failed: " + e);
            return "error " + e.getMessage();
        }
    }

    static String stop(Context context) {
        try {
            Intent intent = new Intent(context,
                    DebugLogKeepAliveService.class);
            intent.setAction(ACTION_STOP);
            // Plain startService: the service is already running
            // (or absent, in which case onStartCommand stops it
            // immediately). Never startForegroundService here --
            // a stop must not resurrect a foreground service.
            context.startService(intent);
            return "ok";
        } catch (Exception e) {
            // Not running / background start refused: invalidate
            // the token directly so the session still ends.
            invalidateToken(context);
            return "error " + e.getMessage();
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent == null ? null : intent.getAction();
        if (ACTION_STOP.equals(action)) {
            stopSession(true);
            return START_NOT_STICKY;
        }
        String pkg = intent == null ? null
                : intent.getStringExtra(EXTRA_PACKAGE);
        if (pkg != null && !pkg.isEmpty()) sessionPackage = pkg;
        startForegroundWithNotification();
        handler.removeCallbacks(timeout);
        handler.postDelayed(timeout, SESSION_TIMEOUT_MS);
        Log.i(TAG, "debug_log keepalive started pkg=" + sessionPackage);
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacks(timeout);
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    private void stopSession(boolean invalidate) {
        handler.removeCallbacks(timeout);
        if (invalidate) invalidateToken(this);
        if (Build.VERSION.SDK_INT >= 24) {
            stopForeground(STOP_FOREGROUND_REMOVE);
        } else {
            stopForeground(true);
        }
        stopSelf();
        Log.i(TAG, "debug_log keepalive stopped");
    }

    private void startForegroundWithNotification() {
        NotificationManager manager = (NotificationManager)
                getSystemService(NOTIFICATION_SERVICE);
        if (manager != null
                && Build.VERSION.SDK_INT >= 26) {
            NotificationChannel channel = new NotificationChannel(
                    CHANNEL_ID, "调试日志会话",
                    NotificationManager.IMPORTANCE_LOW);
            channel.setDescription(
                    "调试打包运行期间保持宿主接收应用日志");
            channel.setShowBadge(false);
            manager.createNotificationChannel(channel);
        }
        Intent open = new Intent(this, MainActivity.class);
        open.putExtra("open_log_page", true);
        open.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        PendingIntent contentIntent = PendingIntent.getActivity(
                this, 0, open, PendingIntent.FLAG_UPDATE_CURRENT
                        | PendingIntent.FLAG_IMMUTABLE);
        Intent stopIntent = new Intent(this,
                DebugLogKeepAliveService.class);
        stopIntent.setAction(ACTION_STOP);
        PendingIntent stopAction = PendingIntent.getService(
                this, 1, stopIntent, PendingIntent.FLAG_UPDATE_CURRENT
                        | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder builder = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        Notification notification = builder
                .setSmallIcon(smallIcon())
                .setContentTitle("调试日志接收中")
                .setContentText(sessionPackage.isEmpty()
                        ? "点按返回日志页"
                        : sessionPackage + " · 点按返回日志页")
                .setContentIntent(contentIntent)
                .setOngoing(true)
                .setCategory(Notification.CATEGORY_SERVICE)
                .addAction(new Notification.Action.Builder(
                        null, "停止", stopAction).build())
                .build();
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTIFICATION_ID, notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } else if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION_ID, notification, 0);
        } else {
            startForeground(NOTIFICATION_ID, notification);
        }
    }

    private int smallIcon() {
        // Manual APK pipeline generates no R class; resolve the
        // launcher mipmap by name, framework icon as fallback.
        int id = getResources().getIdentifier(
                "ic_launcher", "mipmap", getPackageName());
        return id != 0 ? id : android.R.drawable.ic_dialog_info;
    }

    /** Rotates token.txt to a value no product holds, ending the
     *  session for any still-running debug app. */
    static void invalidateToken(Context context) {
        try {
            byte[] bytes = new byte[16];
            new SecureRandom().nextBytes(bytes);
            StringBuilder token = new StringBuilder(32);
            for (byte b : bytes) {
                token.append(Character.forDigit((b >> 4) & 0xf, 16));
                token.append(Character.forDigit(b & 0xf, 16));
            }
            File file = new File(DebugLogReceiver.logDir(context),
                    "token.txt");
            try (FileWriter writer = new FileWriter(file, false)) {
                writer.write(token.toString());
                writer.write('\n');
            }
        } catch (Exception e) {
            Log.w(TAG, "debug_log token invalidate failed: " + e);
        }
    }
}
