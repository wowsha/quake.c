package org.quakec.engine;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

/** Copies the player's pak files into the app's folder, then starts the game. */
public class LauncherActivity extends Activity {
    private static final int PICK = 1;
    private TextView status;
    private Button play;

    private File gameDir() {
        File dir = new File(getExternalFilesDir(null), "id1");
        dir.mkdirs();
        return dir;
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setGravity(Gravity.CENTER);
        column.setPadding(48, 48, 48, 48);
        status = new TextView(this);
        status.setGravity(Gravity.CENTER);
        play = new Button(this);
        play.setText("Play");
        play.setOnClickListener(v -> startGame());
        Button add = new Button(this);
        add.setText("Add game files (pak0.pak, pak1.pak)");
        add.setOnClickListener(v -> {
            Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            startActivityForResult(pick, PICK);
        });
        column.addView(status);
        column.addView(play);
        column.addView(add);
        CheckBox updates = new CheckBox(this);
        updates.setText("Check for updates");
        SharedPreferences settings = getPreferences(MODE_PRIVATE);
        updates.setChecked(settings.getBoolean("update_check", true));
        updates.setOnCheckedChangeListener((v, on) -> settings.edit().putBoolean("update_check", on).apply());
        column.addView(updates, new LinearLayout.LayoutParams(-2, -2));
        setContentView(column);
        refresh("");
        if (updates.isChecked())
            Updater.check(this, busy -> play.setEnabled(!busy && haveGame()),
                          text -> status.setText(text));
    }

    private boolean haveGame() {
        return new File(gameDir(), "pak0.pak").exists();
    }

    private void refresh(String note) {
        boolean ready = haveGame();
        play.setEnabled(ready);
        status.setText(note + (ready ? "Ready to play."
                : "Add pak0.pak from Quake (the free shareware works) or from LibreQuake."));
    }

    private void startGame() {
        startActivity(new Intent(this, GameActivity.class));
        finish();
    }

    private String nameOf(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME },
                                                   null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0).toLowerCase(Locale.ROOT);
        }
        return "";
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request != PICK || result != RESULT_OK || data == null) return;
        ClipData clip = data.getClipData();
        int count = clip != null ? clip.getItemCount() : 1;
        Uri[] uris = new Uri[count];
        for (int i = 0; i < count; i++) uris[i] = clip != null ? clip.getItemAt(i).getUri() : data.getData();
        play.setEnabled(false);
        status.setText("Copying...");
        new Thread(() -> {
            String note = "";
            for (Uri uri : uris) {
                String name = nameOf(uri);
                if (!name.matches("pak[0-9]\\.pak")) {
                    note += "Skipped " + name + ": not a pak file.\n";
                    continue;
                }
                // copy beside, then rename, so an interrupted copy leaves nothing half done
                File part = new File(gameDir(), name + ".part");
                try (InputStream in = getContentResolver().openInputStream(uri);
                     OutputStream out = new FileOutputStream(part)) {
                    byte[] buffer = new byte[65536];
                    for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                    if (!part.renameTo(new File(gameDir(), name))) throw new IOException("rename failed");
                } catch (IOException e) {
                    part.delete();
                    note += "Could not copy " + name + ".\n";
                }
            }
            final String done = note;
            runOnUiThread(() -> refresh(done));
        }).start();
    }
}
