package org.contatg.dfdrecomp;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.concurrent.Executors;
import java.util.concurrent.ExecutorService;

public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private TextView status;
    private int generation;

    private static native String runPoC(Surface surface, String pe, String library);

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        status = new TextView(this);
        status.setPadding(24, 14, 24, 14);
        status.setText("DFDRecomp · preparando DXVK Native");
        status.setTextIsSelectable(true);
        layout.addView(status);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        layout.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(layout);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        final int token = ++generation;
        final Surface surface = holder.getSurface();
        WORKER.execute(() -> {
            String message;
            try {
                System.loadLibrary("dfd_android");
                File fixture = new File(getCacheDir(), "triangulo.exe");
                try (InputStream input = getAssets().open("triangulo.exe");
                     FileOutputStream output = new FileOutputStream(fixture)) {
                    byte[] block = new byte[4096];
                    for (int read; (read = input.read(block)) != -1;) output.write(block, 0, read);
                }
                File dxvk = new File(getApplicationInfo().nativeLibraryDir, "libdxvk_d3d9.so");
                message = surface.isValid() ? runPoC(surface, fixture.getPath(), dxvk.getPath())
                                            : "Superfície indisponível.";
            } catch (Exception | LinkageError e) {
                message = "Falha no teste. " + e.getMessage();
            }
            final String result = message;
            runOnUiThread(() -> {
                if (token == generation && !isDestroyed()) status.setText(result);
            });
        });
    }

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) { ++generation; }
}
