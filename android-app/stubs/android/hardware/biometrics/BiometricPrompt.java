// COMPILE-ONLY stub of the Android 9 (API 28) BiometricPrompt API, because only the API 23 SDK is
// available here. It is NOT packed into the app: on the phone the real Android class is used.
package android.hardware.biometrics;

import android.content.Context;
import android.content.DialogInterface;
import android.os.CancellationSignal;
import java.security.Signature;
import java.util.concurrent.Executor;

public class BiometricPrompt {
    public static final int BIOMETRIC_ERROR_CANCELED = 5;
    public static final int BIOMETRIC_ERROR_USER_CANCELED = 10;

    public static class Builder {
        public Builder(Context c) { throw new RuntimeException("stub"); }
        public Builder setTitle(CharSequence t) { throw new RuntimeException("stub"); }
        public Builder setSubtitle(CharSequence t) { throw new RuntimeException("stub"); }
        public Builder setDescription(CharSequence t) { throw new RuntimeException("stub"); }
        public Builder setNegativeButton(CharSequence t, Executor e, DialogInterface.OnClickListener l) { throw new RuntimeException("stub"); }
        public BiometricPrompt build() { throw new RuntimeException("stub"); }
    }

    public static final class CryptoObject {
        public CryptoObject(Signature s) { throw new RuntimeException("stub"); }
        public Signature getSignature() { throw new RuntimeException("stub"); }
    }

    public static class AuthenticationResult {
        public CryptoObject getCryptoObject() { throw new RuntimeException("stub"); }
    }

    public abstract static class AuthenticationCallback {
        public void onAuthenticationError(int code, CharSequence err) {}
        public void onAuthenticationHelp(int code, CharSequence help) {}
        public void onAuthenticationSucceeded(AuthenticationResult result) {}
        public void onAuthenticationFailed() {}
    }

    public void authenticate(CryptoObject crypto, CancellationSignal cancel, Executor executor, AuthenticationCallback callback) {
        throw new RuntimeException("stub");
    }
}
