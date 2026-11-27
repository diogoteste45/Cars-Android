package org.contatg.dfdrecomp;

import android.app.Activity;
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
import android.widget.TextView;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class DriverLauncher extends Activity {
    static final String EXTRA_DRIVER = "driver";
    static final String EXTRA_MESSAGE = "message";
    static final int RESULT_FAILED = RESULT_FIRST_USER + 1;
    private static final int REQUEST_TURNIP = 10;
    private static final int REQUEST_SYSTEM = 11;
    private static final int REQUEST_CPU = 12;
    private static final int SAVE_LOG = 13;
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
        drivers.setSelection(3);
        layout.addView(drivers);
        test = new Button(this);
        test.setText("Testar driver");
        test.setOnClickListener(v -> {
            fallbackMessage = null;
            openTest(drivers.getSelectedItemPosition());
        });
        layout.addView(test);
        Button export = new Button(this);
        export.setText("Salvar diagnóstico");
        export.setOnClickListener(v -> {
            Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("application/zip")
                .putExtra(Intent.EXTRA_TITLE, "DFDRecomp-diagnostico.zip");
            startActivityForResult(create, SAVE_LOG);
        });
        layout.addView(export);
        status = new TextView(this);
        status.setText("Escolha o driver e toque em Testar driver.");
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
                                    system ? SystemRenderer.class : MainActivity.class);
        request.putExtra(EXTRA_DRIVER, selection);
        startActivityForResult(request, cpu ? REQUEST_CPU : system ? REQUEST_SYSTEM : REQUEST_TURNIP);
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

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == SAVE_LOG && result == RESULT_OK && data != null && data.getData() != null) {
            saveLog(data.getData());
            return;
        }
        if (request != REQUEST_TURNIP && request != REQUEST_SYSTEM && request != REQUEST_CPU) return;
        test.setEnabled(true);
        if (result == RESULT_FIRST_USER) {
            status.setText("Teste encerrado.");
        } else if (result == RESULT_OK && data != null) {
            String message = data.getStringExtra(EXTRA_MESSAGE);
            status.setText(fallbackMessage == null ? message : fallbackMessage + "\n" + message);
        } else if (request == REQUEST_TURNIP) {
            fallbackMessage = result == RESULT_FAILED && data != null
                    ? data.getStringExtra(EXTRA_MESSAGE)
                    : "O processo do Turnip encerrou durante o teste." + diagnostic(":turnip");
            drivers.setSelection(2);
            status.setText(fallbackMessage + "\nTentando Vulkan do sistema.");
            test.post(() -> openTest(2));
        } else {
            String message = result == RESULT_FAILED && data != null
                    ? data.getStringExtra(EXTRA_MESSAGE)
                    : request == REQUEST_SYSTEM
                        ? "O processo Vulkan encerrou durante o teste." + diagnostic(":vulkan")
                        : "O processo CPU encerrou durante o teste." + diagnostic(":cpu");
            fallbackMessage = fallbackMessage == null ? message : fallbackMessage + "\n" + message;
            status.setText(fallbackMessage);
            if (request == REQUEST_SYSTEM) {
                drivers.setSelection(3);
                test.post(() -> openTest(3));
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
        }, "dfd-diagnostico").start();
    }
}
