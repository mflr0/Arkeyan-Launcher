package org.arkeyan.launcher;

import android.os.Bundle;
import android.os.Environment;
import android.system.ErrnoException;
import android.system.Os;

import java.io.File;

import org.libsdl.app.SDLActivity;

// SDL's activity around the launcher, libmain.so (SDL static in it). StartActivity comes first: the storage access and
// the kit. The places the launcher needs reach it as environment variables, set before libmain.so starts.
public class LauncherActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle state) {
        // The Arkeyan folder of the shared storage, which the games use too; the app's own storage when it can't be made.
        File data = new File(Environment.getExternalStorageDirectory(), "Arkeyan");
        if (!(data.isDirectory() || data.mkdirs()) || !data.canWrite())
            data = new File(getFilesDir(), "Arkeyan");
        set("ARKEYAN_DATA", data.getAbsolutePath());
        set("ARKEYAN_ANDROID_LIBS", getApplicationInfo().nativeLibraryDir);
        File kit = StartActivity.kitFolder(this);
        if (kit.isDirectory())
            set("ARKEYAN_LAUNCHER_KIT", kit.getAbsolutePath());
        set("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1"); // no updates on Android yet
        set("SDL_ORIENTATIONS", "LandscapeLeft LandscapeRight"); // SDL sets it, over the manifest's
        super.onCreate(state);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    private static void set(String name, String value) {
        try {
            Os.setenv(name, value, true);
        } catch (ErrnoException ignored) {
        }
    }
}
