package org.contatg.dfdrecomp;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.LinearLayout;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.Spinner;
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
    private Surface surface;
    private Spinner driverChoice;
    private Button testButton;
    private static final String[] DRIVERS = {
        "Turnip Gen8 V36", "Turnip v26.3.0-R5", "Vulkan do sistema"
    };
    private static final String[] DRIVER_ASSETS = {"gen8", "r5"};

    private static native String runPoC(Surface surface, String pe, String library,
                                        String hooks, String driver, String mode);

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
        LinearLayout controls = new LinearLayout(this);
        driverChoice = new Spinner(this);
        driverChoice.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, DRIVERS));
        driverChoice.setSelection(0);
        controls.addView(driverChoice, new LinearLayout.LayoutParams(0, -2, 1));
        testButton = new Button(this);
        testButton.setText("Testar driver");
        testButton.setEnabled(false);
        testButton.setOnClickListener(v -> startTest());
        controls.addView(testButton);
        layout.addView(controls);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        layout.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(layout);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surface = holder.getSurface();
        startTest();
    }

    private void copyAsset(String name, File file) throws Exception {
        try (InputStream input = getAssets().open(name);
             FileOutputStream output = new FileOutputStream(file)) {
            byte[] block = new byte[32768];
            for (int read; (read = input.read(block)) != -1;) output.write(block, 0, read);
        }
    }

    private void startTest() {
        final Surface currentSurface = surface;
        if (currentSurface == null || !currentSurface.isValid()) return;
        final int token = ++generation;
        final int selection = driverChoice.getSelectedItemPosition();
        final String mode = DRIVERS[selection];
        testButton.setEnabled(false);
        status.setText("Testando " + mode);
        WORKER.execute(() -> {
            String message;
            try {
                System.loadLibrary("dfd_android");
                File fixture = new File(getCacheDir(), "triangulo.exe");
                copyAsset("triangulo.exe", fixture);
                String driver = "";
                if (selection < DRIVER_ASSETS.length) {
                    String asset = DRIVER_ASSETS[selection];
                    File directory = new File(getFilesDir(), asset);
                    if (!directory.isDirectory() && !directory.mkdirs())
                        throw new IllegalStateException("Pasta do driver indisponível");
                    copyAsset("drivers/" + asset + "/libvulkan_freedreno.so",
                              new File(directory, "libvulkan_freedreno.so"));
                    driver = directory.getPath();
                }
                String hooks = getApplicationInfo().nativeLibraryDir;
                File dxvk = new File(hooks, "libdxvk_d3d9.so");
                message = currentSurface.isValid()
                        ? runPoC(currentSurface, fixture.getPath(), dxvk.getPath(), hooks, driver, mode)
                        : "Superfície indisponível.";
            } catch (Exception | LinkageError e) {
                message = "Falha no teste. " + e.getMessage();
            }
            final String result = message;
            runOnUiThread(() -> {
                if (token == generation && !isDestroyed()) {
                    status.setText(result);
                    testButton.setEnabled(true);
                }
            });
        });
    }

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        ++generation;
        surface = null;
        testButton.setEnabled(false);
    }
}
