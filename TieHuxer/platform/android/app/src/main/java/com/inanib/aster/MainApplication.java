package com.inanib.aster;

import android.app.Application;
import android.content.Context;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;

import org.huxerui.lib.pluginkit.PluginKit;

public final class MainApplication extends Application {
    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(base);
        // PluginKit phase 1: worker processes load only hpk_runtime +
        // hpk_android and skip the host library; the host process
        // continues below. Watch staging is disabled under PluginKit
        // (design 2026-12-24: watch would need runtime+STL staging).
        if (PluginKit.initializeProcess(this)) {
            return;
        }
        if (BuildConfig.HUXERUI_WATCH) {
            File directory = new File(base.getFilesDir(), "huxerui-watch");
            File selection = new File(directory, "current");
            String revision = null;
            String apk = null;
            if (selection.isFile()) {
                try (BufferedReader reader = new BufferedReader(new FileReader(selection))) {
                    revision = reader.readLine();
                    apk = reader.readLine();
                } catch (IOException exception) {
                    Log.w("HuxerUI", "Could not read the selected development revision", exception);
                }
            }
            if (revision != null && revision.matches("[0-9]+") && base.getApplicationInfo().sourceDir.equals(apk)) {
                File version = new File(directory, revision);
                File library = new File(version, "app.so");
                File resources = new File(version, "resources");
                try {
                    if (!library.isFile() || library.canWrite() ||
                            !new File(resources, "huxerui/resources.bin").isFile()) {
                        throw new IOException("incomplete staged application");
                    }
                    System.load(library.getAbsolutePath());
                    System.setProperty("org.huxerui.watch.revision", revision);
                    return;
                } catch (IOException | UnsatisfiedLinkError exception) {
                    Log.w("HuxerUI", "Could not load the staged application", exception);
                }
            }
        }
        System.loadLibrary(BuildConfig.HUXERUI_APP_LIBRARY);
    }
}
