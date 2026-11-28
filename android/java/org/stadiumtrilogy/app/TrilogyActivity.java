// SPDX-License-Identifier: GPL-3.0-only
package org.stadiumtrilogy.app;

import android.content.ContentResolver;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.view.View;
import android.view.ViewGroup;
import android.widget.RelativeLayout;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * The trilogy's menu: SDL's activity running the trilogy's program (libtrilogy.so: the menu and all three games, the same C program as on the
 * desktop), and the few things only Java can do for it on Android:
 *   launchGame       the chosen game's screen (its touch controls and file picker), in a process of its own, running the game from libtrilogy.so
 *                    (--game <id>), started for a result; the
 *                    launcher learns it has ended through nativeGameEnded. A result of RESULT_FIRST_USER asks for the game to be started again (Restart).
 *   importGameFiles  the system's folder picker; the N64 game files, the Game Boy games and their saves found in the chosen folder are copied into the
 *                    app's own roms folder (scoped storage keeps the player's files out of the games' reach otherwise). Saves already in the app are
 *                    never replaced: they are the live ones.
 *   selectSaveFolder chooses a persistent external folder (via SAF) for Stadium 0/1/2 and Game Boy saves, syncing two-way immediately, before each
 *                    game launch (pulling newer external saves), and after each game exits (pushing updated saves back in place).
 *   exportSaves      legacy manual export into "Pokemon Stadium Trilogy saves" in a chosen folder.
 */
public class TrilogyActivity extends SDLActivity {
    private static final int REQ_GAME = 7700, REQ_IMPORT = 7701, REQ_EXPORT = 7702, REQ_SAVE_DIR = 7703;
    private static final String EXPORT_FOLDER = "Pokemon Stadium Trilogy saves";
    private static final String PREFS_NAME = "trilogy_prefs";
    private static final String KEY_SAVE_URI = "save_tree_uri";
    private static final String KEY_SAVE_LABEL = "save_tree_label";

    static native void nativeGameEnded(int restart);
    static native void nativeImportDone(int count, String message);
    static native void nativeTouchMask(int mask);
    static native void nativeSaveFolderChanged(String label);

