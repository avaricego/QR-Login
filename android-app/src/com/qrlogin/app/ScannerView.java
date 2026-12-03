package com.qrlogin.app;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.SurfaceTexture;
import android.hardware.Camera;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;

import com.google.zxing.BinaryBitmap;
import com.google.zxing.DecodeHintType;
import com.google.zxing.PlanarYUVLuminanceSource;
import com.google.zxing.Result;
import com.google.zxing.common.HybridBinarizer;
import com.google.zxing.qrcode.QRCodeReader;

import java.util.EnumMap;
import java.util.List;
import java.util.Map;

/**
 * Full-screen camera that looks for a QR code (ZXing). Calls Listener.onCode once per found code;
 * call resume() to look again.
 */
@SuppressWarnings("deprecation")  // android.hardware.Camera: simple and works on every Android 6+ phone
final class ScannerView extends FrameLayout implements TextureView.SurfaceTextureListener {

    interface Listener {
        void onCode(String text);
        void onCameraError(String message);
    }

    private final TextureView texture;
    private final TextView hint;
    private final Listener listener;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private HandlerThread decodeThread;
    private Handler decoder;
    private Camera camera;
    private Camera.Size size;
    private int rotation;
    private boolean wanted;            // camera should run (screen visible + scanning)
    private volatile boolean looking;  // still looking for a code
    private final QRCodeReader reader = new QRCodeReader();
    private final Map<DecodeHintType, Object> hints = new EnumMap<>(DecodeHintType.class);

    ScannerView(Context c, Listener l) {
        super(c);
        listener = l;
        setBackgroundColor(Color.BLACK);
        hints.put(DecodeHintType.TRY_HARDER, Boolean.TRUE);

        texture = new TextureView(c);
        texture.setSurfaceTextureListener(this);
        addView(texture, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        addView(new Frame(c), new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        TextView title = new TextView(c);
        title.setText("QR Login");
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        LayoutParams tp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT, Gravity.TOP);
        tp.topMargin = dp(48);
        addView(title, tp);

        hint = new TextView(c);
        hint.setTextColor(Color.WHITE);
        hint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        hint.setGravity(Gravity.CENTER);
        hint.setShadowLayer(4, 0, 0, Color.BLACK);
        LayoutParams hp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        hp.bottomMargin = dp(72);
        hp.leftMargin = hp.rightMargin = dp(24);
        addView(hint, hp);
        setHint("Point the camera at the QR code on the PC");
    }

    void setHint(String text) {
        hint.setText(text);
    }

    private int dp(int v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }

    // ------------------------------------------------------------------ start / stop
    void start() {
        wanted = true;
        looking = true;
        if (texture.isAvailable()) openCamera(texture.getSurfaceTexture());
    }

    void stop() {
        wanted = false;
        looking = false;
        closeCamera();
    }

    boolean isRunning() {
        return camera != null;
    }

    @Override public void onSurfaceTextureAvailable(SurfaceTexture st, int w, int h) {
        if (wanted) openCamera(st);
    }

    @Override public void onSurfaceTextureSizeChanged(SurfaceTexture st, int w, int h) {
        fitPreview();
    }

    @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture st) {
        closeCamera();
        return true;
    }

    @Override public void onSurfaceTextureUpdated(SurfaceTexture st) {
    }

