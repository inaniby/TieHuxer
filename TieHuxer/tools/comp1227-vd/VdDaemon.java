import android.app.ActivityOptions;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.os.Looper;
import android.view.Display;
import android.view.Surface;
import java.io.BufferedReader;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;

/** Fresh virtual-display daemon for the component-plugin judge.
 *  Runs as shell via app_process: creates a public virtual
 *  display backed by an ImageReader, launches the judge app on
 *  it, and serves stdin commands: launch <pkg>/<cls>, shot <path>,
 *  quit. Prints DISPLAY_ID=<id> once ready. */
public class VdDaemon {
    static volatile Bitmap latest;
    static int W = 1080, H = 2400, DPI = 420;

    public static void main(String[] args) throws Exception {
        System.out.println("START"); System.out.flush();
        Looper.prepareMainLooper();
        System.out.println("LOOPER"); System.out.flush();
        Class<?> at = Class.forName("android.app.ActivityThread");
        Object thread = at.getMethod("systemMain").invoke(null);
        System.out.println("THREAD"); System.out.flush();
        Context ctx = (Context) at.getMethod("getSystemContext")
                                  .invoke(thread);
        System.out.println("CTX " + ctx); System.out.flush();
        Context shellCtx = new android.content.ContextWrapper(ctx) {
            @Override public String getPackageName() {
                return "com.android.shell";
            }
            @Override public String getOpPackageName() {
                return "com.android.shell";
            }
        };
        DisplayManager dm;
        try {
            java.lang.reflect.Constructor<DisplayManager> ctor =
                DisplayManager.class.getDeclaredConstructor(Context.class);
            ctor.setAccessible(true);
            dm = ctor.newInstance(shellCtx);
        } catch (Exception e) {
            System.out.println("DM_CTOR_FAIL " + e);
            dm = (DisplayManager) shellCtx.getSystemService(
                Context.DISPLAY_SERVICE);
        }
        System.out.println("DM " + dm); System.out.flush();
        ImageReader reader = ImageReader.newInstance(
            W, H, PixelFormat.RGBA_8888, 3);
        Surface surface = reader.getSurface();
        int flags = DisplayManager.VIRTUAL_DISPLAY_FLAG_PUBLIC
            | DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION
            | DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY;
        System.out.println("CREATING"); System.out.flush();
        VirtualDisplay vd = dm.createVirtualDisplay(
            "comp1227", W, H, DPI, surface, flags);
        Display display = vd.getDisplay();
        int displayId = display.getDisplayId();
        System.out.println("DISPLAY_ID=" + displayId);
        System.out.flush();

        Thread pump = new Thread(() -> {
            while (true) {
                try {
                    Image img = reader.acquireLatestImage();
                    if (img != null) {
                        Image.Plane plane = img.getPlanes()[0];
                        ByteBuffer buf = plane.getBuffer();
                        int rowStride = plane.getRowStride();
                        int pixelStride = plane.getPixelStride();
                        Bitmap bmp = Bitmap.createBitmap(
                            W + (rowStride - pixelStride * W) / pixelStride,
                            H, Bitmap.Config.ARGB_8888);
                        bmp.copyPixelsFromBuffer(buf);
                        latest = Bitmap.createBitmap(bmp, 0, 0, W, H);
                        img.close();
                    }
                    Thread.sleep(50);
                } catch (Exception e) {
                    try { Thread.sleep(200); } catch (Exception ignored) {}
                }
            }
        });
        pump.setDaemon(true);
        pump.start();

        java.net.ServerSocket server =
            new java.net.ServerSocket(18927, 5,
                java.net.InetAddress.getByName("127.0.0.1"));
        System.out.println("LISTENING 18927");
        System.out.flush();
        while (true) {
          java.net.Socket sock = server.accept();
          BufferedReader in = new BufferedReader(
              new InputStreamReader(sock.getInputStream()));
          String line;
          while ((line = in.readLine()) != null) {
            String[] parts = line.trim().split("\\s+", 2);
            try {
                if (parts[0].equals("launch") && parts.length > 1) {
                    String[] pc = parts[1].split("/", 2);
                    Intent intent = new Intent(Intent.ACTION_MAIN);
                    intent.setClassName(pc[0], pc[0] + pc[1]);
                    intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    ActivityOptions opts = ActivityOptions.makeBasic();
                    opts.setLaunchDisplayId(displayId);
                    Class<?> sm = Class.forName(
                        "android.os.ServiceManager");
                    android.os.IBinder binder = (android.os.IBinder)
                        sm.getMethod("getService", String.class)
                          .invoke(null, "activity");
                    Class<?> stub = Class.forName(
                        "android.app.IActivityManager$Stub");
                    Object am = stub.getMethod("asInterface",
                        android.os.IBinder.class).invoke(null, binder);
                    java.lang.reflect.Method start = null;
                    for (java.lang.reflect.Method m :
                            am.getClass().getMethods()) {
                        if (m.getName().startsWith("startActivity")) {
                            System.out.println("METHOD " + m);
                            if (m.getName().equals("startActivityWithFeature")
                                    && start == null) {
                                start = m;
                            }
                        }
                    }
                    Object rc = start.invoke(am, null,
                        "com.android.shell", null, intent, null,
                        null, null, 0, 0, null, opts.toBundle());
                    System.out.println("START_RC " + rc);
                    System.out.println("LAUNCHED " + parts[1]);
                } else if (parts[0].equals("shot") && parts.length > 1) {
                    Bitmap bmp = latest;
                    if (bmp == null) {
                        System.out.println("SHOT_FAIL no frame yet");
                    } else {
                        FileOutputStream fos =
                            new FileOutputStream(parts[1]);
                        bmp.compress(Bitmap.CompressFormat.PNG, 100, fos);
                        fos.close();
                        System.out.println("SHOT_OK " + parts[1]);
                    }
                } else if (parts[0].equals("quit")) {
                    System.out.println("BYE");
                    System.out.flush();
                    vd.release();
                    System.exit(0);
                }
            } catch (Exception e) {
                System.out.println("ERR " + parts[0] + " " + e);
            }
            System.out.flush();
          }
          sock.close();
        }
    }
}
