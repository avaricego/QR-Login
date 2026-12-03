package com.qrlogin.app;

import android.app.Activity;
import android.content.DialogInterface;
import android.hardware.biometrics.BiometricPrompt;
import android.os.CancellationSignal;
import android.os.Handler;
import java.security.Signature;
import java.util.concurrent.Executor;

/** Android 9+ fingerprint dialog (works with in-display sensors). Only loaded on API 28+. */
final class Bio28 {
    interface Result {
        void ok(Signature signedReady);
        void failed(String message, boolean cancelled);
    }

    static void authenticate(Activity a, final Handler ui, Signature sig, CancellationSignal cancel, final Result r) {
        Executor ex = new Executor() {
            @Override public void execute(Runnable cmd) { ui.post(cmd); }
        };
        BiometricPrompt prompt = new BiometricPrompt.Builder(a)
                .setTitle("Sign in to the PC")
                .setSubtitle("QR Login")
                .setDescription("Touch the fingerprint sensor")
                .setNegativeButton("Cancel", ex, new DialogInterface.OnClickListener() {
                    @Override public void onClick(DialogInterface d, int w) { r.failed("Cancelled.", true); }
                })
                .build();
        prompt.authenticate(new BiometricPrompt.CryptoObject(sig), cancel, ex,
                new BiometricPrompt.AuthenticationCallback() {
                    @Override public void onAuthenticationSucceeded(BiometricPrompt.AuthenticationResult res) {
                        r.ok(res.getCryptoObject().getSignature());
                    }

                    @Override public void onAuthenticationError(int code, CharSequence err) {
                        r.failed(String.valueOf(err), code == BiometricPrompt.BIOMETRIC_ERROR_CANCELED
                                || code == BiometricPrompt.BIOMETRIC_ERROR_USER_CANCELED);
                    }
                });
    }
}