    private void openCamera(SurfaceTexture st) {
        if (camera != null) return;
        try {
            int id = 0;
            Camera.CameraInfo info = new Camera.CameraInfo();
            for (int i = 0; i < Camera.getNumberOfCameras(); i++) {
                Camera.getCameraInfo(i, info);
                if (info.facing == Camera.CameraInfo.CAMERA_FACING_BACK) { id = i; break; }
            }
            Camera.getCameraInfo(id, info);
            camera = Camera.open(id);
            Camera.Parameters p = camera.getParameters();
            size = bestSize(p.getSupportedPreviewSizes());
            p.setPreviewSize(size.width, size.height);
            List<String> modes = p.getSupportedFocusModes();
            if (modes.contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE))
                p.setFocusMode(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE);
            else if (modes.contains(Camera.Parameters.FOCUS_MODE_AUTO))
                p.setFocusMode(Camera.Parameters.FOCUS_MODE_AUTO);
            camera.setParameters(p);

            int deg = 0;
            switch (((Activity) getContext()).getWindowManager().getDefaultDisplay().getRotation()) {
                case Surface.ROTATION_90: deg = 90; break;
                case Surface.ROTATION_180: deg = 180; break;
                case Surface.ROTATION_270: deg = 270; break;
                default: break;
            }
            rotation = (info.orientation - deg + 360) % 360;
            camera.setDisplayOrientation(rotation);
            camera.setPreviewTexture(st);
            camera.startPreview();
            fitPreview();
            if (decodeThread == null) {
                decodeThread = new HandlerThread("qr-decode");
                decodeThread.start();
                decoder = new Handler(decodeThread.getLooper());
            }
            nextFrame();
        } catch (Exception e) {
            closeCamera();
            listener.onCameraError("Cannot open the camera (" + e.getClass().getSimpleName() + ").");
        }
    }

    private void closeCamera() {
        if (camera != null) {
            try {
                camera.setPreviewCallback(null);
                camera.stopPreview();
            } catch (Exception ignored) {
            }
            camera.release();
            camera = null;
        }
        if (decodeThread != null) {
            decodeThread.quitSafely();
            decodeThread = null;
            decoder = null;
        }
    }

    private static Camera.Size bestSize(List<Camera.Size> list) {
        Camera.Size best = list.get(0);
        long target = 1280L * 720L, bestDiff = Long.MAX_VALUE;
        for (Camera.Size s : list) {
            long diff = Math.abs((long) s.width * s.height - target);
            if (s.width >= 640 && diff < bestDiff) { best = s; bestDiff = diff; }
        }
        return best;
    }

    /** Center-crop the camera picture so it fills the screen without stretching. */
    private void fitPreview() {
        if (size == null) return;
        float vw = texture.getWidth(), vh = texture.getHeight();
        if (vw == 0 || vh == 0) return;
        boolean turned = rotation == 90 || rotation == 270;
        float pw = turned ? size.height : size.width;
        float ph = turned ? size.width : size.height;
        float scale = Math.max(vw / pw, vh / ph);
        Matrix m = new Matrix();
        m.setScale(pw * scale / vw, ph * scale / vh, vw / 2f, vh / 2f);
        texture.setTransform(m);
    }

    // ------------------------------------------------------------------ looking for the QR code
    private void nextFrame() {
        final Camera cam = camera;
        if (cam == null || !looking) return;
        try {
            cam.setOneShotPreviewCallback(new Camera.PreviewCallback() {
                @Override public void onPreviewFrame(final byte[] data, Camera c) {
                    final Handler d = decoder;
                    final Camera.Size s = size;
                    if (d == null || s == null || data == null) return;
                    d.post(new Runnable() {
                        @Override public void run() { decode(data, s.width, s.height); }
                    });
                }
            });
        } catch (Exception ignored) {
        }
    }

    private void decode(byte[] data, int w, int h) {
        String text = null;
        try {
            // the QR code is turned the same in any direction, so the raw (sideways) picture is fine
            PlanarYUVLuminanceSource src = new PlanarYUVLuminanceSource(data, w, h, 0, 0, w, h, false);
            Result r = reader.decode(new BinaryBitmap(new HybridBinarizer(src)), hints);
            text = r.getText();
        } catch (Exception ignored) {  // NotFound / Checksum / Format: try the next picture
        } finally {
            reader.reset();
        }
        final String found = text;
        ui.post(new Runnable() {
            @Override public void run() {
                if (!looking || camera == null) return;
                if (found != null) {
                    looking = false;
                    performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS);
                    listener.onCode(found);
                } else {
                    nextFrame();
                }
            }
        });
    }

    /** Keep looking after a code that was not ours. */
    void lookAgain() {
        looking = true;
        nextFrame();
    }

    // ------------------------------------------------------------------ the aiming box
    private static final class Frame extends View {
        private final Paint dim = new Paint();
        private final Paint corner = new Paint(Paint.ANTI_ALIAS_FLAG);

        Frame(Context c) {
            super(c);
            dim.setColor(0x88000000);
            corner.setColor(Color.rgb(0xF0, 0x78, 0x00));  // XP orange
            corner.setStyle(Paint.Style.STROKE);
            corner.setStrokeCap(Paint.Cap.ROUND);
            corner.setStrokeWidth(6 * c.getResources().getDisplayMetrics().density);
        }

        @Override protected void onDraw(Canvas cv) {
            float w = getWidth(), h = getHeight();
            float side = Math.min(w, h) * 0.72f;
            float l = (w - side) / 2f, t = (h - side) / 2f, r = l + side, b = t + side;
            Path p = new Path();
            p.setFillType(Path.FillType.EVEN_ODD);
            p.addRect(0, 0, w, h, Path.Direction.CW);
            p.addRoundRect(new RectF(l, t, r, b), 24, 24, Path.Direction.CW);
            cv.drawPath(p, dim);
            float k = side * 0.16f;
            cv.drawLine(l, t, l + k, t, corner); cv.drawLine(l, t, l, t + k, corner);
            cv.drawLine(r, t, r - k, t, corner); cv.drawLine(r, t, r, t + k, corner);
            cv.drawLine(l, b, l + k, b, corner); cv.drawLine(l, b, l, b - k, corner);
            cv.drawLine(r, b, r - k, b, corner); cv.drawLine(r, b, r, b - k, corner);
        }
    }
}
