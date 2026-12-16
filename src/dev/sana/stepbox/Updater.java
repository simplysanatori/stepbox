package dev.sana.stepbox;

import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.ConnectException;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Checks GitHub's latest release when Stepbox opens and offers it. Only platform calls:
 * HttpURLConnection, org.json, PackageManager and PackageInstaller. Nothing installs
 * without the user pressing Update and confirming Android's own prompt.
 */
final class Updater {
    static final String ACTION_STATUS = "dev.sana.stepbox.INSTALL_STATUS";
    private static final String API = "https://api.github.com/repos/simplysanatori/stepbox/releases/latest";
    private static final String ETAG = "updEtag", BODY = "updBody", SKIP = "updSkip";
    private static final long MAX_JSON = 1 << 20, MAX_APK = 64L << 20, MAX_SHA = 4096;
    private static final int OK = 0, UP_TO_DATE = 1, OFFLINE = 2, BUSY = 3, ERROR = 4;

    static final class Release {
        int result = ERROR;
        String tag, notes, apkUrl, shaUrl, why;
        long apkSize;
    }

    private final Main main;
    private final ExecutorService exec = Executors.newSingleThreadExecutor();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private Release pending, waitingPermission;
    private boolean checking, showing, downloading;
    private volatile boolean cancel;
    private AlertDialog progress;
    private ProgressBar bar;
    private TextView barText;

    Updater(Main main) { this.main = main; }

    private SharedPreferences prefs() { return main.getPreferences(Main.MODE_PRIVATE); }
    private File dir() { return new File(main.getCacheDir(), "update"); }
    boolean busy() { return downloading; }

    /** Emulator builds only: a local test server instead of GitHub. */
    void setOverride(String url) {
        if (BuildFlags.EMU) prefs().edit().putString("updUrl", url).remove(ETAG).remove(BODY).apply();
    }

    private String endpoint() {
        if (BuildFlags.EMU) {
            String o = prefs().getString("updUrl", null);
            if (o != null) return o;
        }
        return API;
    }

    private boolean allowed(URL u) {
        String host = u.getHost().toLowerCase(Locale.ROOT);
        if (BuildFlags.EMU) {
            String o = prefs().getString("updUrl", null);
            if (o != null) {
                try {
                    URL ov = new URL(o);
                    if (ov.getHost().equalsIgnoreCase(host) && ov.getProtocol().equals(u.getProtocol())) return true;
                } catch (IOException ignored) {
                }
            }
        }
        return "https".equals(u.getProtocol())
                && (host.equals("github.com") || host.equals("api.github.com") || host.endsWith(".githubusercontent.com"));
    }

    /** Old downloads and install sessions from an earlier run. */
    void cleanUp() {
        File[] fs = dir().listFiles();
        if (fs != null) for (File f : fs) f.delete();
        try {
            PackageInstaller pi = main.getPackageManager().getPackageInstaller();
            for (PackageInstaller.SessionInfo s : pi.getMySessions()) pi.abandonSession(s.getSessionId());
        } catch (Exception ignored) {
        }
    }

    // ---- checking ----

    void appOpened() {
        if (prefs().getBoolean(Settings.AUTO_UPDATE, true)) check(false);
    }

    void check(boolean manual) {
        if (checking || downloading) {
            if (manual) toast(downloading ? "An update is downloading." : "Checking…");
            return;
        }
        checking = true;
        exec.execute(() -> {
            Release r = fetchLatest();
            ui.post(() -> {
                checking = false;
                handle(r, manual);
            });
        });
    }

    private void handle(Release r, boolean manual) {
        switch (r.result) {
            case OK:
                if (!manual && r.tag.equals(prefs().getString(SKIP, null))) return;
                pending = r;
                maybeShow();
                break;
            case UP_TO_DATE:
                if (manual) toast("Stepbox is up to date (version " + main.settings.version() + ").");
                break;
            case OFFLINE:
                if (manual) toast("No connection.");
                break;
            case BUSY:
                if (manual) toast("GitHub is busy right now. Try again later.");
                break;
            default:
                if (manual) toast("Couldn't check for updates" + (r.why != null ? ": " + r.why : "."));
        }
    }

