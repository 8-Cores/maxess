package org.maxess.projectionlab;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;

public final class ProjectionView extends View {
    private static native float[] nativeProject(float[] world, float[] view,
            float[] projection, float width, float height);
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float[] identity = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

    private static final class Sample {
        final String label, relation;
        final float x, y, z;
        final int color;
        Sample(String l, String r, float x, float y, float z, int c) {
            label=l; relation=r; this.x=x; this.y=y; this.z=z; color=c;
        }
    }
    private final Sample[] samples = {
        new Sample("LOCAL", "excluded", -0.55f, 0.25f, 0, 0xff64b5f6),
        new Sample("ALLY", "excluded", 0.10f, -0.20f, 0, 0xff81c784),
        new Sample("ENTITY A", "candidate", 0.48f, 0.30f, 0, 0xffffb74d),
        new Sample("ENTITY B", "candidate", -0.12f, -0.48f, 0, 0xffef9a9a)
    };

    public ProjectionView(Context context) { super(context); }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w=getWidth(), h=getHeight();
        canvas.drawColor(0xff10151c);
        paint.setColor(0xff293442); paint.setStrokeWidth(1f);
        for(int i=1;i<8;i++) canvas.drawLine(w*i/8f,0,w*i/8f,h,paint);
        for(int i=1;i<5;i++) canvas.drawLine(0,h*i/5f,w,h*i/5f,paint);
        paint.setColor(0xffe8edf2); paint.setTextSize(22f);
        canvas.drawText("PROJECTION LAB | SYNTHETIC INPUT ONLY",24,34,paint);
        paint.setTextSize(15f); paint.setColor(0xffaab7c4);
        canvas.drawText("JNI C matrix pipeline + Android Canvas renderer",24,58,paint);
        int row=0;
        for(Sample s:samples) {
            float[] p=nativeProject(new float[]{s.x,s.y,s.z},identity,identity,w,h);
            boolean valid=p!=null && p.length>=4 && p[3]>0.5f;
            float sx=valid?p[0]:-1000, sy=valid?p[1]:-1000;
            paint.setColor(s.color); paint.setStrokeWidth(2.5f);
            if(valid && "candidate".equals(s.relation))
                canvas.drawRect(new RectF(sx-27,sy-62,sx+27,sy+5),paint);
            if(valid) canvas.drawCircle(sx,sy,5f,paint);
            paint.setTextSize(14f);
            canvas.drawText(s.label+" ["+s.relation+"]",24,h-82+row*19,paint);
            row++;
        }
        paint.setColor(0xffaab7c4); paint.setTextSize(12f);
        canvas.drawText("Identity fixture validates mapping/drawing only; not live-game W2S accuracy.",24,h-20,paint);
    }
}
