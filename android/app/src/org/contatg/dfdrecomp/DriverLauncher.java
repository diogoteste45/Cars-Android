package org.contatg.dfdrecomp;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.TextView;

public final class DriverLauncher extends Activity {
    static final String EXTRA_DRIVER = "driver";
    static final String EXTRA_MESSAGE = "message";
    static final int RESULT_FAILED = RESULT_FIRST_USER + 1;
    private static final int REQUEST_TURNIP = 10;
    private static final int REQUEST_SYSTEM = 11;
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
        layout.addView(drivers);
        test = new Button(this);
        test.setText("Testar driver");
        test.setOnClickListener(v -> {
            fallbackMessage = null;
            openTest(drivers.getSelectedItemPosition());
        });
        layout.addView(test);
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
        Intent request = new Intent(this, system ? SystemRenderer.class : MainActivity.class);
        request.putExtra(EXTRA_DRIVER, selection);
        startActivityForResult(request, system ? REQUEST_SYSTEM : REQUEST_TURNIP);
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
        if (request != REQUEST_TURNIP && request != REQUEST_SYSTEM) return;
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
                    : "O processo Vulkan encerrou durante o teste." + diagnostic(":vulkan");
            status.setText(fallbackMessage == null ? message : fallbackMessage + "\n" + message);
        }
    }
}
