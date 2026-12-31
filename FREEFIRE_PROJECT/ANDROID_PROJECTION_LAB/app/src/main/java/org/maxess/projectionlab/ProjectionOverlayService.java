package org.maxess.projectionlab;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.os.Build;
import android.os.IBinder;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import android.os.Handler;
import android.os.Looper;
import java.util.ArrayList;
import java.util.List;

public final class ProjectionOverlayService extends Service {
    public static final String ACTION_START = "org.maxess.projectionlab.action.START_OVERLAY";
    public static final String ACTION_STOP = "org.maxess.projectionlab.action.STOP_OVERLAY";
    public static final String ACTION_START_LIVE = "org.maxess.projectionlab.action.START_LIVE_READER";
    public static final String EXTRA_SNAPSHOT = "snapshot_json";
    private static final String CHANNEL = "projection_overlay";
    private WindowManager wm;
    private ProjectionView overlay;
    private volatile boolean liveRunning;
    private volatile Process readerProcess;
    private Thread readerThread;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private static final String ROOT_READER_PATH = "/data/local/tmp/ffth_projection_reader";

    @Override public void onCreate() {
        super.onCreate();
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel c = new NotificationChannel(
                    CHANNEL, "Projection Overlay", NotificationManager.IMPORTANCE_LOW);
            getSystemService(NotificationManager.class).createNotificationChannel(c);
        }
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            stopLiveReader();
            removeOverlay();
            stopForeground(true);
            stopSelf();
            return START_NOT_STICKY;
        }
        if (intent == null) {
            stopSelf();
            return START_NOT_STICKY;
        }

        if (ACTION_START_LIVE.equals(intent.getAction())) {
            startForeground(7, notification());
            if (!Settings.canDrawOverlays(this)) {
                stopSelf();
                return START_NOT_STICKY;
            }
            ensureOverlay();
            overlay.setLiveStatus("ROOT READER: STARTING");
            startLiveReader();
            return START_STICKY;
        }

        if (!ACTION_START.equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }

        stopLiveReader();
        startForeground(7, notification());
        if (!Settings.canDrawOverlays(this)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        try {
            Snapshot snapshot = Snapshot.parse(intent.getStringExtra(EXTRA_SNAPSHOT));
            ensureOverlay();
            overlay.setSnapshot(snapshot);
        } catch (Exception e) {
            ensureOverlay();
            overlay.setError(e.getMessage());
        }
        return START_NOT_STICKY;
    }


    private void startLiveReader() {
        if (readerThread != null && readerThread.isAlive()) return;
        liveRunning = true;
        readerThread = new Thread(() -> {
            try {
                File bundledReader = stageBundledReader();
                String rootCommand = "cp " + bundledReader.getAbsolutePath() +
                        " " + ROOT_READER_PATH + " && chmod 700 " + ROOT_READER_PATH +
                        " && exec " + ROOT_READER_PATH;
                Process p = new ProcessBuilder("su", "-c", rootCommand).start();
                readerProcess = p;
                final StringBuilder stderrTail = new StringBuilder();
                Thread stderrDrainer = new Thread(() -> {
                    try (BufferedReader err = new BufferedReader(
                            new InputStreamReader(p.getErrorStream()))) {
                        String errLine;
                        while ((errLine = err.readLine()) != null) {
                            synchronized (stderrTail) {
                                stderrTail.append(errLine).append('\n');
                                while (stderrTail.length() > 2048) {
                                    int cut = stderrTail.indexOf("\n");
                                    if (cut < 0) {
                                        stderrTail.delete(0, stderrTail.length() - 2048);
                                        break;
                                    }
                                    stderrTail.delete(0, cut + 1);
                                }
                            }
                        }
                    } catch (Exception ignored) {}
                }, "ffth-reader-stderr");
                stderrDrainer.setDaemon(true);
                stderrDrainer.start();

                try (BufferedReader in = new BufferedReader(
                        new InputStreamReader(p.getInputStream()))) {
                    String line;
                    while (liveRunning && (line = in.readLine()) != null) {
                        try {
                            JSONObject sample = new JSONObject(line);
                            if (!sample.optBoolean("ok", false)) {
                                String error = sample.optString("error", "READER_ERROR");
                                postLiveStatus("ROOT READER: " + error);
                                continue;
                            }
                            Snapshot liveFrame = Snapshot.parseLive(sample);
                            int dirty = sample.optInt("view_dirty", -1);
                            int pDirty = sample.optInt("projection_dirty", -1);
                            String state = "LIVE BOX TEST  PID " + sample.optInt("pid") +
                                    "  BOXES " + liveFrame.entities.size() +
                                    "  DICT " + sample.optInt("dictionary_count") +
                                    "\\nBOUNDS: PROVISIONAL TEST DIMENSIONS" +
                                    "  VIEW DIRTY " + dirty + "  PROJ DIRTY " + pDirty;
                            postLiveFrame(liveFrame, state);
                        } catch (Exception parseError) {
                            postLiveStatus("ROOT READER: JSON_PARSE_ERROR");
                        }
                    }
                }
                int exit = p.waitFor();
                if (liveRunning) {
                    String diagnostic;
                    synchronized (stderrTail) {
                        diagnostic = stderrTail.toString().trim();
                    }
                    postLiveStatus("ROOT READER EXIT: " + exit +
                            (diagnostic.isEmpty() ? "" : "\n" + diagnostic));
                }
            } catch (Exception e) {
                postLiveStatus("ROOT READER START FAILED: " +
                        e.getClass().getSimpleName() + ": " + e.getMessage());
            } finally {
                readerProcess = null;
                if (liveRunning) {
                    liveRunning = false;
                    postLiveStatus("ROOT READER STOPPED");
                }
            }
        }, "ffth-root-reader");
        readerThread.setDaemon(true);
        readerThread.start();
    }

    private File stageBundledReader() throws IOException {
        File staged = new File(getFilesDir(), "th_live_reader_jsonl_probe");
        try (InputStream in = getAssets().open("th_live_reader_jsonl_probe");
             FileOutputStream out = new FileOutputStream(staged, false)) {
            byte[] buffer = new byte[16384];
            int n;
            while ((n = in.read(buffer)) != -1) out.write(buffer, 0, n);
            out.getFD().sync();
        }
        if (!staged.setReadable(true, true) || !staged.setExecutable(true, true))
            throw new IOException("cannot stage bundled native reader");
        return staged;
    }

    private void postLiveStatus(String value) {
        mainHandler.post(() -> {
            if (overlay != null) overlay.setLiveStatus(value);
        });
    }

    private void postLiveFrame(Snapshot frame, String value) {
        mainHandler.post(() -> {
            if (overlay != null) overlay.setLiveFrame(frame, value);
        });
    }

    private void stopLiveReader() {
        liveRunning = false;
        Process p = readerProcess;
        readerProcess = null;
        if (p != null) p.destroy();
        Thread t = readerThread;
        readerThread = null;
        if (t != null) t.interrupt();
    }

    private Notification notification() {
        Notification.Builder b = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL) : new Notification.Builder(this);
        return b.setSmallIcon(android.R.drawable.ic_menu_view)
                .setContentTitle("Projection Overlay")
                .setContentText("Bundled ARM64 root reader and offline snapshot renderer")
                .setOngoing(true).build();
    }

    private void ensureOverlay() {
        if (overlay != null) return;
        overlay = new ProjectionView();
        int type = Build.VERSION.SDK_INT >= 26
                ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
                : WindowManager.LayoutParams.TYPE_PHONE;
        int flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN;
        WindowManager.LayoutParams p = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.MATCH_PARENT,
                type, flags, PixelFormat.TRANSLUCENT);
        p.gravity = Gravity.TOP | Gravity.START;
        wm.addView(overlay, p);
    }

    private void removeOverlay() {
        if (overlay != null) {
            try { wm.removeView(overlay); } catch (Exception ignored) {}
            overlay = null;
        }
    }

    @Override public void onDestroy() {
        stopLiveReader();
        removeOverlay();
        super.onDestroy();
    }
    @Override public IBinder onBind(Intent intent) { return null; }

    private final class ProjectionView extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private Snapshot snapshot;
        private String error;
        private String liveStatus;

        ProjectionView() {
            super(ProjectionOverlayService.this);
            setLayerType(View.LAYER_TYPE_HARDWARE, null);
        }
        void setSnapshot(Snapshot s) { snapshot = s; error = null; liveStatus = null; postInvalidate(); }
        void setError(String e) { error = e == null ? "invalid snapshot" : e; liveStatus = null; postInvalidate(); }
        void setLiveStatus(String value) { liveStatus = value; snapshot = null; error = null; postInvalidate(); }
        void setLiveFrame(Snapshot value, String status) {
            snapshot = value;
            liveStatus = status;
            error = null;
            postInvalidate();
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (error != null) {
                status(canvas, "SNAPSHOT ERROR: " + error, Color.RED);
                return;
            }
            if (snapshot == null) {
                status(canvas, liveStatus == null ? "WAITING FOR SNAPSHOT" : liveStatus,
                        liveStatus == null ? Color.YELLOW : 0xFFBDE8CE);
                return;
            }
            canvas.save();
            canvas.scale(getWidth() / (float) snapshot.width,
                    getHeight() / (float) snapshot.height);
            int count = 0;
            for (Entity e : snapshot.entities) {
                float[] b = projectBounds(e.corners, snapshot);
                if (b == null) continue;
                rect.set(b[0], b[1], b[2], b[3]);
                if (rect.width() < 1f || rect.height() < 1f) continue;
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f);
                paint.setColor(e.color);
                canvas.drawRect(rect, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setTextSize(18f);
                paint.setFakeBoldText(true);
                canvas.drawText(e.label, rect.left, Math.max(18f, rect.top - 6f), paint);
                paint.setFakeBoldText(false);
                paint.setTextSize(15f);
                canvas.drawText(e.state, rect.left,
                        Math.min(snapshot.height - 4f, rect.bottom + 18f), paint);
                count++;
            }
            canvas.restore();
            status(canvas, liveStatus != null ? liveStatus :
                    ("MATRIX SNAPSHOT | boxes " + count + "/" + snapshot.entities.size()),
                    0xFFBDE8CE);
        }

        private float[] projectBounds(float[][] corners, Snapshot s) {
            float minX = Float.POSITIVE_INFINITY, minY = Float.POSITIVE_INFINITY;
            float maxX = Float.NEGATIVE_INFINITY, maxY = Float.NEGATIVE_INFINITY;
            for (float[] p : corners) {
                float[] v = mul(s.view, new float[]{p[0], p[1], p[2], 1f});
                float[] c = mul(s.projection, v);
                if (!finite(c[3]) || c[3] <= 0.00001f) return null;
                float nx = c[0] / c[3], ny = c[1] / c[3];
                if (!finite(nx) || !finite(ny)) return null;
                float u = s.viewport[0] + (nx + 1f) * 0.5f * s.viewport[2];
                float vb = s.viewport[1] + (ny + 1f) * 0.5f * s.viewport[3];
                float x = u * s.width;
                float y = (1f - vb) * s.height;
                if (!finite(x) || !finite(y)) return null;
                minX = Math.min(minX, x); minY = Math.min(minY, y);
                maxX = Math.max(maxX, x); maxY = Math.max(maxY, y);
            }
            if (!finite(minX) || !finite(minY) || !finite(maxX) || !finite(maxY))
                return null;
            return new float[]{minX, minY, maxX, maxY};
        }

        private void status(Canvas c, String text, int color) {
            float d = getResources().getDisplayMetrics().density;
            String[] lines = text.split("\\n");
            float lineHeight = 17f * d;
            float height = (lines.length * lineHeight) + 12f * d;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0x99000000);
            c.drawRect(0, 0, getWidth(), height, paint);
            paint.setColor(color);
            paint.setTextSize(11.5f * d);
            for (int i = 0; i < lines.length; i++)
                c.drawText(lines[i], 10f * d, (16f * d) + i * lineHeight, paint);
        }
    }

    private static float[] mul(float[] m, float[] v) {
        float[] o = new float[4];
        // Unity Matrix4x4 raw storage is column-major; multiply by a column vector.
        for (int r = 0; r < 4; r++)
            o[r] = m[r] * v[0] + m[4+r] * v[1] + m[8+r] * v[2] + m[12+r] * v[3];
        return o;
    }
    private static boolean finite(float x) { return !Float.isNaN(x) && !Float.isInfinite(x); }

    private static final class Snapshot {
        final float[] view, projection, viewport;
        final int width, height;
        final List<Entity> entities;
        Snapshot(float[] v, float[] p, float[] r, int w, int h, List<Entity> e) {
            view=v; projection=p; viewport=r; width=w; height=h; entities=e;
        }
        /*
         * Live reader supplies a root XYZ anchor, not measured collider bounds.
         * These dimensions are deliberately provisional test geometry and are
         * isolated here so they can be replaced by measured entity bounds.
         */
        static Snapshot parseLive(JSONObject root) throws Exception {
            if (!"WORLD_POSITION_ROOT".equals(root.optString("xyz_semantics", "")))
                throw new IllegalArgumentException("unknown XYZ semantics");
            float[] view = floats(root.getJSONArray("view"), 16, "view");
            float[] proj = floats(root.getJSONArray("projection"), 16, "projection");
            float[] vp = floats(root.getJSONArray("viewport"), 4, "viewport");
            JSONArray display = root.getJSONArray("display");
            if (display.length() != 2) throw new IllegalArgumentException("display needs [width,height]");
            int w = display.getInt(0), h = display.getInt(1);
            if (w <= 0 || h <= 0 || vp[2] <= 0f || vp[3] <= 0f)
                throw new IllegalArgumentException("invalid display or viewport");
            JSONArray src = root.getJSONArray("entities");
            if (src.length() > 128) throw new IllegalArgumentException("entity limit is 128");
            final float halfWidth = 0.24f;
            final float halfDepth = 0.24f;
            final float testHeight = 1.70f;
            List<Entity> entities = new ArrayList<>();
            for (int i = 0; i < src.length(); i++) {
                JSONObject item = src.getJSONObject(i);
                float[] p = floats(item.getJSONArray("xyz"), 3, "entity xyz");
                float x = p[0], y = p[1], z = p[2];
                float[][] corners = new float[][] {
                    {x-halfWidth,y,z-halfDepth}, {x+halfWidth,y,z-halfDepth},
                    {x+halfWidth,y,z+halfDepth}, {x-halfWidth,y,z+halfDepth},
                    {x-halfWidth,y+testHeight,z-halfDepth}, {x+halfWidth,y+testHeight,z-halfDepth},
                    {x+halfWidth,y+testHeight,z+halfDepth}, {x-halfWidth,y+testHeight,z+halfDepth}
                };
                entities.add(new Entity("#" + item.optInt("dictionary_index"),
                        "TEST BOUNDS", Color.rgb(70, 220, 150), corners));
            }
            return new Snapshot(view, proj, vp, w, h, entities);
        }

        static Snapshot parse(String text) throws Exception {
            if (text == null || text.isEmpty()) throw new IllegalArgumentException("empty JSON");
            JSONObject root = new JSONObject(text);
            if (root.optInt("schema", -1) != 1)
                throw new IllegalArgumentException("schema must equal 1");
            float[] view = floats(root.getJSONArray("view"), 16, "view");
            float[] proj = floats(root.getJSONArray("projection"), 16, "projection");
            float[] vp = floats(root.getJSONArray("viewport"), 4, "viewport");
            JSONArray display = root.getJSONArray("display");
            if (display.length()!=2) throw new IllegalArgumentException("display needs [width,height]");
            int w=display.getInt(0), h=display.getInt(1);
            if (w<=0 || h<=0 || vp[2]<=0 || vp[3]<=0)
                throw new IllegalArgumentException("invalid display or viewport");
            JSONArray src=root.getJSONArray("entities");
            if (src.length()>128) throw new IllegalArgumentException("entity limit is 128");
            List<Entity> entities=new ArrayList<>();
            for (int i=0;i<src.length();i++) {
                JSONObject item=src.getJSONObject(i);
                JSONArray ca=item.getJSONArray("corners");
                if (ca.length()!=8) throw new IllegalArgumentException("each entity needs 8 corners");
                float[][] corners=new float[8][];
                for (int k=0;k<8;k++) corners[k]=floats(ca.getJSONArray(k),3,"corner");
                int color=Color.parseColor(item.optString("color","#55D6A4"));
                entities.add(new Entity(item.optString("label","ENTITY"),
                        item.optString("state","UNKNOWN"),color,corners));
            }
            return new Snapshot(view,proj,vp,w,h,entities);
        }
        static float[] floats(JSONArray a,int n,String name) throws Exception {
            if (a.length()!=n) throw new IllegalArgumentException(name+" needs "+n+" values");
            float[] out=new float[n];
            for(int i=0;i<n;i++){
                out[i]=(float)a.getDouble(i);
                if(!finite(out[i])) throw new IllegalArgumentException(name+" has non-finite value");
            }
            return out;
        }
    }
    private static final class Entity {
        final String label,state; final int color; final float[][] corners;
        Entity(String l,String s,int c,float[][] p){label=l;state=s;color=c;corners=p;}
    }
}