    private Release fetchLatest() {
        Release r = new Release();
        HttpURLConnection c = null;
        try {
            String etag = prefs().getString(ETAG, null), cached = prefs().getString(BODY, null);
            c = open(endpoint(), etag != null && cached != null ? etag : null);
            int code = c.getResponseCode();
            String body;
            if (code == 304 && cached != null) {
                body = cached;
            } else if (code == 200) {
                body = new String(read(c.getInputStream(), MAX_JSON), StandardCharsets.UTF_8);
                String tag = c.getHeaderField("ETag");
                if (tag != null) prefs().edit().putString(ETAG, tag).putString(BODY, body).apply();
            } else if (code == 404) {
                r.result = UP_TO_DATE;  // no release yet
                return r;
            } else if (code == 403 || code == 429) {
                r.result = BUSY;  // rate limited
                return r;
            } else {
                r.why = "the server answered " + code;
                return r;
            }
            JSONObject j = new JSONObject(body);
            if (j.optBoolean("draft") || j.optBoolean("prerelease")) {
                r.result = UP_TO_DATE;
                return r;
            }
            r.tag = j.getString("tag_name");
            r.notes = plain(j.optString("body", ""));
            JSONArray assets = j.optJSONArray("assets");
            for (int i = 0; assets != null && i < assets.length(); i++) {
                JSONObject a = assets.getJSONObject(i);
                String n = a.optString("name");
                if (n.equals("Stepbox.apk")) {
                    r.apkUrl = a.getString("browser_download_url");
                    r.apkSize = a.optLong("size", -1);
                } else if (n.equals("Stepbox.apk.sha256")) {
                    r.shaUrl = a.getString("browser_download_url");
                }
            }
            if (!newer(r.tag, main.settings.version())) {
                r.result = UP_TO_DATE;
                return r;
            }
            if (r.apkUrl == null || r.shaUrl == null) {
                r.why = "the release has no Stepbox.apk";
                return r;
            }
            r.result = OK;
        } catch (UnknownHostException | ConnectException | SocketTimeoutException e) {
            r.result = OFFLINE;
        } catch (Exception e) {
            android.util.Log.w("stepbox", "update check failed", e);
        } finally {
            if (c != null) c.disconnect();
        }
        return r;
    }

