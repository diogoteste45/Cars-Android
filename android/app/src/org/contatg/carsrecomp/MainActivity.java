package org.contatg.carsrecomp;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.file.Files;
import java.util.Locale;
import java.util.function.DoubleConsumer;
import java.util.concurrent.Executors;
import java.util.concurrent.ExecutorService;

public class MainActivity extends Activity implements SurfaceHolder.Callback {
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private TextView status;
    private TextView fps;
    private int generation;
    private Surface surface;
    private boolean started;
    private boolean completed;
    static final String[] DRIVERS = {
        "Turnip Gen8 V36", "Turnip v26.3.0-R5", "Vulkan do sistema", "CPU (sem Vulkan)"
    };
    protected static final int SOFTWARE_RENDERER = 3;
    private static final String[] DRIVER_ASSETS = {"gen8", "r5"};

    private static native String runSoftware(Surface surface, String pe, DoubleConsumer onFps);
    private static native String runPoC(Surface surface, String pe, String library,
                                        String hooks, String driver, String mode, String diagnostics, DoubleConsumer onFps);

    protected int selectedRenderer() {
        return 0;
    }

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        status = new TextView(this);
        status.setPadding(24, 14, 24, 14);
        status.setText("CarsRecomp · preparando " + DRIVERS[selectedRenderer()]);
        status.setTextIsSelectable(true);
        layout.addView(status);
        fps = new TextView(this);
        fps.setPadding(24, 0, 24, 8);
        fps.setText("FPS —");
        layout.addView(fps);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        layout.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(layout);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surface = holder.getSurface();
        if (!started) startTest();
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
        started = true;
        final int selection = selectedRenderer();
        final String mode = DRIVERS[selection];
        String gpuError = getIntent().getStringExtra(DriverLauncher.EXTRA_GPU_ERROR);
        String prefix = gpuError == null ? "" : gpuError + "\n";
        status.setText(prefix + "Testando " + mode);
        DoubleConsumer onFps = value -> runOnUiThread(() -> {
            if (token == generation && !completed && !isDestroyed())
                fps.setText(String.format(Locale.getDefault(), "%.1f FPS", value));
        });
        WORKER.execute(() -> {
            String message;
            try {
                System.loadLibrary(selection == SOFTWARE_RENDERER ? "cars_software" : "cars_android");
                File fixture = new File(getCacheDir(), (selection == SOFTWARE_RENDERER ? "triangulo-" : "quad-indexado-") + selection + ".exe");
                copyAsset(selection == SOFTWARE_RENDERER ? "triangulo.exe" : "quad-indexado.exe", fixture);
                String driver = "";
                if (selection < DRIVER_ASSETS.length) {
                    String asset = DRIVER_ASSETS[selection];
                    File directory = new File(getFilesDir(), asset);
                    if (!directory.isDirectory() && !directory.mkdirs())
                        throw new IllegalStateException("Pasta do driver indisponível");
                    File driverFile = new File(directory, "libvulkan_freedreno.so");
                    if (!driverFile.isFile()) {
                        File incoming = File.createTempFile("driver-", ".so", directory);
                        try {
                            copyAsset("drivers/" + asset + "/libvulkan_freedreno.so", incoming);
                            Files.move(incoming.toPath(), driverFile.toPath());
                        } finally {
                            incoming.delete();
                        }
                    }
                    driver = directory.getPath();
                }
                String hooks = getApplicationInfo().nativeLibraryDir;
                File dxvk = new File(hooks, "libdxvk_d3d9.so");
                if (!currentSurface.isValid()) message = "Superfície indisponível.";
                else if (selection == SOFTWARE_RENDERER) message = runSoftware(currentSurface, fixture.getPath(), onFps);
                else {
                    File diagnostics = new File(getFilesDir(), "diag");
                    if (!diagnostics.isDirectory() && !diagnostics.mkdirs() && !diagnostics.isDirectory())
                        throw new IllegalStateException("Pasta de diagnóstico indisponível");
                    File attempt = Files.createTempDirectory(diagnostics.toPath(),
                            System.currentTimeMillis() + "-" + (selection == 2 ? "vulkan" : DRIVER_ASSETS[selection]) + "-").toFile();
                    message = runPoC(currentSurface, fixture.getPath(), dxvk.getPath(), hooks, driver,
                                         mode, attempt.getPath(), onFps);
                }
            } catch (Exception | LinkageError e) {
                message = "Falha no teste. " + e.getMessage();
            }
            final String result = message;
            runOnUiThread(() -> {
                if (token == generation && !isDestroyed()) {
                    status.setText(prefix + result);
                    completed = true;
                    boolean success = result.endsWith("triângulo verificado") || result.endsWith("quad indexado verificado");
                    setResult(success ? RESULT_OK : DriverLauncher.RESULT_FAILED,
                              new Intent().putExtra(DriverLauncher.EXTRA_MESSAGE, result));
                    if (!success) finish();
                }
            });
        });
    }

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        ++generation;
        surface = null;
    }
    @Override public void onBackPressed() {
        if (!completed) setResult(RESULT_FIRST_USER);
        finish();
    }
}