    private String importDest, exportSrc, saveDataRoot;
    private volatile long gameStartMs;
    private MenuTouchOverlay overlay;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        File ext = getExternalFilesDir(null);
        saveDataRoot = (ext != null ? ext : getFilesDir()).getAbsolutePath();
        overlay = new MenuTouchOverlay(this);
        if (mLayout != null) {
            mLayout.addView(overlay, new RelativeLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    @Override
    protected void onPause() {
        if (overlay != null) overlay.release();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (overlay != null) overlay.shutdown();
        super.onDestroy();
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "trilogy" };
    }

    @Override
    protected String[] getArguments() {
        return new String[] { "--libdir", getApplicationInfo().nativeLibraryDir };
    }

    // ---- the screen -----------------------------------------------------------------------------------------------------------------------------------
    /** Full screen again whenever the menu comes back. SDL hides the system bars only when its window is made; a game's screen in front of the menu
     *  brings them back, and a change made while that screen is still closing does not stay: so again once the menu has the screen to itself. */
    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus) return;
        final View decor = getWindow().getDecorView();
        immersive();
        decor.postDelayed(new Runnable() { @Override public void run() { immersive(); } }, 400);
        decor.postDelayed(new Runnable() { @Override public void run() { immersive(); } }, 1500);
    }

    @SuppressWarnings("deprecation")
    private void immersive() {
        android.view.Window w = getWindow();
        w.addFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        if (android.os.Build.VERSION.SDK_INT >= 30) {
            android.view.WindowInsetsController c = w.getInsetsController();
            if (c != null) {
                c.hide(android.view.WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        }
        w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    // ---- the games ------------------------------------------------------------------------------------------------------------------------------------
    public void launchGame(final String id, final String[] args) {
        new Thread(new Runnable() {
            @Override public void run() {
                Uri tree = getSavedTreeUri();
                if (tree != null && saveDataRoot != null) {
                    try {
                        syncSaveTree(tree, new File(saveDataRoot), true, false, 0L);
                    } catch (Exception ignored) {
                    }
                }
                gameStartMs = System.currentTimeMillis() - 2000L;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        Class<?> game;
                        if ("kyujo".equals(id) || "kyujo_rev1".equals(id) || "kyujo_rev2".equals(id)) game = org.kyujo.app.GameActivity.class;
                        else if ("kyujo0".equals(id)) game = org.kyujo0.app.GameActivity.class;
                        else game = org.kyujo2.game.Game.class;
                        Intent i = new Intent(TrilogyActivity.this, game);
                        // the game runs from this app's own library (libtrilogy.so holds all three): --game names it
                        String[] full = new String[args.length + 2];
                        full[0] = "--game";
                        full[1] = id;
                        System.arraycopy(args, 0, full, 2, args.length);
                        i.putExtra("trilogyArgs", full);
                        startActivityForResult(i, REQ_GAME);
                    }
                });
            }
        }, "trilogy-launch").start();
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        if (code == REQ_GAME) {
            final int restart = result == RESULT_FIRST_USER ? 1 : 0;
            final Uri tree = getSavedTreeUri();
            if (tree != null && saveDataRoot != null) {
                final long since = gameStartMs;
                new Thread(new Runnable() {
                    @Override public void run() {
                        try {
                            syncSaveTree(tree, new File(saveDataRoot), false, true, since);
                        } catch (Exception ignored) {
                        }
                        nativeGameEnded(restart);
                    }
                }, "trilogy-save-push").start();
            } else {
                nativeGameEnded(restart);
            }
            return;
        }
        if (code == REQ_IMPORT || code == REQ_EXPORT || code == REQ_SAVE_DIR) {
            if (result != RESULT_OK || data == null || data.getData() == null) {
                nativeImportDone(0, "");
                return;
            }
            final Uri tree = data.getData();
            try {
                getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            } catch (SecurityException e) {
                // a read-only grant is enough for importing
            }
            final int req = code;
            new Thread(new Runnable() {
                @Override public void run() {
                    if (req == REQ_IMPORT) importTree(tree);
                    else if (req == REQ_EXPORT) exportTree(tree);
                    else finishSelectSaveFolder(tree);
                }
            }, "trilogy-files").start();
            return;
        }
        super.onActivityResult(code, result, data);
    }

    // ---- persistent external save folder (SAF two-way sync) -------------------------------------------------------------------------------------------
    public void setSaveDataRoot(final String dataRoot) {
        if (dataRoot != null && !dataRoot.isEmpty()) saveDataRoot = dataRoot;
        String label = getSaveFolderLabel();
        if (label != null && !label.isEmpty()) nativeSaveFolderChanged(label);
    }

    public String getSaveFolderLabel() {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        return prefs.getString(KEY_SAVE_LABEL, "");
    }

    private Uri getSavedTreeUri() {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        String s = prefs.getString(KEY_SAVE_URI, "");
        return (s != null && !s.isEmpty()) ? Uri.parse(s) : null;
    }

    private static String treeDisplayLabel(Uri tree) {
        try {
            String docId = DocumentsContract.getTreeDocumentId(tree);
            if (docId != null && !docId.isEmpty()) {
                int colon = docId.indexOf(':');
                String rel = colon >= 0 ? docId.substring(colon + 1) : docId;
                if (rel.isEmpty()) return "Storage root";
                return rel;
            }
        } catch (Exception ignored) {
        }
        return "Custom folder";
    }

    public void selectSaveFolder(final String dataRoot) {
        if (dataRoot != null && !dataRoot.isEmpty()) saveDataRoot = dataRoot;
        runOnUiThread(new Runnable() {
            @Override public void run() {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
                try {
                    startActivityForResult(i, REQ_SAVE_DIR);
                } catch (Exception e) {
                    nativeImportDone(0, "This device has no folder picker.");
                }
            }
        });
    }

    private void finishSelectSaveFolder(Uri tree) {
        String label = treeDisplayLabel(tree);
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        prefs.edit().putString(KEY_SAVE_URI, tree.toString()).putString(KEY_SAVE_LABEL, label).apply();
        nativeSaveFolderChanged(label);
        String msg;
        try {
            int[] counts = syncSaveTree(tree, new File(saveDataRoot), true, true, 0L);
            msg = "Stadium saves folder set to \"" + label + "\".\n"
                    + "Synced now: " + counts[0] + " imported, " + counts[1] + " exported.\n\n"
                    + "Saves will automatically sync with this folder before and after every game.";
        } catch (Exception e) {
            msg = "Save folder set to \"" + label + "\", but syncing failed: " + e.getMessage();
        }
        final String toastMsg = "Save folder: " + label;
        runOnUiThread(new Runnable() {
            @Override public void run() { Toast.makeText(TrilogyActivity.this, toastMsg, Toast.LENGTH_LONG).show(); }
        });
        nativeImportDone(0, msg);
    }

    private static class DocEntry {
        final String id;
        final String name;
        final String mime;
        final long mtime;
        final long size;
        DocEntry(String id, String name, String mime, long mtime, long size) {
            this.id = id; this.name = name; this.mime = mime; this.mtime = mtime; this.size = size;
        }
        boolean isDir() { return DocumentsContract.Document.MIME_TYPE_DIR.equals(mime); }
    }

    private Map<String, DocEntry> listChildren(ContentResolver cr, Uri tree, String parentDocId) {
        Map<String, DocEntry> out = new HashMap<String, DocEntry>();
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parentDocId);
        String[] cols = {
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_LAST_MODIFIED,
            DocumentsContract.Document.COLUMN_SIZE
        };
        Cursor c = cr.query(children, cols, null, null, null);
        if (c == null) return out;
        try {
            while (c.moveToNext()) {
                String id = c.getString(0), name = c.getString(1), mime = c.getString(2);
                long mtime = c.isNull(3) ? 0L : c.getLong(3);
                long size = c.isNull(4) ? 0L : c.getLong(4);
                if (name != null) out.put(name, new DocEntry(id, name, mime, mtime, size));
            }
        } finally {
            c.close();
        }
        return out;
    }

    private String ensureSubdir(ContentResolver cr, Uri tree, String parentDocId, Map<String, DocEntry> cache, String name) throws Exception {
        DocEntry existing = cache.get(name);
        if (existing != null && existing.isDir()) return existing.id;
        Uri parent = DocumentsContract.buildDocumentUriUsingTree(tree, parentDocId);
        Uri created = DocumentsContract.createDocument(cr, parent, DocumentsContract.Document.MIME_TYPE_DIR, name);
        if (created == null) return null;
        String id = DocumentsContract.getDocumentId(created);
        cache.put(name, new DocEntry(id, name, DocumentsContract.Document.MIME_TYPE_DIR, 0L, 0L));
        return id;
    }

    private void pullDocToFile(ContentResolver cr, Uri tree, DocEntry doc, File local) throws Exception {
        File parent = local.getParentFile();
        if (parent != null) //noinspection ResultOfMethodCallIgnored
            parent.mkdirs();
        Uri uri = DocumentsContract.buildDocumentUriUsingTree(tree, doc.id);
        InputStream in = cr.openInputStream(uri);
        if (in == null) return;
        File tmp = new File(local.getAbsolutePath() + ".sync.tmp");
        copy(in, new FileOutputStream(tmp));
        if (local.exists()) //noinspection ResultOfMethodCallIgnored
            local.delete();
        //noinspection ResultOfMethodCallIgnored
        tmp.renameTo(local);
        if (doc.mtime > 0L) //noinspection ResultOfMethodCallIgnored
            local.setLastModified(doc.mtime);
    }

    private void pushFileToDoc(ContentResolver cr, Uri tree, String parentDocId, Map<String, DocEntry> cache, String name, File local) throws Exception {
        DocEntry existing = cache.get(name);
        Uri docUri;
        if (existing != null && !existing.isDir()) {
            docUri = DocumentsContract.buildDocumentUriUsingTree(tree, existing.id);
        } else {
            Uri parent = DocumentsContract.buildDocumentUriUsingTree(tree, parentDocId);
            docUri = DocumentsContract.createDocument(cr, parent, "application/octet-stream", name);
            if (docUri == null) return;
            cache.put(name, new DocEntry(DocumentsContract.getDocumentId(docUri), name, "application/octet-stream", local.lastModified(), local.length()));
        }
        OutputStream out = cr.openOutputStream(docUri, "wt");
        if (out == null) out = cr.openOutputStream(docUri);
        if (out == null) return;
        copy(new FileInputStream(local), out);
    }

    /** Two-way sync for a single save file. Returns +1 in counts[0] if pulled, +1 in counts[1] if pushed. */
    private void syncOneFile(ContentResolver cr, Uri tree, String subDocId, Map<String, DocEntry> subMap,
                             Map<String, DocEntry> rootMap, String docName, File local,
                             boolean allowPull, boolean allowPush, long pushSinceMs, int[] counts) throws Exception {
        DocEntry remote = subMap != null ? subMap.get(docName) : null;
        boolean remoteInSub = remote != null && !remote.isDir();
        if (!remoteInSub && rootMap != null) {
            DocEntry flat = rootMap.get(docName);
            if (flat != null && !flat.isDir()) remote = flat;
        }
        boolean hasRemote = remote != null && !remote.isDir() && remote.size > 0;
        boolean hasLocal = local.isFile() && local.length() > 0;

        if (allowPull && hasRemote) {
            if (!hasLocal || remote.mtime > local.lastModified() + 2000L) {
                pullDocToFile(cr, tree, remote, local);
                counts[0]++;
                return;
            }
        }
        if (allowPush && hasLocal) {
            boolean modifiedDuringGame = pushSinceMs > 0L && local.lastModified() >= pushSinceMs;
            boolean newerThanRemote = !hasRemote || local.lastModified() > remote.mtime + 2000L;
            if (modifiedDuringGame || (pushSinceMs == 0L && newerThanRemote) || !hasRemote) {
                if (subDocId != null && subMap != null) {
                    pushFileToDoc(cr, tree, subDocId, subMap, docName, local);
                    counts[1]++;
                }
            }
        }
    }

    private int[] syncSaveTree(Uri tree, File dataRoot, boolean allowPull, boolean allowPush, long pushSinceMs) throws Exception {
        int[] counts = new int[] { 0, 0 };
        ContentResolver cr = getContentResolver();
        String rootDocId = DocumentsContract.getTreeDocumentId(tree);
        Map<String, DocEntry> rootMap = listChildren(cr, tree, rootDocId);

        // Stadium 0 (kyujo0/kyujo0.sav), Stadium 1 (kyujo/kyujo.sav), Stadium 2 (kyujo2/stadium2-us.bin)
        String[][] stadiumSaves = {
            { "kyujo0", "kyujo0.sav", "saves/kyujo0/kyujo0.sav" },
            { "kyujo",  "kyujo.sav",  "saves/kyujo/kyujo.sav" },
            { "kyujo2", "stadium2-us.bin", "saves/kyujo2/saves/stadium2-us.bin" },
        };
        for (String[] entry : stadiumSaves) {
            String subName = entry[0], fileName = entry[1], localRel = entry[2];
            File local = new File(dataRoot, localRel);
            DocEntry subEntry = rootMap.get(subName);
            String subId = (subEntry != null && subEntry.isDir()) ? subEntry.id : null;
            if (subId == null && allowPush && local.isFile() && local.length() > 0) {
                subId = ensureSubdir(cr, tree, rootDocId, rootMap, subName);
            }
            Map<String, DocEntry> subMap = subId != null ? listChildren(cr, tree, subId) : null;
            // Also check kyujo2/saves/stadium2-us.bin if user copied a desktop/Switch saves folder directly
            if ("kyujo2".equals(subName) && subMap != null && !subMap.containsKey(fileName)) {
                DocEntry nested = subMap.get("saves");
                if (nested != null && nested.isDir()) {
                    Map<String, DocEntry> nestedMap = listChildren(cr, tree, nested.id);
                    if (nestedMap.containsKey(fileName)) {
                        subId = nested.id;
                        subMap = nestedMap;
                    }
                }
            }
            syncOneFile(cr, tree, subId, subMap, rootMap, fileName, local, allowPull, allowPush, pushSinceMs, counts);
        }

        // Shared Game Boy saves (.sav / .srm) in the chosen folder root <-> dataRoot/roms/
        File romsDir = new File(dataRoot, "roms");
        if (allowPull) {
            for (DocEntry doc : rootMap.values()) {
                if (doc.isDir() || doc.size <= 0 || doc.size > (256L << 10)) continue;
                String e = ext(doc.name);
                if (!e.equals("sav") && !e.equals("srm")) continue;
                if (doc.name.equalsIgnoreCase("kyujo.sav") || doc.name.equalsIgnoreCase("kyujo0.sav")) continue;
                File local = new File(romsDir, doc.name);
                if (!local.isFile() || doc.mtime > local.lastModified() + 2000L) {
                    pullDocToFile(cr, tree, doc, local);
                    counts[0]++;
                }
            }
        }
        if (allowPush && romsDir.isDirectory()) {
            File[] romFiles = romsDir.listFiles();
            if (romFiles != null) {
                for (File f : romFiles) {
                    if (!f.isFile() || f.length() <= 0 || f.length() > (256L << 10)) continue;
                    String e = ext(f.getName());
                    if (!e.equals("sav") && !e.equals("srm")) continue;
                    DocEntry remote = rootMap.get(f.getName());
                    boolean hasRemote = remote != null && !remote.isDir();
                    boolean modifiedDuringGame = pushSinceMs > 0L && f.lastModified() >= pushSinceMs;
                    boolean newerThanRemote = !hasRemote || f.lastModified() > remote.mtime + 2000L;
                    if (modifiedDuringGame || (pushSinceMs == 0L && newerThanRemote) || !hasRemote) {
                        pushFileToDoc(cr, tree, rootDocId, rootMap, f.getName(), f);
                        counts[1]++;
                    }
                }
            }
        }
        return counts;
    }

    // ---- importing the game files --------------------------------------------------------------------------------------------------------------------
    public void importGameFiles(final String dest) {
        importDest = dest;
        runOnUiThread(new Runnable() {
            @Override public void run() {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
                try {
                    startActivityForResult(i, REQ_IMPORT);
                } catch (Exception e) {
                    nativeImportDone(0, "This device has no folder picker.");
                }
            }
        });
    }

    private static String ext(String name) {
        int dot = name.lastIndexOf('.');
        return dot < 0 ? "" : name.substring(dot + 1).toLowerCase(Locale.ROOT);
    }

    private static boolean wanted(String name, long size) {
        String e = ext(name);
        if (e.equals("z64") || e.equals("n64") || e.equals("v64")) return size == 16L << 20 || size == 32L << 20 || size == 64L << 20;
        if (e.equals("gb") || e.equals("gbc")) return size > 0 && size <= 8L << 20;
        if (e.equals("sav") || e.equals("srm")) return size > 0 && size <= 256L << 10;
        return false;
    }

    private int copied, found;

    private void importTree(Uri tree) {
        copied = 0; found = 0;
        File dest = new File(importDest);
        //noinspection ResultOfMethodCallIgnored
        dest.mkdirs();
        String message;
        try {
            walk(tree, DocumentsContract.getTreeDocumentId(tree), dest, 0);
            message = found == 0 ? "No N64 or Game Boy game files were found in that folder." : "";
        } catch (Exception e) {
            message = "The files could not be read: " + e.getMessage();
        }
        final int games = found;
        nativeImportDone(games, message);
    }

    private void walk(Uri tree, String docId, File dest, int depth) throws Exception {
        ContentResolver cr = getContentResolver();
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        String[] cols = { DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                          DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE };
        Cursor c = cr.query(children, cols, null, null, null);
        if (c == null) return;
        try {
            while (c.moveToNext()) {
                String id = c.getString(0), name = c.getString(1), mime = c.getString(2);
                long size = c.isNull(3) ? 0 : c.getLong(3);
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    if (depth < 3) walk(tree, id, dest, depth + 1);
                    continue;
                }
                if (name == null || !wanted(name, size)) continue;
                String e = ext(name);
                boolean save = e.equals("sav") || e.equals("srm");
                if (!save) found++;
                File out = new File(dest, name);
                if (out.exists() && (save || out.length() == size)) continue;    // the app's saves are the live ones
                InputStream in = cr.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, id));
                if (in == null) continue;
                copy(in, new FileOutputStream(out));
                copied++;
            }
        } finally {
            c.close();
        }
    }

    private static void copy(InputStream in, OutputStream out) throws Exception {
        byte[] buf = new byte[1 << 16];
        try {
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        } finally {
            in.close();
            out.close();
        }
    }

    // ---- exporting the saves ----------------------------------------------------------------------------------------------------------------------------
    public void exportSaves(final String src) {
        exportSrc = src;
        runOnUiThread(new Runnable() {
            @Override public void run() {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                i.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
                try {
                    startActivityForResult(i, REQ_EXPORT);
                } catch (Exception e) {
                    nativeImportDone(0, "This device has no folder picker.");
                }
            }
        });
    }

    private void exportTree(Uri tree) {
        String message;
        try {
            ContentResolver cr = getContentResolver();
            Uri root = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
            Uri folder = DocumentsContract.createDocument(cr, root, DocumentsContract.Document.MIME_TYPE_DIR, EXPORT_FOLDER);
            int n = 0;
            File roms = new File(exportSrc, "roms");
            File[] gb = roms.listFiles();
            if (gb != null) for (File f : gb) {
                String e = ext(f.getName());
                if (f.isFile() && (e.equals("sav") || e.equals("srm") || e.equals("bak"))) n += put(cr, folder, f);
            }
            File saves = new File(exportSrc, "saves");
            File[] games = saves.listFiles();
            if (games != null) for (File g : games) {
                File[] files = g.listFiles();
                if (!g.isDirectory() || files == null) continue;
                Uri sub = DocumentsContract.createDocument(cr, folder, DocumentsContract.Document.MIME_TYPE_DIR, g.getName());
                for (File f : files) {
                    if (f.isFile() && f.length() < 4L << 20) n += put(cr, sub, f);    // not the 64 MB cartridge copy
                    else if (f.isDirectory() && "saves".equals(f.getName())) {
                        File[] nested = f.listFiles();
                        if (nested != null) for (File nf : nested) if (nf.isFile() && nf.length() < 4L << 20) n += put(cr, sub, nf);
                    }
                }
            }
            message = n + " files were copied into \"" + EXPORT_FOLDER + "\".";
        } catch (Exception e) {
            message = "The saves could not be copied: " + e.getMessage();
        }
        final String m = message;
        runOnUiThread(new Runnable() {
            @Override public void run() { Toast.makeText(TrilogyActivity.this, m, Toast.LENGTH_LONG).show(); }
        });
        nativeImportDone(0, m);
    }

    private int put(ContentResolver cr, Uri folder, File f) throws Exception {
        Uri doc = DocumentsContract.createDocument(cr, folder, "application/octet-stream", f.getName());
        if (doc == null) return 0;
        OutputStream out = cr.openOutputStream(doc);
        if (out == null) return 0;
        copy(new FileInputStream(f), out);
        return 1;
    }
}
