package com.racas.black;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

// The settings to a zip the player saves where Android's file picker lets them (Downloads, a cloud drive), and back
// from one: black.toml (the game's options, cheats and keys), android.toml (the app's) and layout.toml (the touch
// controls). A restore takes those three names alone, whatever else the zip holds, and restarts the app, which reads
// them only as it starts; the process ends without its own shutdown, so nothing saves the old ones over them.
final class SettingsBackup {
    static final int BACKUP = 0x8A12, RESTORE = 0x8A13;
    private static final String TAG = "BlackSettings";
    private static final List<String> FILES = Arrays.asList("black.toml", "android.toml", "layout.toml");
    private static final int MAX_FILE = 1 << 20;  // a settings file is a few KB: anything bigger is no backup of ours

    private SettingsBackup() {
    }

    static boolean handles(int request) {
        return request == BACKUP || request == RESTORE;
    }

    static void backup(Activity a) {
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("application/zip");
        String day = new SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(new Date());
        i.putExtra(Intent.EXTRA_TITLE, "black-settings-" + day + ".zip");
        start(a, i, BACKUP);
    }

    static void restore(Activity a) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");  // phones often know no type for .zip
        start(a, i, RESTORE);
    }

    private static void start(Activity a, Intent i, int request) {
        try {
            a.startActivityForResult(i, request);
        } catch (ActivityNotFoundException e) {
            message(a, "Settings", "This phone has no file picker to choose the backup with.", null);
        }
    }

    static void result(Activity a, int request, int resultCode, Intent data) {
        Uri uri = resultCode == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) return;  // the picker was closed
        if (request == BACKUP) write(a, uri);
        else confirmRestore(a, uri);
    }

    private static File dir(Activity a) {
        return a.getExternalFilesDir(null);
    }

    private static void write(Activity a, Uri uri) {
        int written = 0;
        try (OutputStream raw = a.getContentResolver().openOutputStream(uri, "w")) {
            if (raw == null) throw new java.io.IOException("no stream");
            try (ZipOutputStream zip = new ZipOutputStream(raw)) {
                byte[] buffer = new byte[64 << 10];
                for (String name : FILES) {
                    File f = new File(dir(a), name);
                    if (!f.isFile()) continue;
                    zip.putNextEntry(new ZipEntry(name));
                    try (InputStream in = new FileInputStream(f)) {
                        for (int n; (n = in.read(buffer)) > 0; ) zip.write(buffer, 0, n);
                    }
                    zip.closeEntry();
                    written++;
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "backup", e);
            message(a, "Back up settings", "The backup could not be written: " + e.getMessage(), null);
            return;
        }
        message(a, "Back up settings", written == 0 ? "There are no settings to back up yet."
                : "The settings were saved (" + written + " files).", null);
    }

    private static void confirmRestore(Activity a, Uri uri) {
        Map<String, byte[]> found;
        try {
            found = read(a, uri);
        } catch (Exception e) {
            Log.e(TAG, "restore", e);
            message(a, "Restore settings", "That file is not a settings backup.", null);
            return;
        }
        if (found.isEmpty()) {
            message(a, "Restore settings", "That file holds none of the settings files.", null);
            return;
        }
        new AlertDialog.Builder(a)
                .setTitle("Restore settings")
                .setMessage("The current settings are replaced by the backup's (" + found.size()
                        + " files) and the game restarts. Progress in a level that is not saved is lost.")
                .setPositiveButton("Restore", (d, w) -> apply(a, found))
                .setNegativeButton("Cancel", null)
                .show();
    }

    // the three settings files of the zip, by their own names only: no folders, nothing else
    private static Map<String, byte[]> read(Activity a, Uri uri) throws Exception {
        Map<String, byte[]> out = new HashMap<>();
        try (InputStream raw = a.getContentResolver().openInputStream(uri)) {
            if (raw == null) throw new java.io.IOException("no stream");
            try (ZipInputStream zip = new ZipInputStream(raw)) {
                byte[] buffer = new byte[64 << 10];
                for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
                    if (e.isDirectory() || !FILES.contains(e.getName())) continue;
                    ByteArrayOutputStream bytes = new ByteArrayOutputStream();
                    for (int n; (n = zip.read(buffer)) > 0; ) {
                        bytes.write(buffer, 0, n);
                        if (bytes.size() > MAX_FILE) throw new java.io.IOException(e.getName() + " is too big");
                    }
                    out.put(e.getName(), bytes.toByteArray());
                }
            }
        }
        return out;
    }

    // each file written beside its place and then moved over it, so a failed write leaves the old one whole
    private static void apply(Activity a, Map<String, byte[]> found) {
        try {
            for (Map.Entry<String, byte[]> e : found.entrySet()) {
                File to = new File(dir(a), e.getKey()), part = new File(dir(a), e.getKey() + ".part");
                try (FileOutputStream out = new FileOutputStream(part)) {
                    out.write(e.getValue());
                    out.getFD().sync();
                }
                if (!part.renameTo(to)) {
                    to.delete();
                    if (!part.renameTo(to)) throw new java.io.IOException("cannot replace " + e.getKey());
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "apply", e);
            message(a, "Restore settings", "The settings could not be restored: " + e.getMessage(), null);
            return;
        }
        restart(a);
    }

    private static void restart(Activity a) {
        Intent launch = a.getPackageManager().getLaunchIntentForPackage(a.getPackageName());
        if (launch != null && launch.getComponent() != null)
            a.startActivity(Intent.makeRestartActivityTask(launch.getComponent()));
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    private static void message(Activity a, String title, String text, Runnable then) {
        new AlertDialog.Builder(a)
                .setTitle(title)
                .setMessage(text)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    if (then != null) then.run();
                })
                .setCancelable(then == null)
                .show();
    }
}
