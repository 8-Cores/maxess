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

public final class MainActivity extends Activity {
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
        note.setText("قارئ Native ARM64 مدمج داخل APK. يقرأ أبعاد كل كيان من CharacterController، يستبعد المحلي والأصدقاء والحالات ذات أبعاد الموت، ثم يرسل إطارًا ثنائيًا إلى طبقة الإسقاط. يتطلب صلاحية Root وإذن الظهور فوق التطبيقات.");
        note.setTextColor(0xFFB6C2D2);
        note.setTextSize(14);
        note.setPadding(0, dp(14), 0, dp(20));
        root.addView(note);

        Button live = new Button(this);
        live.setText("تشغيل الاختبار الحي (Root)");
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
            status.setText("طُلب تشغيل القارئ الثنائي المضمّن بصلاحيات Root.");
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
        status.setText("الحالة: بانتظار تشغيل القارئ.");
        root.addView(status);
        setContentView(root);
    }

    private int dp(float value) {
        return (int)(value * getResources().getDisplayMetrics().density + 0.5f);
    }
}