    /** Opens a GET, following redirects only to allowed hosts. */
    private HttpURLConnection open(String url, String etag) throws IOException {
        for (int hops = 0; hops < 5; hops++) {
            URL u = new URL(url);
            if (!allowed(u)) throw new IOException("host not allowed: " + u.getHost());
            HttpURLConnection c = (HttpURLConnection) u.openConnection();
            c.setInstanceFollowRedirects(false);
            c.setConnectTimeout(10000);
            c.setReadTimeout(20000);
            c.setUseCaches(false);
            c.setRequestProperty("User-Agent", "Stepbox");
            c.setRequestProperty("Accept", url.contains("api.github.com") || hops == 0 && etag != null
                    ? "application/vnd.github+json" : "*/*");
            if (etag != null) c.setRequestProperty("If-None-Match", etag);
            int code = c.getResponseCode();
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                String loc = c.getHeaderField("Location");
                c.disconnect();
                if (loc == null) throw new IOException("redirect without a location");
                url = new URL(u, loc).toString();
                etag = null;
                continue;
            }
            return c;
        }
        throw new IOException("too many redirects");
    }

    private static byte[] read(InputStream in, long max) throws IOException {
        try (InputStream s = in) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[8192];
            int n;
            while ((n = s.read(b)) > 0) {
                o.write(b, 0, n);
                if (o.size() > max) throw new IOException("response too large");
            }
            return o.toByteArray();
        }
    }

    /** v0.01 < v0.02 < v0.10 < v1.0: numbers compared part by part. */
    static boolean newer(String tag, String current) {
        int[] a = parts(tag), b = parts(current);
        for (int i = 0; i < Math.max(a.length, b.length); i++) {
            int x = i < a.length ? a[i] : 0, y = i < b.length ? b[i] : 0;
            if (x != y) return x > y;
        }
        return false;
    }

    private static int[] parts(String v) {
        String s = v == null ? "" : v.trim().replaceFirst("^[vV]", "");
        String[] p = s.split("\\.");
        int[] out = new int[p.length];
        for (int i = 0; i < p.length; i++) {
            String d = p[i].replaceFirst("^(\\d+).*$", "$1");
            try {
                out[i] = d.matches("\\d+") ? Integer.parseInt(d) : 0;
            } catch (NumberFormatException e) {
                out[i] = 0;
            }
        }
        return out;
    }

    /** Release notes as plain text. */
    static String plain(String md) {
        String s = md.replace("\r", "")
                .replaceAll("(?m)^#+\\s*", "")
                .replaceAll("\\[([^\\]]*)\\]\\([^)]*\\)", "$1")
                .replaceAll("(?m)^\\s*[-*]\\s+", "• ")
                .replace("**", "").replace("__", "").replace("`", "")
                .replaceAll("\n{3,}", "\n\n").trim();
        return s.length() > 2000 ? s.substring(0, 2000) + "…" : s;
    }

    // ---- offering ----

    /** Shows a found update once nothing is playing, recording or importing. */
    void maybeShow() {
        if (pending == null || showing || downloading || !main.isResumedNow() || !main.idle()) return;
        Release r = pending;
        showing = true;
        String v = r.tag.replaceFirst("^[vV]", "");
        main.settings.dialog()
                .setTitle("Stepbox " + v + " is available")
                .setMessage(r.notes.isEmpty() ? "A new version is ready." : r.notes)
                .setPositiveButton("Update", (d, w) -> startUpdate(r))
                .setNeutralButton("Skip this version", (d, w) -> prefs().edit().putString(SKIP, r.tag).apply())
                .setNegativeButton("Later", null)
                .setOnDismissListener(d -> showing = false)
                .show();
        pending = null;  // Later: asked again the next time Stepbox opens
    }

    private void startUpdate(Release r) {
        PackageManager pm = main.getPackageManager();
        if (!pm.canRequestPackageInstalls()) {
            main.settings.dialog().setTitle("Allow updates")
                    .setMessage("Android needs your OK before Stepbox can install its own update; the next screen has the switch.")
                    .setPositiveButton("Open settings", (d, w) -> {
                        waitingPermission = r;
                        main.startExternal(new Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                Uri.parse("package:" + main.getPackageName())));
                    })
                    .setNegativeButton("Cancel", null).show();
            return;
        }
        download(r);
    }

    /** Back from Android's settings screen. */
    void resumed() {
        if (waitingPermission == null) return;
        Release r = waitingPermission;
        waitingPermission = null;
        if (main.getPackageManager().canRequestPackageInstalls()) download(r);
        else toast("Update cancelled: Stepbox isn't allowed to install apps.");
    }

    // ---- downloading ----

    private void download(Release r) {
        long need = (r.apkSize > 0 ? r.apkSize : 20L << 20) * 2 + (10L << 20);
        if (r.apkSize > MAX_APK) {
            toast("The update is too large to be right, so it wasn't downloaded.");
            return;
        }
        File d = dir();
        d.mkdirs();
        if (d.getUsableSpace() < need) {
            main.settings.dialog().setTitle("Not enough space")
                    .setMessage("The update needs about " + (need >> 20) + " MB free. Free some space and try again.")
                    .setPositiveButton("OK", null).show();
            return;
        }
        downloading = true;
        cancel = false;
        showProgress();
        exec.execute(() -> {
            String err = null;
            File apk = new File(d, "Stepbox.apk");
            try {
                File[] old = d.listFiles();
                if (old != null) for (File f : old) f.delete();
                HttpURLConnection c = open(r.shaUrl, null);
                if (c.getResponseCode() != 200) throw new IOException("checksum " + c.getResponseCode());
                String sha = new String(read(c.getInputStream(), MAX_SHA), StandardCharsets.US_ASCII).trim();
                c.disconnect();
                if (!sha.matches("(?s)^[0-9a-fA-F]{64}(\\s.*)?$")) throw new IOException("bad checksum file");
                sha = sha.substring(0, 64).toLowerCase(Locale.ROOT);

                File part = new File(d, "Stepbox.apk.part");
                c = open(r.apkUrl, null);
                if (c.getResponseCode() != 200) throw new IOException("download " + c.getResponseCode());
                long len = c.getContentLengthLong(), expect = r.apkSize > 0 ? r.apkSize : len;
                if (expect > MAX_APK || len > MAX_APK) throw new IOException("too large");
                MessageDigest md = MessageDigest.getInstance("SHA-256");
                long got = 0;
                try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(part)) {
                    byte[] b = new byte[65536];
                    int n;
                    while ((n = in.read(b)) > 0) {
                        if (cancel) throw new InterruptedException();
                        got += n;
                        if (got > MAX_APK || (expect > 0 && got > expect)) throw new IOException("too large");
                        out.write(b, 0, n);
                        md.update(b, 0, n);
                        final long g = got;
                        ui.post(() -> progressTo(g, expect));
                    }
                    ((FileOutputStream) out).getFD().sync();
                }
                c.disconnect();
                if (expect > 0 && got != expect) throw new IOException("the download was cut off");
                if (!hex(md.digest()).equals(sha)) throw new SecurityException("the checksum doesn't match");
                if (!part.renameTo(apk)) throw new IOException("rename");
                err = verify(apk);
            } catch (InterruptedException e) {
                err = "";
            } catch (SecurityException e) {
                err = e.getMessage();
            } catch (UnknownHostException | ConnectException | SocketTimeoutException e) {
                err = "the connection dropped";
            } catch (IOException e) {
                String m = e.getMessage();
                err = m != null && m.contains("ENOSPC") ? "the phone is out of space"
                        : m != null && m.equals("too large") ? "the file is too large to be right"
                        : m != null && (m.equals("the download was cut off") || m.contains("unexpected end"))
                        ? "the download was cut off" : "the download failed";
            } catch (Exception e) {
                err = "the download failed";
            }
            final String error = err;
            ui.post(() -> downloaded(apk, error));
        });
    }

    /** null if the APK is ours, newer and signed with our key; else why not. */
    private String verify(File apk) {
        PackageManager pm = main.getPackageManager();
        PackageInfo p = pm.getPackageArchiveInfo(apk.getPath(), PackageManager.GET_SIGNING_CERTIFICATES);
        if (p == null) return "the file isn't a valid app";
        if (!main.getPackageName().equals(p.packageName)) return "the file is a different app";
        try {
            PackageInfo me = pm.getPackageInfo(main.getPackageName(), 0);
            if (p.getLongVersionCode() <= me.getLongVersionCode()) return "it isn't newer than this version";
        } catch (PackageManager.NameNotFoundException e) {
            return "can't read this version";
        }
        if (p.signingInfo == null) return "the file isn't signed";
        Signature[] s = p.signingInfo.getApkContentsSigners();
        if (s == null || s.length == 0) return "the file isn't signed";
        for (Signature sig : s)
            if (!pm.hasSigningCertificate(main.getPackageName(), sig.toByteArray(), PackageManager.CERT_INPUT_RAW_X509))
                return "it's signed by someone else";
        return null;
    }

    private static String hex(byte[] b) {
        StringBuilder s = new StringBuilder();
        for (byte x : b) s.append(String.format(Locale.ROOT, "%02x", x));
        return s.toString();
    }

    private void showProgress() {
        LinearLayout l = new LinearLayout(main);
        l.setOrientation(LinearLayout.VERTICAL);
        int p = main.settings.px(24);
        l.setPadding(p, p / 2, p, 0);
        bar = new ProgressBar(main, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setIndeterminate(true);
        barText = main.settings.text("Starting…", 14, main.settings.variant);
        l.addView(bar);
        l.addView(barText);
        progress = main.settings.dialog().setTitle("Downloading the update").setView(l).setCancelable(false)
                .setNegativeButton("Cancel", (d, w) -> cancel = true).show();
    }

    private void progressTo(long got, long total) {
        if (bar == null) return;
        if (total > 0) {
            bar.setIndeterminate(false);
            bar.setProgress((int) (got * 1000 / total));
            barText.setText(String.format(Locale.ROOT, "%.1f of %.1f MB", got / 1048576.0, total / 1048576.0));
        } else {
            barText.setText(String.format(Locale.ROOT, "%.1f MB", got / 1048576.0));
        }
    }

    private void downloaded(File apk, String error) {
        downloading = false;
        if (progress != null) {
            try {
                progress.dismiss();
            } catch (Exception ignored) {
            }
        }
        progress = null;
        bar = null;
        if (error != null) {
            apk.delete();
            new File(dir(), "Stepbox.apk.part").delete();
            if (!error.isEmpty()) {
                main.settings.dialog().setTitle("Update not installed").setMessage("The update wasn't installed: " + error + ".")
                        .setPositiveButton("OK", null).show();
            }
            main.idleChanged();
            return;
        }
        install(apk);
    }

    // ---- installing ----

    private void install(File apk) {
        main.saveNow();  // the song is safe before Android takes over
        PackageInstaller pi = main.getPackageManager().getPackageInstaller();
        try {
            PackageInstaller.SessionParams sp = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            sp.setAppPackageName(main.getPackageName());
            if (Build.VERSION.SDK_INT >= 31) sp.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED);
            int id = pi.createSession(sp);
            try (PackageInstaller.Session s = pi.openSession(id)) {
                try (InputStream in = new FileInputStream(apk); OutputStream out = s.openWrite("Stepbox.apk", 0, apk.length())) {
                    byte[] b = new byte[65536];
                    int n;
                    while ((n = in.read(b)) > 0) out.write(b, 0, n);
                    s.fsync(out);
                }
                Intent i = new Intent(main, Main.class).setAction(ACTION_STATUS).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
                PendingIntent cb = PendingIntent.getActivity(main, 0, i, PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
                main.markExternal();
                s.commit(cb.getIntentSender());
            }
        } catch (Exception e) {
            android.util.Log.w("stepbox", "install failed", e);
            apk.delete();
            toast("The update couldn't be installed.");
        }
    }

    /** The installer's answer, delivered to Main. */
    @SuppressWarnings("deprecation")
    void onStatus(Intent intent) {
        int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
            if (confirm != null) main.startExternal(confirm);
            return;
        }
        File[] fs = dir().listFiles();
        if (fs != null) for (File f : fs) f.delete();
        if (status == PackageInstaller.STATUS_SUCCESS) return;  // Android closes this version; the song was saved first
        if (status == PackageInstaller.STATUS_FAILURE_ABORTED) toast("Update cancelled.");
        else if (status == PackageInstaller.STATUS_FAILURE_STORAGE) toast("The update needs more free space.");
        else toast("The update didn't install.");
    }

    private void toast(String s) { Toast.makeText(main, s, Toast.LENGTH_LONG).show(); }
}
