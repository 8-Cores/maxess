package org.maxess.projectionlab;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.Locale;

public final class MainActivity extends Activity {
    private TextView summary;
    private BoxView boxView;
    private int scenario = 0;

    private static final class Sample {
        final String label;
        final float left, top, right, bottom;
        final int color;
        final String state;

        Sample(String label, float left, float top, float right, float bottom,
               int color, String state) {
            this.label = label;
            this.left = left;
            this.top = top;
            this.right = right;
            this.bottom = bottom;
            this.color = color;
            this.state = state;
        }
    }

    private final Sample[][] fixtures = new Sample[][] {
        {
            new Sample("LOCAL", .12f, .20f, .28f, .82f, 0xFF42D6A4, "ALIVE"),
            new Sample("FRIEND", .37f, .30f, .51f, .85f, 0xFF64A8FF, "ALIVE"),
            new Sample("UNCLASSIFIED", .62f, .16f, .78f, .76f, 0xFFFFC15C, "ALIVE"),
            new Sample("DEAD", .84f, .38f, .98f, .94f, 0xFFFF7272, "DEAD")
        },
        {
            new Sample("LOCAL", .02f, .12f, .19f, .72f, 0xFF42D6A4, "ALIVE"),
            new Sample("FRIEND", .29f, .24f, .45f, .90f, 0xFF64A8FF, "ALIVE"),
            new Sample("UNCLASSIFIED", .54f, .10f, .70f, .67f, 0xFFFFC15C, "ALIVE"),
            new Sample("DEAD", .88f, .28f, 1.08f, .88f, 0xFFFF7272, "DEAD")
        },
        {
            new Sample("LOCAL", .20f, .18f, .36f, .80f, 0xFF42D6A4, "ALIVE"),
            new Sample("FRIEND", .44f, .22f, .60f, .84f, 0xFF64A8FF, "ALIVE"),
            new Sample("UNCLASSIFIED", .70f, .08f, .86f, .62f, 0xFFFFC15C, "ALIVE")
        }
    };

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(18), dp(22), dp(18), dp(18));
        root.setBackgroundColor(Color.rgb(14, 19, 27));

        TextView title = new TextView(this);
        title.setText("مختبر عرض الصناديق ثنائية الأبعاد");
        title.setTextColor(Color.WHITE);
        title.setTextSize(21);
        title.setGravity(Gravity.RIGHT);
        root.addView(title);

        TextView note = new TextView(this);
        note.setText("عارض Android لاختبار هندسة الصندوق، القصّ، التسميات وحالات الاختبار. " +
                "المدخلات أدناه اصطناعية ومحفوظة؛ لا يوجد اتصال باللعبة أو قراءة لذاكرتها.");
        note.setTextColor(0xFFADB8C7);
        note.setTextSize(13);
        note.setGravity(Gravity.RIGHT);
        note.setPadding(0, dp(10), 0, dp(14));
        root.addView(note);

        boxView = new BoxView();
        LinearLayout.LayoutParams canvasParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        canvasParams.bottomMargin = dp(12);
        root.addView(boxView, canvasParams);

        Button next = new Button(this);
        next.setText("تبديل لقطة الاختبار");
        root.addView(next);
        next.setOnClickListener(v -> {
            scenario = (scenario + 1) % fixtures.length;
            boxView.invalidate();
            updateSummary();
        });

        Button validate = new Button(this);
        validate.setText("التحقق من بيانات الرسم");
        root.addView(validate);
        validate.setOnClickListener(v -> updateSummary());

        summary = new TextView(this);
        summary.setTextColor(0xFFBDE8CE);
        summary.setTextSize(13);
        summary.setTextIsSelectable(true);
        summary.setGravity(Gravity.RIGHT);
        summary.setPadding(dp(4), dp(12), dp(4), dp(4));
        root.addView(summary);

        setContentView(root);
        updateSummary();
    }

    private void updateSummary() {
        Sample[] samples = fixtures[scenario];
        int valid = 0, invalid = 0, clipped = 0;
        for (Sample s : samples) {
            boolean finite = finite(s.left) && finite(s.top) &&
                    finite(s.right) && finite(s.bottom);
            boolean ordered = s.right > s.left && s.bottom > s.top;
            if (finite && ordered) {
                valid++;
                if (s.left < 0f || s.top < 0f || s.right > 1f || s.bottom > 1f)
                    clipped++;
            } else {
                invalid++;
            }
        }
        summary.setText(String.format(Locale.US,
                "لقطة %d/%d\nالكيانات: %d | الصناديق الصالحة: %d | غير الصالحة: %d\n" +
                "صناديق تتجاوز حدود الإطار وتحتاج قصّاً: %d\n" +
                "PASS: فحص القيم والترتيب الهندسي فقط — لا يثبت صحة الإسقاط أو مصدر البيانات.",
                scenario + 1, fixtures.length, samples.length, valid, invalid, clipped));
    }

    private static boolean finite(float value) {
        return !Float.isNaN(value) && !Float.isInfinite(value);
    }

    private int dp(float value) {
        return (int) (value * getResources().getDisplayMetrics().density + 0.5f);
    }

    private final class BoxView extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF frame = new RectF();

        BoxView() {
            super(MainActivity.this);
            setLayerType(View.LAYER_TYPE_SOFTWARE, null);
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float pad = dp(12);
            frame.set(pad, pad, getWidth() - pad, getHeight() - pad);

            paint.setColor(0xFF192433);
            paint.setStyle(Paint.Style.FILL);
            canvas.drawRoundRect(frame, dp(12), dp(12), paint);

            canvas.save();
            canvas.clipRect(frame);
            paint.setColor(0xFF344255);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dp(1));
            canvas.drawRect(frame, paint);

            for (Sample sample : fixtures[scenario]) {
                if (!finite(sample.left) || !finite(sample.top) ||
                        !finite(sample.right) || !finite(sample.bottom) ||
                        sample.right <= sample.left || sample.bottom <= sample.top)
                    continue;

                float width = frame.width(), height = frame.height();
                RectF box = new RectF(
                        frame.left + sample.left * width,
                        frame.top + sample.top * height,
                        frame.left + sample.right * width,
                        frame.top + sample.bottom * height);

                paint.setColor(sample.color);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(dp(2));
                canvas.drawRect(box, paint);

                paint.setStyle(Paint.Style.FILL);
                paint.setTextSize(dp(10));
                paint.setFakeBoldText(true);
                float labelY = Math.max(frame.top + dp(12), box.top - dp(5));
                canvas.drawText(sample.label, Math.max(frame.left + dp(3), box.left),
                        labelY, paint);

                paint.setTextSize(dp(9));
                paint.setFakeBoldText(false);
                canvas.drawText(sample.state, Math.max(frame.left + dp(3), box.left),
                        Math.min(frame.bottom - dp(3), box.bottom + dp(12)), paint);
            }
            canvas.restore();

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0xFF8998AA);
            paint.setTextSize(dp(10));
            canvas.drawText("SYNTHETIC SCREEN-SPACE FIXTURE", pad, getHeight() - dp(2), paint);
        }
    }
}
