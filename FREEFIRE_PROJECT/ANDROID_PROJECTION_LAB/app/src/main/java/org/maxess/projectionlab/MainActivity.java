package org.maxess.projectionlab;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

public final class MainActivity extends Activity {
    private static final int REQUEST_SNAPSHOT = 41;
    private TextView status;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER_HORIZONTAL);
        root.setPadding(dp(20), dp(28), dp(20), dp(20));
        root.setBackgroundColor(0xFF101722);

        TextView title = new TextView(this);
        title.setText("FFTH Projection Overlay");
        title.setTextColor(0xFFFFFFFF);
        title.setTextSize(22);
        root.addView(title);

        TextView note = new TextView(this);
        note.setText("عارض Android حقيقي فوق التطبيقات. اختر لقطة JSON تحتوي على مصفوفتي View وProjection والـViewport وأبعاد الشاشة وزوايا حدود ثلاثية الأبعاد. يحسب العارض الإسقاط من هذه القيم، ولا يعتمد على مستطيلات شاشة ثابتة.");
        note.setTextColor(0xFFB6C2D2);
        note.setTextSize(14);
        note.setPadding(0, dp(14), 0, dp(20));
        root.addView(note);

        Button load = new Button(this);
        load.setText("اختيار لقطة الإسقاط وتشغيل Overlay");
        root.addView(load);
        load.setOnClickListener(v -> {
            if (!Settings.canDrawOverlays(this)) {
                Intent p = new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(p);
                Toast.makeText(this, "امنح إذن الظهور فوق التطبيقات ثم اضغط الزر مجدداً.",
                        Toast.LENGTH_LONG).show();
                return;
            }
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            picker.addCategory(Intent.CATEGORY_OPENABLE);
            picker.setType("application/json");
            startActivityForResult(picker, REQUEST_SNAPSHOT);
        });


        Button live = new Button(this);
        live.setText("تشغيل القارئ الحي (Root + Termux)");
        root.addView(live);
        live.setOnClickListener(v -> {
            if (!Settings.canDrawOverlays(this)) {
                Intent p = new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(p);
                Toast.makeText(this, "امنح إذن الظهور فوق التطبيقات ثم اضغط الزر مجدداً.",
                        Toast.LENGTH_LONG).show();
                return;
            }
            Intent service = new Intent(this, ProjectionOverlayService.class);
            service.setAction(ProjectionOverlayService.ACTION_START_LIVE);
            if (Build.VERSION.SDK_INT >= 26) startForegroundService(service);
            else startService(service);
            status.setText("طُلب تشغيل القارئ المحلي بصلاحيات root.");
        });

        Button stop = new Button(this);
        stop.setText("إيقاف Overlay");
        root.addView(stop);
        stop.setOnClickListener(v -> {
            Intent i = new Intent(this, ProjectionOverlayService.class);
            i.setAction(ProjectionOverlayService.ACTION_STOP);
            startService(i);
            status.setText("تم طلب إيقاف طبقة العرض.");
        });

        status = new TextView(this);
        status.setTextColor(0xFFBDE8CE);
        status.setTextSize(13);
        status.setPadding(0, dp(18), 0, 0);
        status.setText("الحالة: بانتظار ملف لقطة.");
        root.addView(status);
        setContentView(root);
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_SNAPSHOT || resultCode != RESULT_OK ||
                data == null || data.getData() == null) return;
        try {
            String json = readText(data.getData());
            Intent service = new Intent(this, ProjectionOverlayService.class);
            service.setAction(ProjectionOverlayService.ACTION_START);
            service.putExtra(ProjectionOverlayService.EXTRA_SNAPSHOT, json);
            if (Build.VERSION.SDK_INT >= 26) startForegroundService(service);
            else startService(service);
            status.setText("أُرسلت اللقطة إلى خدمة Overlay.");
        } catch (Exception e) {
            status.setText("فشل تحميل اللقطة: " + e.getMessage());
        }
    }

    private String readText(Uri uri) throws Exception {
        try (InputStream in = getContentResolver().openInputStream(uri);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            if (in == null) throw new IllegalStateException("تعذر فتح الملف");
            byte[] b = new byte[8192];
            int n;
            while ((n = in.read(b)) != -1) {
                if (out.size() + n > 2 * 1024 * 1024)
                    throw new IllegalArgumentException("حجم اللقطة يتجاوز 2 MiB");
                out.write(b, 0, n);
            }
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private int dp(float v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }
}