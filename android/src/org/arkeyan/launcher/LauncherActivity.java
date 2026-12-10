package org.arkeyan.launcher;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.system.ErrnoException;
import android.system.Os;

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
    private static final String INSTALLED = "org.arkeyan.launcher.INSTALLED";
    // installStatus(): the values androidapp::InstallStatus reads.
    private static final int INSTALL_WAITING = 0, INSTALL_DONE = 1, INSTALL_REFUSED = 2, INSTALL_FAILED = 3;
    private static volatile int installStatus = INSTALL_DONE;
    private static volatile String installMessage = "";
    private BroadcastReceiver installReceiver;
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
        set("SDL_ORIENTATIONS", "LandscapeLeft LandscapeRight"); // SDL sets it, over the manifest's
        super.onCreate(state);
        installReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
                if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                    Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                    if (confirm != null) {
                        confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                        startActivity(confirm);
                        return;
                    }
                }
                String message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
                installMessage = message != null ? message : "status " + status;
                installStatus = status == PackageInstaller.STATUS_SUCCESS ? INSTALL_DONE
                    : status == PackageInstaller.STATUS_FAILURE_ABORTED ? INSTALL_REFUSED : INSTALL_FAILED;
            }
        };
        IntentFilter filter = new IntentFilter(INSTALLED);
        if (Build.VERSION.SDK_INT >= 33)
            registerReceiver(installReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            registerReceiver(installReceiver, filter);
    }

    @Override
    protected void onDestroy() {
        if (installReceiver != null)
            unregisterReceiver(installReceiver);
        super.onDestroy();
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
        return info != null ? info.getLongVersionCode() : -1;
    }

    // A PackageInstaller session; its result comes to installReceiver, which first starts Android's prompt.
    public boolean installApk(String path) {
        installStatus = INSTALL_WAITING;
        installMessage = "";
        PackageInstaller installer = getPackageManager().getPackageInstaller();
        PackageInstaller.Session session = null;
        try {
            int id = installer.createSession(
                new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL));
            session = installer.openSession(id);
            File apk = new File(path);
            try (InputStream in = new FileInputStream(apk);
                 OutputStream out = session.openWrite("game.apk", 0, apk.length())) {
                byte[] buffer = new byte[1 << 20];
                for (int n; (n = in.read(buffer)) > 0;)
                    out.write(buffer, 0, n);
                session.fsync(out);
            }
            Intent result = new Intent(INSTALLED).setPackage(getPackageName());
            // Mutable: the installer adds the status to it.
            PendingIntent pending = PendingIntent.getBroadcast(this, id, result,
                PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0));
            session.commit(pending.getIntentSender());
            return true;
        } catch (IOException | RuntimeException e) {
            if (session != null)
                session.abandon();
            installMessage = String.valueOf(e.getMessage());
            installStatus = INSTALL_FAILED;
            return false;
        } finally {
            if (session != null)
                session.close();
        }
    }

    public int installStatus() {
        return installStatus;
    }

    public String installMessage() {
        return installMessage;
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
