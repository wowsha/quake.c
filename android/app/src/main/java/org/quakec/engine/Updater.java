package org.quakec.engine;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.os.Build;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.function.Consumer;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Looks for a newer release on GitHub and, if the player agrees, hands its APK
 * to Android to install. Android only accepts it if it is signed with the same
 * key as the app already installed.
 */
final class Updater {
    private static final String REPO = "https://github.com/wowsha/quake.c";
    private static final String RELEASES = "https://api.github.com/repos/wowsha/quake.c/releases?per_page=20";
    private static final String ASSET = "quake.c-android.apk";

    /** `busy` is told when a download starts and ends, `status` what to show. */
    static void check(Activity activity, Consumer<Boolean> busy, Consumer<String> status) {
        String current;
        try {
            current = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).versionName;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return;
        }
        if (current == null || current.equals("dev")) return;   // not a release
        new Thread(() -> {
            String tag = newest(current);
            if (tag == null) return;
            activity.runOnUiThread(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                new AlertDialog.Builder(activity)
                        .setTitle("quake.c " + tag + " is available")
                        .setMessage("Do you want to update?")
                        .setPositiveButton("Update", (d, w) -> install(activity, tag, busy, status))
                        .setNegativeButton("Not now", null)
                        .show();
            });
        }).start();
    }

    private static HttpURLConnection open(String url) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setRequestProperty("User-Agent", "quake.c");
        if (c.getResponseCode() != 200 || !c.getURL().getProtocol().equals("https"))
            throw new IOException("could not fetch " + url);
        return c;
    }

    /** The newest release with an APK, or null if there is none newer (or no network). */
    private static String newest(String current) {
        try (InputStream in = open(RELEASES).getInputStream()) {
            ByteArrayOutputStream text = new ByteArrayOutputStream();
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) > 0; ) {
                text.write(buffer, 0, n);
                if (text.size() > 4 << 20) return null;
            }
            JSONArray releases = new JSONArray(text.toString("UTF-8"));
            String best = current;
            for (int i = 0; i < releases.length(); i++) {
                JSONObject release = releases.getJSONObject(i);
                String tag = release.getString("tag_name");
                if (release.optBoolean("draft") || !tag.matches("[0-9A-Za-z.+_-]+")) continue;
                // players on a finished version are not offered test versions
                if (tag.contains("-") && !current.contains("-")) continue;
                JSONArray assets = release.getJSONArray("assets");
                for (int k = 0; k < assets.length(); k++)
                    if (assets.getJSONObject(k).getString("name").equals(ASSET)
                            && Versions.compare(tag, best) > 0)
                        best = tag;
            }
            return best.equals(current) ? null : best;
        } catch (IOException | JSONException e) {
            return null;
        }
    }

    /** Downloads straight into an install session. */
    private static void install(Activity activity, String tag, Consumer<Boolean> busy, Consumer<String> status) {
        busy.accept(true);
        status.accept("Downloading " + tag + "...");
        new Thread(() -> {
            PackageInstaller installer = activity.getPackageManager().getPackageInstaller();
            PackageInstaller.SessionParams params =
                    new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(activity.getPackageName());
            int id = -1;
            String result;
            try {
                id = installer.createSession(params);
                try (PackageInstaller.Session session = installer.openSession(id)) {
                    try (InputStream in = open(REPO + "/releases/download/" + tag + "/" + ASSET).getInputStream();
                         OutputStream out = session.openWrite("quake.apk", 0, -1)) {
                        byte[] buffer = new byte[65536];
                        for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                        session.fsync(out);
                    }
                    Intent reply = new Intent(activity, InstallReceiver.class);
                    // the installer adds its answer to the intent, so it must be mutable
                    int flags = PendingIntent.FLAG_UPDATE_CURRENT
                            | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
                    session.commit(PendingIntent.getBroadcast(activity, id, reply, flags).getIntentSender());
                }
                result = "Installing " + tag + "...\n";
            } catch (IOException | SecurityException e) {
                if (id >= 0) {
                    try {
                        installer.abandonSession(id);
                    } catch (SecurityException ignored) {
                        // already gone
                    }
                }
                result = "The update did not work. Get it from the releases page.\n";
            }
            final String shown = result;
            activity.runOnUiThread(() -> {
                busy.accept(false);
                status.accept(shown);
            });
        }).start();
    }
}
