package org.maxess.projectionlab;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.graphics.Color;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;

public final class MainActivity extends Activity {
    private TextView output;
    private Button runButton;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(24, 28, 24, 20);
        root.setBackgroundColor(Color.rgb(16, 21, 28));

        TextView title = new TextView(this);
        title.setText("مُحقّق سلامة واجهة الدرايفر");
        title.setTextColor(Color.WHITE);
        title.setTextSize(22);
        title.setGravity(Gravity.RIGHT);
        root.addView(title);

        TextView description = new TextView(this);
        description.setText(
            "اختبار اتصال /dev/phmeop ودقة القراءة على ذاكرة عملية الاختبار نفسها فقط. " +
            "لا يتصل التطبيق بعملية اللعبة ولا يقرأ ذاكرتها."
        );
        description.setTextColor(Color.LTGRAY);
        description.setTextSize(14);
        description.setPadding(0, 16, 0, 18);
        description.setGravity(Gravity.RIGHT);
        root.addView(description);

        runButton = new Button(this);
        runButton.setText("تشغيل اختبار الدرايفر");
        root.addView(runButton);

        output = new TextView(this);
        output.setTextColor(Color.rgb(190, 220, 200));
        output.setTextSize(13);
        output.setTextIsSelectable(true);
        output.setPadding(12, 12, 12, 12);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(output);
        LinearLayout.LayoutParams scrollParams =
            new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        scrollParams.topMargin = 16;
        root.addView(scroll, scrollParams);

        setContentView(root);
        output.setText("جاهز. امنح صلاحية root عند ظهور طلب KSU.");
        runButton.setOnClickListener(v -> runProbe());
    }

    private void runProbe() {
        runButton.setEnabled(false);
        output.setText("جارٍ تشغيل اختبار C بصلاحية root...");

        new Thread(() -> {
            String result;
            try {
                result = executeRootProbe();
            } catch (Exception e) {
                result = "APP_ERROR," + e.getClass().getSimpleName() +
                    "," + String.valueOf(e.getMessage());
            }
            final String finalResult = result;
            runOnUiThread(() -> {
                output.setText(finalResult);
                runButton.setEnabled(true);
            });
        }, "driver-selftest").start();
    }

    private String executeRootProbe() throws Exception {
        String selectedAbi = null;
        for (String abi : Build.SUPPORTED_ABIS) {
            if ("armeabi-v7a".equals(abi) || "arm64-v8a".equals(abi)) {
                selectedAbi = abi;
                break;
            }
        }
        if (selectedAbi == null) {
            return "APP_ERROR,unsupported_abi";
        }

        File executable = new File(
            getApplicationInfo().nativeLibraryDir,
            "libffth_driver_selftest.so"
        );
        if (!executable.isFile()) {
            return "APP_ERROR,helper_missing," + executable.getAbsolutePath();
        }

        Process process = new ProcessBuilder(
            "su", "-c", executable.getAbsolutePath()
        ).redirectErrorStream(true).start();

        StringBuilder log = new StringBuilder();
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(process.getInputStream()))) {
            String line;
            while ((line = reader.readLine()) != null) {
                log.append(line).append('\n');
            }
        }
        int exitCode = process.waitFor();
        log.append("HELPER_EXIT_CODE,").append(exitCode);
        log.append("\nHELPER_ABI,").append(selectedAbi);
        return log.toString();
    }
}
