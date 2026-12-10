package org.arkeyan.launcher;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInstaller;
import android.os.Build;
import android.os.SystemClock;
import android.util.Log;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

public final class InstallResult extends BroadcastReceiver {
    static final String SESSION = "arkeyanInstallSession";
    // Values read by androidapp::InstallStatus.
    static final int WAITING = 0, DONE = 1, REFUSED = 2, FAILED = 3, INTERRUPTED = 4;
    private static final Map<Integer, Long> missingSince = new ConcurrentHashMap<>();
    // Confirmation intents belong to this process. Android's terminal result is saved independently.
    private static final Map<Integer, Intent> confirmations = new LinkedHashMap<>();
    private static LauncherActivity foreground;

    @Override
    public void onReceive(Context context, Intent intent) {
        int id = intent.getIntExtra(SESSION, -1);
        if (id < 0)
            return;
        int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        Log.i("ArkeyanInstaller", "session " + id + " result " + status);
        if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
            if (confirm != null) {
                confirmations.put(id, confirm);
                showConfirmation();
                return;
            }
        }
        confirmations.remove(id);
        String message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
        record(context, id, status == PackageInstaller.STATUS_SUCCESS ? DONE
            : status == PackageInstaller.STATUS_FAILURE_ABORTED ? REFUSED : FAILED,
            message != null ? message : "status " + status);
    }

    static void resume(LauncherActivity activity) {
        foreground = activity;
        showConfirmation();
    }

    static void pause(LauncherActivity activity) {
        if (foreground == activity)
            foreground = null;
    }

    static void discardConfirmation(int id) {
        confirmations.remove(id);
    }

    private static void showConfirmation() {
        if (foreground == null || confirmations.isEmpty())
            return;
        var next = confirmations.entrySet().iterator();
        var entry = next.next();
        next.remove();
        try {
            foreground.startActivity(entry.getValue().addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (RuntimeException e) {
            record(foreground, entry.getKey(), FAILED, String.valueOf(e.getMessage()));
            foreground.abandonInstall(entry.getKey());
        }
    }

    static PendingIntent callback(Context context, int id, boolean create) {
        Intent result = new Intent(context, InstallResult.class).putExtra(SESSION, id);
        // PackageInstaller supplies the result as extras on the broadcast.
        int flags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
        flags |= create ? PendingIntent.FLAG_UPDATE_CURRENT : PendingIntent.FLAG_NO_CREATE;
        return PendingIntent.getBroadcast(context, id, result, flags);
    }

    private static SharedPreferences results(Context context) {
        return context.getSharedPreferences("apk-install-results", Context.MODE_PRIVATE);
    }

    static void record(Context context, int id, int status, String message) {
        // A restart before the launcher's next poll must still see the terminal result.
        results(context).edit().putInt("status." + id, status).putString("message." + id, message).commit();
    }

    static int status(Context context, int id) {
        if (id < 0)
            return FAILED;
        int result = results(context).getInt("status." + id, WAITING);
        if (result != WAITING)
            return result;
        PackageInstaller.SessionInfo info = context.getPackageManager().getPackageInstaller().getSessionInfo(id);
        if (info != null && (info.isSealed() ? callback(context, id, false) != null : info.isActive())) {
            missingSince.remove(id);
            return WAITING;
        }
        // The system can remove a completed session before the result broadcast reaches this process.
        long now = SystemClock.elapsedRealtime();
        long first = missingSince.computeIfAbsent(id, key -> now);
        return now - first < 3000 ? WAITING : INTERRUPTED;
    }

    static String message(Context context, int id) {
        return results(context).getString("message." + id, "session " + id);
    }

    static void forget(Context context, int id) {
        missingSince.remove(id);
        PendingIntent callback = callback(context, id, false);
        if (callback != null)
            callback.cancel();
        results(context).edit().remove("status." + id).remove("message." + id).apply();
    }
}
