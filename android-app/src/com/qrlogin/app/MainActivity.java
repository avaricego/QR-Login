package com.qrlogin.app;

import android.app.Activity;
import android.Manifest;
import android.app.KeyguardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.hardware.fingerprint.FingerprintManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyPermanentlyInvalidatedException;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.math.BigInteger;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.interfaces.ECPublicKey;
import java.security.spec.ECGenParameterSpec;

/**
 * QR Login - signs in to the PC with your fingerprint.
 *
 * Flow: open the app -> the camera is ready -> scan the QR code on the PC -> touch the sensor ->
 * the PC signs in. (The button on the PC's web page also opens the app, for phones that used the
 * normal camera.)
 *
 * Security: a private key is created inside the phone's secure hardware (Android Keystore).
 * It can only be used right after your fingerprint is recognized, and it never leaves the phone.
 * The PC only stores the public key and checks every signature.
 */
public class MainActivity extends Activity {

    private static final String KEY_ALIAS = "qrlogin_device_key";
    private static final int XP_BLUE = Color.rgb(0x00, 0x30, 0x9C);
    private static final int XP_LIGHT = Color.rgb(0x5A, 0x7E, 0xDC);
    private static final int OK_GREEN = Color.rgb(0xC8, 0xFF, 0xB0);
    private static final int ERR_YELLOW = Color.rgb(0xFF, 0xE0, 0x66);

    private static final int CAMERA_REQUEST = 7;

    private FrameLayout root;
    private ScannerView scanner;
    private LinearLayout panel;
    private TextView icon;
    private TextView title;
    private TextView status;
    private Button again;
    private LinearLayout choiceRow;   // number matching: three big number buttons
    private Button button;
    private CancellationSignal cancel;
    private boolean scanning;          // the camera screen is showing
    private final Handler ui = new Handler(Looper.getMainLooper());

    // ------------------------------------------------------------------ screen
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        root = new FrameLayout(this);

        scanner = new ScannerView(this, new ScannerView.Listener() {
            @Override public void onCode(String text) { onScanned(text); }
            @Override public void onCameraError(String message) {
                showPanel();
                show("⚠", "Camera problem", message, ERR_YELLOW);
            }
        });
        root.addView(scanner, new FrameLayout.LayoutParams(-1, -1));

        panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER);
        panel.setPadding(dp(28), dp(28), dp(28), dp(28));
        panel.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[] {XP_LIGHT, XP_BLUE}));
        panel.setClickable(true);

        icon = text(64, Color.WHITE, false);
        title = text(26, Color.WHITE, true);
        status = text(17, Color.rgb(0xE8, 0xEE, 0xFB), false);
        again = new Button(this);
        again.setAllCaps(false);
        again.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        again.setText("📷  Scan again");
        again.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { startScanning(); }
        });
        button = new Button(this);
        button.setAllCaps(false);
        button.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        button.setText("Close");
        button.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { finish(); }
        });

        panel.addView(icon);
        panel.addView(title);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = dp(16);
        panel.addView(status, lp);
        choiceRow = new LinearLayout(this);
        choiceRow.setOrientation(LinearLayout.HORIZONTAL);
        choiceRow.setGravity(Gravity.CENTER);
        choiceRow.setVisibility(View.GONE);
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(-1, -2);
        cp.topMargin = dp(24);
        panel.addView(choiceRow, cp);
        LinearLayout.LayoutParams ap = new LinearLayout.LayoutParams(dp(220), -2);
        ap.topMargin = dp(32);
        panel.addView(again, ap);
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(dp(220), -2);
        bp.topMargin = dp(8);
        panel.addView(button, bp);
        root.addView(panel, new FrameLayout.LayoutParams(-1, -1));

        setContentView(root);
        handle(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handle(intent);
    }

    @Override
    protected void onPause() {
        super.onPause();
        stopListening();
        scanner.stop();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (scanning) startCameraIfAllowed();
    }

    private TextView text(int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setGravity(Gravity.CENTER);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private int dp(int v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }

    private void show(final String iconText, final String titleText, final String statusText, final int statusColor) {
        ui.post(new Runnable() {
            @Override public void run() {
                icon.setText(iconText);
                title.setText(titleText);
                status.setText(statusText);
                status.setTextColor(statusColor);
                // "Scan again" only when something went wrong
                // the app stays open: "Scan again" after a result, good or bad
                again.setVisibility(statusColor == ERR_YELLOW || statusColor == OK_GREEN ? View.VISIBLE : View.GONE);
                choiceRow.setVisibility(View.GONE);
            }
        });
    }

    // ------------------------------------------------------------------ camera screen
    private void startScanning() {
        stopListening();
        scanning = true;
        panel.setVisibility(View.GONE);
        scanner.setVisibility(View.VISIBLE);
        scanner.setHint("Point the camera at the QR code on the PC");
        startCameraIfAllowed();
    }

    private void showPanel() {
        scanning = false;
        scanner.stop();
        scanner.setVisibility(View.GONE);
        panel.setVisibility(View.VISIBLE);
    }

    private void startCameraIfAllowed() {
        if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            scanner.start();
        } else {
            requestPermissions(new String[] {Manifest.permission.CAMERA}, CAMERA_REQUEST);
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] perms, int[] results) {
        if (code != CAMERA_REQUEST) return;
        if (results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED) {
            if (scanning) scanner.start();
        } else {
            showPanel();
            show("📷", "Camera needed",
                    "Allow the camera so the app can scan the QR code on the PC.", ERR_YELLOW);
        }
    }

    /** A QR code was found by the camera. */
    private void onScanned(String text) {
        Uri uri = Uri.parse(text.trim());
        String path = uri.getPath() == null ? "" : uri.getPath();
        boolean ours = ("http".equals(uri.getScheme()) || "qrlogin".equals(uri.getScheme()))
                && uri.getHost() != null && uri.getQueryParameter("t") != null
                && (path.equals("/u") || path.equals("/add"));
        if (!ours) {
            scanner.setHint("That is not a QR Login code.\nScan the QR code on the PC login screen.");
            ui.postDelayed(new Runnable() {
                @Override public void run() { if (scanning) scanner.lookAgain(); }
            }, 1200);
            return;
        }
        showPanel();
        run(uri);
    }

    // ------------------------------------------------------------------ what to do
    private void handle(Intent intent) {
        stopListening();
        Uri uri = intent == null ? null : intent.getData();
        if (uri == null || !"qrlogin".equals(uri.getScheme()) || uri.getHost() == null) {
            startScanning();               // opened from the home screen: camera ready to scan
            return;
        }
        showPanel();                       // opened from the PC's web page button
        run(uri);
    }

    private void run(Uri uri) {
        String token = uri.getQueryParameter("t");
        int port = uri.getPort() > 0 ? uri.getPort() : 8765;
        String base = "http://" + uri.getHost() + ":" + port;
        String path = uri.getPath() == null ? "" : uri.getPath();
        if (token == null || token.isEmpty()) {
            show("⚠", "Invalid link", "Scan the QR code on the PC again.", ERR_YELLOW);
        } else if (path.startsWith("/add")) {
            addPhone(base, token);
        } else {
            signIn(base, token);
        }
    }

    private String fingerprintProblem() {
        FingerprintManager fm = getSystemService(FingerprintManager.class);
        KeyguardManager km = getSystemService(KeyguardManager.class);
        if (fm == null || !fm.isHardwareDetected()) return "This phone has no fingerprint sensor.";
        if (km == null || !km.isKeyguardSecure()) return "Set a screen lock (PIN/pattern) on this phone first.";
        if (!fm.hasEnrolledFingerprints()) return "Add a fingerprint in the phone's Settings first.";
        return null;
    }

    // ------------------------------------------------------------------ add this phone to a PC
    private void addPhone(final String base, final String token) {
        String problem = fingerprintProblem();
        if (problem != null) {
            show("⚠", "Cannot add this phone", problem, ERR_YELLOW);
            return;
        }
        show("⏳", "Adding this phone...", "Talking to the PC...", Color.WHITE);
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    String pub = publicKey(true);
                    String reply = post(base + "/register", "t=" + enc(token) + "&pub=" + enc(pub)
                            + "&name=" + enc(Build.MANUFACTURER + " " + Build.MODEL));
                    if (reply.startsWith("OK")) {
                        show("✅", "Phone added!",
                                "Next time, scan the QR code on the login screen and use your fingerprint.", OK_GREEN);
                    } else {
                        show("⚠", "Not added", cleanError(reply), ERR_YELLOW);
                    }
                } catch (Exception e) {
                    show("⚠", "Not added", networkError(e), ERR_YELLOW);
                }
            }
        }).start();
    }

    // ------------------------------------------------------------------ sign in with fingerprint
    private void signIn(final String base, final String token) {
        show("\u23F3", "Connecting...", "Talking to the PC...", Color.WHITE);
        new Thread(new Runnable() {
            @Override public void run() {
                // opening the page tells the PC "someone scanned": it keeps this QR code for one more minute
                String page;
                try {
                    page = get(base + "/u?t=" + enc(token));
                } catch (Exception e) {
                    show("\u26A0", "Not signed in", networkError(e), ERR_YELLOW);
                    return;
                }
                if (page.contains("QR code expired")) {
                    show("\u231B", "QR code expired", "Scan the new QR code on the PC screen.", ERR_YELLOW);
                    return;
                }
                // number matching: which number is on the PC screen?
                String reply;
                try {
                    reply = get(base + "/choices?t=" + enc(token)).trim();
                } catch (Exception e) {
                    show("\u26A0", "Not signed in", networkError(e), ERR_YELLOW);
                    return;
                }
                if (reply.startsWith("OK ")) {
                    final String[] nums = reply.substring(3).split(",");
                    ui.post(new Runnable() {
                        @Override public void run() { showChoices(base, token, nums); }
                    });
                } else if (reply.startsWith("ERR")) {
                    show("\u26A0", "Not signed in", cleanError(reply), ERR_YELLOW);
                } else {   // older PC without number matching
                    ui.post(new Runnable() {
                        @Override public void run() { askFingerprint(base, token, null); }
                    });
                }
            }
        }).start();
    }

    /** Shows three numbers; you tap the one that is on the PC screen. */
    private void showChoices(final String base, final String token, final String[] nums) {
        show("\uD83D\uDD22", "Which number is on the PC?",
                "Look at the QR Login tile on the PC screen and tap the same number.", Color.WHITE);
        ui.post(new Runnable() {
            @Override public void run() {
                choiceRow.removeAllViews();
                for (String n : nums) {
                    final String num = n.trim();
                    Button b = new Button(MainActivity.this);
                    b.setText(num);
                    b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 30);
                    b.setTypeface(Typeface.DEFAULT_BOLD);
                    b.setOnClickListener(new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            choiceRow.setVisibility(View.GONE);
                            askFingerprint(base, token, num);
                        }
                    });
                    LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(0, dp(84), 1);
                    bp.leftMargin = bp.rightMargin = dp(6);
                    choiceRow.addView(b, bp);
                }
                choiceRow.setVisibility(View.VISIBLE);
            }
        });
    }

    private void askFingerprint(final String base, final String token, final String number) {
        String problem = fingerprintProblem();
        if (problem != null) {
            show("⚠", "Cannot use fingerprint", problem, ERR_YELLOW);
            return;
        }
        final Signature signature;
        final String pub;
        try {
            KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
            ks.load(null);
            if (!ks.containsAlias(KEY_ALIAS)) {
                show("📵", "Phone not added yet",
                        "On the PC: sign in, open QRLoginSetup.exe and click \"Add phone\".", ERR_YELLOW);
                return;
            }
            pub = publicKey(false);
            signature = Signature.getInstance("SHA256withECDSA");
            signature.initSign((PrivateKey) ks.getKey(KEY_ALIAS, null));
        } catch (KeyPermanentlyInvalidatedException e) {
            deleteKey();
            show("⚠", "Fingerprints changed",
                    "For your safety this phone was reset. Add it again with \"Add phone\" in QRLoginSetup.exe.", ERR_YELLOW);
            return;
        } catch (Exception e) {
            show("⚠", "Error", e.getClass().getSimpleName() + ": " + e.getMessage(), ERR_YELLOW);
            return;
        }

        show("👆", "Sign in to the PC", "Touch the fingerprint sensor", Color.WHITE);
        if (Build.VERSION.SDK_INT >= 28) {      // system fingerprint dialog (needed for in-display sensors)
            cancel = new CancellationSignal();
            Bio28.authenticate(this, ui, signature, cancel, new Bio28.Result() {
                @Override public void ok(final Signature s) {
                    cancel = null;
                    show("\u23F3", "Signing in...", "Fingerprint OK. Talking to the PC...", Color.WHITE);
                    new Thread(new Runnable() {
                        @Override public void run() { sendApproval(base, token, number, pub, s); }
                    }).start();
                }

                @Override public void failed(String message, boolean cancelled) {
                    cancel = null;
                    show("\u26A0", cancelled ? "Cancelled" : "Fingerprint stopped",
                            cancelled ? "Scan the QR code on the PC again to retry." : message, ERR_YELLOW);
                }
            });
            return;
        }
        FingerprintManager fm = getSystemService(FingerprintManager.class);
        cancel = new CancellationSignal();
        fm.authenticate(new FingerprintManager.CryptoObject(signature), cancel, 0,
                new FingerprintManager.AuthenticationCallback() {
                    @Override
                    public void onAuthenticationSucceeded(FingerprintManager.AuthenticationResult result) {
                        cancel = null;
                        final Signature s = result.getCryptoObject().getSignature();
                        show("⏳", "Signing in...", "Fingerprint OK. Talking to the PC...", Color.WHITE);
                        new Thread(new Runnable() {
                            @Override public void run() { sendApproval(base, token, number, pub, s); }
                        }).start();
                    }

                    @Override
                    public void onAuthenticationFailed() {
                        show("👆", "Sign in to the PC", "Not recognized. Try again.", ERR_YELLOW);
                    }

                    @Override
                    public void onAuthenticationHelp(int code, CharSequence help) {
                        show("👆", "Sign in to the PC", String.valueOf(help), ERR_YELLOW);
                    }

                    @Override
                    public void onAuthenticationError(int code, CharSequence err) {
                        cancel = null;
                        if (code != FingerprintManager.FINGERPRINT_ERROR_CANCELED)
                            show("⚠", "Fingerprint stopped", String.valueOf(err), ERR_YELLOW);
                    }
                }, null);
    }

    private void sendApproval(String base, String token, String number, String pub, Signature s) {
        try {
            // the signature also covers the number you picked
            String msg = number == null ? "QRLOGIN|" + token : "QRLOGIN|" + token + "|" + number;
            s.update(msg.getBytes(StandardCharsets.UTF_8));
            String sig = Base64.encodeToString(s.sign(), Base64.NO_WRAP);
            String reply = post(base + "/approve", "t=" + enc(token) + "&pub=" + enc(pub) + "&sig=" + enc(sig)
                    + (number == null ? "" : "&n=" + enc(number)));
            if (reply.startsWith("OK")) {
                show("✅", "Signing in!", "Welcome! The PC is signing you in.", OK_GREEN);
            } else {
                show("⚠", "Not signed in", cleanError(reply), ERR_YELLOW);
            }
        } catch (Exception e) {
            show("⚠", "Not signed in", networkError(e), ERR_YELLOW);
        }
    }

    private void stopListening() {
        if (cancel != null) {
            cancel.cancel();
            cancel = null;
        }
    }

    // ------------------------------------------------------------------ key in the secure hardware
    /** Public key as base64 of X||Y (64 bytes). Creates the key first if needed. */
    private String publicKey(boolean createIfMissing) throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
        ks.load(null);
        if (!ks.containsAlias(KEY_ALIAS)) {
            if (!createIfMissing) throw new IllegalStateException("no key");
            boolean made = false;
            if (Build.VERSION.SDK_INT >= 28) {   // v2: use the separate security chip (StrongBox) when the phone has one
                try {
                    KeyPairGenerator kpg = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, "AndroidKeyStore");
                    kpg.initialize(keySpec(true));
                    kpg.generateKeyPair();
                    made = true;
                } catch (Exception noStrongBox) {
                    deleteKey();
                }
            }
            if (!made) {
                KeyPairGenerator kpg = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, "AndroidKeyStore");
                kpg.initialize(keySpec(false));
                kpg.generateKeyPair();
            }
        }
        ECPublicKey key = (ECPublicKey) ks.getCertificate(KEY_ALIAS).getPublicKey();
        byte[] xy = new byte[64];
        copy32(key.getW().getAffineX(), xy, 0);
        copy32(key.getW().getAffineY(), xy, 32);
        return Base64.encodeToString(xy, Base64.NO_WRAP);
    }

    private static KeyGenParameterSpec keySpec(boolean strongBox) throws Exception {
        KeyGenParameterSpec.Builder b = new KeyGenParameterSpec.Builder(KEY_ALIAS, KeyProperties.PURPOSE_SIGN)
                .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                .setDigests(KeyProperties.DIGEST_SHA256)
                .setUserAuthenticationRequired(true);      // fingerprint needed for every use
        if (strongBox) {   // Android 9 API, called by name (this app is built with the Android 6 SDK)
            KeyGenParameterSpec.Builder.class.getMethod("setIsStrongBoxBacked", boolean.class).invoke(b, true);
        }
        return b.build();
    }

    private static void copy32(BigInteger v, byte[] out, int offset) {
        byte[] b = v.toByteArray();                         // may have a leading 0 or be shorter
        int n = Math.min(b.length, 32);
        System.arraycopy(b, b.length - n, out, offset + 32 - n, n);
    }

    private void deleteKey() {
        try {
            KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
            ks.load(null);
            ks.deleteEntry(KEY_ALIAS);
        } catch (Exception ignored) {
        }
    }

    // ------------------------------------------------------------------ talking to the PC
    private static String enc(String s) throws Exception {
        return URLEncoder.encode(s, "UTF-8");
    }

    private static String get(String url) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(6000);
        c.setReadTimeout(8000);
        InputStream is = c.getResponseCode() >= 400 ? c.getErrorStream() : c.getInputStream();
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        byte[] buf = new byte[1024];
        int n;
        while (is != null && (n = is.read(buf)) > 0) bos.write(buf, 0, n);
        c.disconnect();
        return new String(bos.toByteArray(), StandardCharsets.UTF_8);
    }

    private static String post(String url, String form) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(6000);
        c.setReadTimeout(8000);
        c.setRequestMethod("POST");
        c.setDoOutput(true);
        c.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
        byte[] body = form.getBytes(StandardCharsets.UTF_8);
        c.setFixedLengthStreamingMode(body.length);
        OutputStream os = c.getOutputStream();
        os.write(body);
        os.close();
        InputStream is = c.getResponseCode() >= 400 ? c.getErrorStream() : c.getInputStream();
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        byte[] buf = new byte[1024];
        int n;
        while (is != null && (n = is.read(buf)) > 0) bos.write(buf, 0, n);
        c.disconnect();
        return new String(bos.toByteArray(), StandardCharsets.UTF_8).trim();
    }

    private static String cleanError(String reply) {
        if (reply.startsWith("ERR")) return reply.substring(3).replaceFirst("^[:\\s]+", "");
        return "The PC did not accept it. Scan the new QR code and try again.";
    }

    private static String networkError(Exception e) {
        return "Could not reach the PC. Make sure the phone is on the SAME Wi-Fi as the PC.\n("
                + e.getClass().getSimpleName() + ")";
    }
}
