package org.opentony.app;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.database.Cursor;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/** Starts the game if its files are here; otherwise copies them from a folder the player picks. */
public class LauncherActivity extends Activity {
    private TextView text;
    private Button button;

    private File data() {
        return new File(getExternalFilesDir(null), "data");
    }

    private static boolean hasGame(File dir) {
        return new File(dir, "ALL.PKR").isFile() && new File(dir, "thawk2_static.img").isFile();
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (hasGame(data())) {
            play();
            return;
        }
        text = new TextView(this);
        text.setText("This port needs your own copy of the game, prepared on a PC.\n"
                + "Copy the prepared data folder (ALL.PKR, thawk2_static.img, data, Music, med)\n"
                + "to this device, then pick it.");
        text.setGravity(Gravity.CENTER);
        button = new Button(this);
        button.setText("Pick data folder");
        button.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), 1));
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER);
        box.addView(text);
        box.addView(button, new LinearLayout.LayoutParams(-2, -2));
        setContentView(box);
    }

    // the game leaves Pause and the camera unbound on a pad: s.ini, made on the first start, binds Start and Back
    private void play() {
        File config = new File(getExternalFilesDir(null), "config"), ini = new File(config, "s.ini");
        if (!ini.exists()) {
            config.mkdirs();
            try (InputStream in = getAssets().open("s.ini.default"); OutputStream out = new FileOutputStream(ini)) {
                pipe(in, out);
            } catch (IOException e) {
                android.util.Log.w("opentony", "s.ini: " + e);
            }
        }
        startActivity(new Intent(this, GameActivity.class));
        finish();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent picked) {
        if (result != RESULT_OK || picked == null) return;
        Uri tree = picked.getData();
        button.setEnabled(false);
        text.setText("Copying (about 800 MB)...");
        new Thread(() -> {
            String error = null;
            try {
                // copied aside and renamed when whole: an interrupted copy is not taken for the game
                File to = data(), part = new File(to.getPath() + ".part");
                delete(part);
                part.mkdirs();
                copy(tree, DocumentsContract.getTreeDocumentId(tree), part);
                if (hasGame(part)) {
                    delete(to);
                    if (!part.renameTo(to)) throw new IOException("cannot rename " + part);
                }
            } catch (Exception e) {
                error = e.toString();
            }
            String failed = error;
            runOnUiThread(() -> {
                if (failed == null && hasGame(data())) {
                    play();
                    return;
                }
                text.setText(failed != null ? "Copy failed: " + failed : "No ALL.PKR and thawk2_static.img there.");
                button.setEnabled(true);
            });
        }).start();
    }

    private static void delete(File f) {
        File[] inside = f.listFiles();
        if (inside != null) for (File g : inside) delete(g);
        f.delete();
    }

    private static void pipe(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[1 << 16];
        for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
    }

    private void copy(Uri tree, String id, File to) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        String[] columns = { Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE };
        try (Cursor c = getContentResolver().query(children, columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                String name = c.getString(1);
                if (name.contains("/") || name.equals("..") || name.equals(".")) continue;
                File out = new File(to, name);
                if (Document.MIME_TYPE_DIR.equals(c.getString(2))) {
                    out.mkdirs();
                    copy(tree, c.getString(0), out);
                    continue;
                }
                Uri file = DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0));
                try (InputStream in = getContentResolver().openInputStream(file); OutputStream os = new FileOutputStream(out)) {
                    pipe(in, os);
                }
            }
        }
    }
}
