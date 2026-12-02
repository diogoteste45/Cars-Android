package org.contatg.carsrecomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.InputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.RandomAccessFile;
import java.util.Arrays;
import java.util.Comparator;
import java.io.OutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class DriverLauncher extends Activity {
    static final String EXTRA_DRIVER = "driver";
    static final String EXTRA_MESSAGE = "message";
    static final String EXTRA_GPU_ERROR = "gpu_error";
    static final int RESULT_FAILED = RESULT_FIRST_USER + 1;
    private static final int REQUEST_TURNIP = 10;
    private static final int REQUEST_SYSTEM = 11;
    private static final int REQUEST_CPU = 12;
    private static final int SAVE_LOG = 13;
    private static final int REQUEST_R5 = 14;
    private static final int PICK_GAME = 15;
    private TextView status;
    private Spinner drivers;
    private Button test;
    private long startedAt;
    private String fallbackMessage;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) {
            startedAt = saved.getLong("startedAt");
            fallbackMessage = saved.getString("fallback");
        }
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(32, 32, 32, 32);
        drivers = new Spinner(this);
        drivers.setId(101);
        drivers.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item,
                                             MainActivity.DRIVERS));
        drivers.setSelection(0);
        layout.addView(drivers);
        test = new Button(this);
        test.setText("Testar GPU");
        test.setOnClickListener(v -> {
            fallbackMessage = null;
            openTest(drivers.getSelectedItemPosition());
        });
        layout.addView(test);
        Button game = new Button(this);
        game.setText("Escolher pasta do jogo");
        game.setOnClickListener(v -> startActivityForResult(
            new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_GAME));
        layout.addView(game);
        Button export = new Button(this);
        export.setText("Exportar ZIP");
        export.setOnClickListener(v -> {
            Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("application/zip")
                .putExtra(Intent.EXTRA_TITLE, "CarsRecomp-diagnostico.zip");
            startActivityForResult(create, SAVE_LOG);
        });
        layout.addView(export);
        Button viewLog = new Button(this);
        viewLog.setText("Ver diagnóstico");
        viewLog.setOnClickListener(v -> showLog());
        layout.addView(viewLog);
        status = new TextView(this);
        status.setText("Módulo do jogo não instalado. Escolha o driver e toque em Testar GPU.");
        status.setTextIsSelectable(true);
        layout.addView(status);
        setContentView(layout);
    }

    @Override protected void onSaveInstanceState(Bundle out) {
        out.putLong("startedAt", startedAt);
        out.putString("fallback", fallbackMessage);
        super.onSaveInstanceState(out);
    }

    private void openTest(int selection) {
        startedAt = System.currentTimeMillis();
        test.setEnabled(false);
        status.setText("Testando " + MainActivity.DRIVERS[selection]);
        boolean system = selection == 2;
        boolean cpu = selection == 3;
        Intent request = new Intent(this, cpu ? SoftwareRenderer.class :
                                    system ? SystemRenderer.class :
                                    selection == 1 ? R5Renderer.class : MainActivity.class);
        request.putExtra(EXTRA_DRIVER, selection);
        if (cpu && fallbackMessage != null) request.putExtra(EXTRA_GPU_ERROR, fallbackMessage);
        startActivityForResult(request, cpu ? REQUEST_CPU :
            system ? REQUEST_SYSTEM : selection == 1 ? REQUEST_R5 : REQUEST_TURNIP);
    }

    private String diagnostic(String suffix) {
        if (Build.VERSION.SDK_INT < 30) return "";
        try {
            ActivityManager manager = getSystemService(ActivityManager.class);
            for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(getPackageName(), 0, 12)) {
                if (exit.getTimestamp() >= startedAt && exit.getProcessName().endsWith(suffix)) {
                    String description = exit.getDescription();
                    return "\nMotivo Android " + exit.getReason() + ", status " + exit.getStatus() +
                           (description == null ? "" : "\n" + description);
                }
            }
        } catch (RuntimeException ignored) {
            return "";
        }
        return "";
    }

    private String inspectGame(Uri tree) throws Exception {
        String parent = android.provider.DocumentsContract.getTreeDocumentId(tree);
        Uri children = android.provider.DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
        Uri exe = null;
        boolean hasData = false;
        try (android.database.Cursor cursor = getContentResolver().query(children,
                new String[]{"document_id", "_display_name", "mime_type"}, null, null, null)) {
            if (cursor == null) throw new IOException("Pasta indisponível");
            while (cursor.moveToNext()) {
                boolean directory = "vnd.android.document/directory".equals(cursor.getString(2));
                String name = cursor.getString(1);
                if (directory && "data".equalsIgnoreCase(name)) hasData = true;
                if (!directory && "Cars.exe".equalsIgnoreCase(name)) {
                    exe = android.provider.DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(0));
                }
            }
        }
        String report = "Cars.exe " + (exe != null ? "encontrado" : "ausente")
            + " | data/ " + (hasData ? "encontrada" : "ausente");
        if (exe == null) return report;
        java.security.MessageDigest digest = java.security.MessageDigest.getInstance("SHA-256");
        try (InputStream in = getContentResolver().openInputStream(exe)) {
            if (in == null) throw new IOException("Cars.exe indisponível");
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) != -1;) digest.update(buffer, 0, n);
        }
        StringBuilder sha = new StringBuilder();
        for (byte value : digest.digest()) sha.append(String.format(java.util.Locale.ROOT, "%02x", value & 255));
        return report + "\nSHA-256 " + sha;
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK_GAME && result == RESULT_OK && data != null && data.getData() != null) {
            Uri tree = data.getData();
            new Thread(() -> {
                String report;
                try {
                    report = inspectGame(tree);
                } catch (Exception e) {
                    report = "Falha ao ler a pasta: " + e.getMessage();
                }
                String message = report + "\nMódulo do jogo não instalado.";
                runOnUiThread(() -> status.setText(message));
            }).start();
            return;
        }
        if (request == SAVE_LOG && result == RESULT_OK && data != null && data.getData() != null) {
            saveLog(data.getData());
            return;
        }
        if (request != REQUEST_TURNIP && request != REQUEST_R5 &&
            request != REQUEST_SYSTEM && request != REQUEST_CPU) return;
        test.setEnabled(true);
        if (result == RESULT_FIRST_USER) {
            status.setText("Teste encerrado.");
        } else if (result == RESULT_OK && data != null) {
            String message = data.getStringExtra(EXTRA_MESSAGE);
            status.setText(fallbackMessage == null ? message : fallbackMessage + "\n" + message);

        } else {
            String suffix = request == REQUEST_SYSTEM ? ":vulkan" :
                request == REQUEST_R5 ? ":turnip_r5" : request == REQUEST_TURNIP ? ":turnip_gen8" : ":cpu";
            String message = data == null ? null : data.getStringExtra(EXTRA_MESSAGE);
            if (message == null) message = "O processo gráfico encerrou durante o teste." + diagnostic(suffix);
            if (request != REQUEST_CPU) {
                fallbackMessage = "GPU indisponível: " + message;
                status.setText(fallbackMessage);
                openTest(MainActivity.SOFTWARE_RENDERER);
            } else {
                status.setText(fallbackMessage == null ? message : fallbackMessage + "\n" + message);
            }
        }
    }

    private File[] attempts() {
        File[] dirs = new File(getFilesDir(), "diag").listFiles(File::isDirectory);
        if (dirs == null) return new File[0];
        Arrays.sort(dirs, Comparator.comparing(File::getName).reversed());
        return dirs.length <= 12 ? dirs : Arrays.copyOf(dirs, 12);
    }

    private File[] logs(File directory) {
        File[] files = directory.listFiles(file -> file.isFile() &&
            (file.getName().endsWith("_d3d9.log") || file.getName().equals("vulkan.jsonl") ||
             file.getName().equals("terminate.log")));
        return files == null ? new File[0] : files;
    }

    private void showLog() {
        new Thread(() -> {
            StringBuilder report = new StringBuilder();
            for (File dir : attempts()) {
                if (report.length() >= 90000) break;
                report.append(dir.getName()).append('\n');
                for (File path : logs(dir)) {
                    String name = path.getName();
                    try (RandomAccessFile log = new RandomAccessFile(path, "r")) {
                        long size = log.length();
                        byte[] bytes = new byte[(int) Math.min(size, 24000)];
                        log.seek(size - bytes.length);
                        log.readFully(bytes);
                        report.append(name).append('\n')
                              .append(new String(bytes, StandardCharsets.UTF_8)).append('\n');
                    } catch (IOException error) {
                        report.append("Falha ao ler ").append(name).append('\n');
                    }
                }
            }
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                TextView log = new TextView(this);
                log.setPadding(24, 12, 24, 12);
                log.setTextIsSelectable(true);
                log.setText(report.length() == 0 ? "Nenhuma tentativa gravada." : report);
                ScrollView scroll = new ScrollView(this);
                scroll.addView(log);
                new AlertDialog.Builder(this).setTitle("Diagnóstico Vulkan").setView(scroll)
                    .setPositiveButton("Fechar", null).show();
            });
        }, "cars-leitura-diagnostico").start();
    }

    private void exportAttempts(ZipOutputStream zip) throws IOException {
        byte[] buffer = new byte[16384];
        for (File dir : attempts()) {
            for (File file : logs(dir)) {
                String name = file.getName();
                try (InputStream input = new FileInputStream(file)) {
                    zip.putNextEntry(new ZipEntry("diag/" + dir.getName() + "/" + name));
                    for (int count; (count = input.read(buffer)) != -1;) zip.write(buffer, 0, count);
                    zip.closeEntry();
                }
            }
        }
    }

    private void saveLog(Uri destination) {
        final String summary = status.getText().toString();
        new Thread(() -> {
            try (OutputStream stream = getContentResolver().openOutputStream(destination);
                 ZipOutputStream zip = new ZipOutputStream(stream)) {
                zip.putNextEntry(new ZipEntry("resumo.txt"));
                zip.write(summary.getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
                exportAttempts(zip);
                if (Build.VERSION.SDK_INT >= 30) {
                    ActivityManager manager = getSystemService(ActivityManager.class);
                    StringBuilder exits = new StringBuilder();
                    for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(getPackageName(), 0, 12)) {
                        exits.append(exit.getTimestamp()).append(' ').append(exit.getProcessName())
                             .append(" motivo=").append(exit.getReason()).append(" status=").append(exit.getStatus())
                             .append(' ').append(exit.getDescription()).append('\n');
                    }
                    zip.putNextEntry(new ZipEntry("saidas-android.txt"));
                    zip.write(exits.toString().getBytes(StandardCharsets.UTF_8));
                    zip.closeEntry();
                }
                if (Build.VERSION.SDK_INT >= 31) {
                    ActivityManager manager = getSystemService(ActivityManager.class);
                    int index = 0;
                    for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(getPackageName(), 0, 12)) {
                        if (exit.getReason() != ApplicationExitInfo.REASON_CRASH_NATIVE) continue;
                        try (InputStream trace = exit.getTraceInputStream()) {
                            if (trace == null) continue;
                            zip.putNextEntry(new ZipEntry("crash-" + (++index) + ".pb"));
                            byte[] data = new byte[16384];
                            for (int count; (count = trace.read(data)) != -1;) zip.write(data, 0, count);
                            zip.closeEntry();
                            if (index == 3) break;
                        } catch (IOException ignored) {
                            // O sistema pode ter removido o registro entre a consulta e a leitura.
                        }
                    }
                }
                runOnUiThread(() -> status.setText(summary + "\nDiagnóstico salvo."));
            } catch (Exception error) {
                runOnUiThread(() -> status.setText(summary + "\nFalha ao salvar diagnóstico."));
            }
        }, "cars-diagnostico").start();
    }
}
