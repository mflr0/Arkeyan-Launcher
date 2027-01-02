package org.arkeyan.launcher;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;
import android.system.ErrnoException;
import android.system.Os;
import android.view.View;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLConnection;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;

import org.libsdl.app.SDLActivity;

// SDL's activity around the launcher, libmain.so (SDL static in it). StartActivity comes first: the storage access and
// the kit. The places the launcher needs reach it as environment variables, set before libmain.so starts. The built
// games are installed and started from here (androidapp::BeginInstall, StartGame), called from the launcher's threads.
public class LauncherActivity extends SDLActivity {
    // What RecompLauncher adds to its Play (docs/recomplauncher.md). RL_SESSION holds a key: never logged.
    static final String[] RECOMPLAUNCHER_EXTRAS = { "RECOMPLAUNCHER", "RL_SESSION" };
    private static final Set<String> cancelledDownloads = ConcurrentHashMap.newKeySet();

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
        for (String name : RECOMPLAUNCHER_EXTRAS)
            set(name, getIntent().getStringExtra(name));
        set("SDL_ORIENTATIONS", "LandscapeLeft LandscapeRight"); // SDL sets it, over the manifest's
        super.onCreate(state);
    }

    // Started again while it is open, by RecompLauncher (another session) or from its own icon (no extras). SDL copied the
    // environment at the start: the new values go in its copy.
    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        for (String name : RECOMPLAUNCHER_EXTRAS)
            nativeSetVariable(name, intent.getStringExtra(name));
    }

    private static native void nativeSetVariable(String name, String value); // android_app.cpp

    @Override
    protected void onResume() {
        super.onResume();
        InstallResult.resume(this);
    }

    // Back from another app (a game, the file picker, Home), SDL leaves the system bars shown over the window's top, where
    // the phone layout's Back is: hidden again, as SDL's fullscreen window has them.
    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus)
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    @Override
    protected void onPause() {
        InstallResult.pause(this);
        super.onPause();
    }

    public long installedVersion(String packageName) {
        try {
            return getPackageManager().getPackageInfo(packageName, 0).getLongVersionCode();
        } catch (PackageManager.NameNotFoundException e) {
            return -1;
        }
    }

    public long apkVersion(String path) {
        PackageInfo info = getPackageManager().getPackageArchiveInfo(path, 0);
        // Android's parser keeps the APK open until its objects are collected, and Android closes an app that has a file
        // open on an SD card being ejected.
        Runtime.getRuntime().gc();
        System.runFinalization();
        return info != null ? info.getLongVersionCode() : -1;
    }

    public int createInstallSession() {
        try {
            int id = getPackageManager().getPackageInstaller().createSession(
                new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL));
            InstallResult.forget(this, id);
            return id;
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("ArkeyanInstaller", "Couldn't create an install session", e);
            return -1;
        }
    }

    public boolean installApk(int id, String path) {
        PackageInstaller installer = getPackageManager().getPackageInstaller();
        try (PackageInstaller.Session session = installer.openSession(id)) {
            File apk = new File(path);
            try (InputStream in = new FileInputStream(apk);
                 OutputStream out = session.openWrite("game.apk", 0, apk.length())) {
                byte[] buffer = new byte[1 << 20];
                for (int n; (n = in.read(buffer)) > 0;)
                    out.write(buffer, 0, n);
                session.fsync(out);
            }
            session.commit(InstallResult.callback(this, id, true).getIntentSender());
            return true;
        } catch (IOException | RuntimeException e) {
            abandonInstall(id);
            InstallResult.record(this, id, InstallResult.FAILED, String.valueOf(e.getMessage()));
            return false;
        }
    }

    public int installStatus(int id) {
        return InstallResult.status(this, id);
    }

    public String installMessage(int id) {
        return InstallResult.message(this, id);
    }

    public void forgetInstall(int id) {
        InstallResult.forget(this, id);
        runOnUiThread(() -> InstallResult.discardConfirmation(id));
    }

    public void abandonInstall(int id) {
        try {
            getPackageManager().getPackageInstaller().abandonSession(id);
        } catch (RuntimeException e) {
            android.util.Log.d("ArkeyanInstaller", "Install session already closed: " + id);
        }
    }

    // Downloads url into path (androidapp::HttpGet; Android has no curl): "" when done, else why not. Android's client
    // follows a redirect only within the same scheme, so an https download never goes to plain http.
    public String httpGet(String url, String path, String agent) {
        cancelledDownloads.remove(path);
        URLConnection connection = null;
        try {
            connection = new URL(url).openConnection();
            connection.setConnectTimeout(15000);
            connection.setReadTimeout(60000);
            connection.setRequestProperty("User-Agent", agent);
            connection.setRequestProperty("Accept", "application/vnd.github+json");
            if (connection instanceof HttpURLConnection) {
                int code = ((HttpURLConnection) connection).getResponseCode();
                if (code / 100 != 2)
                    return "HTTP " + code;
            }
            try (InputStream in = connection.getInputStream(); OutputStream out = new FileOutputStream(path)) {
                byte[] buffer = new byte[1 << 16];
                for (int n; (n = in.read(buffer)) > 0;) {
                    if (cancelledDownloads.remove(path))
                        return "cancelled";
                    out.write(buffer, 0, n);
                }
            }
            return "";
        } catch (IOException | RuntimeException e) {
            return String.valueOf(e.getMessage());
        } finally {
            if (connection instanceof HttpURLConnection)
                ((HttpURLConnection) connection).disconnect();
        }
    }

    public void cancelHttpGet(String path) {
        cancelledDownloads.add(path);
    }

    // The game's StartActivity in a task of its own: a game that runs there is brought to the front instead.
    public boolean startGame(String packageName, String[] arguments, String[] environment, String exitFile) {
        Intent game = new Intent().setClassName(packageName, "org.arkeyan.game.StartActivity")
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            .putExtra("arguments", arguments)
            .putExtra("environment", environment)
            .putExtra("exit_file", exitFile);
        try {
            startActivity(game);
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    // Android's own prompt to remove a game's app (the launcher's Remove game).
    public boolean uninstallGame(String packageName) {
        try {
            startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + packageName))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    // The Files app on a folder of the shared storage (a file:// URI is refused since Android 7), from its document ID.
    // The system's own, which the disc picker belongs to: another file manager may not read the URI, and Android refuses to
    // let this app grant it.
    public boolean openFolder(String documentId) {
        Uri folder = DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", documentId);
        ComponentName picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).resolveActivity(getPackageManager());
        try {
            startActivity(new Intent(Intent.ACTION_VIEW)
                .setDataAndType(folder, DocumentsContract.Document.MIME_TYPE_DIR)
                .setPackage(picker != null ? picker.getPackageName() : null)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    // The SD cards and USB drives the games can go to, "<path>\t<name>" lines (androidapp::ParseVolumes). All files access
    // covers their root from Android 11; before, it can't be written to and the card is left out.
    public String volumes() {
        StringBuilder text = new StringBuilder();
        for (StorageVolume volume : getSystemService(StorageManager.class).getStorageVolumes()) {
            if (volume.isPrimary() || volume.getUuid() == null ||
                !Environment.MEDIA_MOUNTED.equals(volume.getState()))
                continue;
            File root = new File("/storage", volume.getUuid());
            if (root.canWrite())
                text.append(root.getPath()).append('\t').append(volume.getDescription(this)).append('\n');
        }
        return text.toString();
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    private static void set(String name, String value) {
        try {
            if (value != null)
                Os.setenv(name, value, true);
            else
                Os.unsetenv(name);
        } catch (ErrnoException ignored) {
        }
    }
}
