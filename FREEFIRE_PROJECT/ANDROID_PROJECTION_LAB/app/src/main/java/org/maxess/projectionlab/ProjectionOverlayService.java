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
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;
import java.io.ByteArrayOutputStream;
import java.io.BufferedInputStream;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

public final class ProjectionOverlayService extends Service {
    public static final String ACTION_START = "org.maxess.projectionlab.action.START_OVERLAY";
    public static final String ACTION_STOP = "org.maxess.projectionlab.action.STOP_OVERLAY";
    public static final String ACTION_STREAM = "org.maxess.projectionlab.action.START_LOCAL_STREAM";
    public static final int STREAM_PORT = 47621;
    private static final int MAX_LINE_BYTES = 2 * 1024 * 1024;
    public static final String EXTRA_SNAPSHOT = "snapshot_json";
    private static final String CHANNEL = "projection_overlay";
    private WindowManager wm;
    private ProjectionView overlay;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private volatile ServerSocket streamServer;
    private volatile Socket streamClient;
    private volatile Thread streamThread;
    private volatile boolean stopping;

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
            stopping = true;
            stopStream();
            removeOverlay();
            stopForeground(true);
            stopSelf();
            return START_NOT_STICKY;
        }
        if (intent == null || (!ACTION_START.equals(intent.getAction()) && !ACTION_STREAM.equals(intent.getAction()))) {
            stopSelf();
            return START_NOT_STICKY;
        }

        startForeground(7, notification());
        if (!Settings.canDrawOverlays(this)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        ensureOverlay();
        if (ACTION_STREAM.equals(intent.getAction())) {
            stopping = false;
            overlay.setStreamState("Starting loopback listener :" + STREAM_PORT);
            startStream();
        } else {
            try {
                Snapshot snapshot = Snapshot.parse(intent.getStringExtra(EXTRA_SNAPSHOT));
                overlay.setSnapshot(snapshot);
            } catch (Exception e) {
                overlay.setError(e.getMessage());
            }
        }
        return START_NOT_STICKY;
    }

    private Notification notification() {
        Notification.Builder b = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL) : new Notification.Builder(this);
        return b.setSmallIcon(android.R.drawable.ic_menu_view)
                .setContentTitle("Projection Overlay")
                .setContentText("Local telemetry stream / matrix renderer")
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

    private void startStream() {
        if (streamThread != null && streamThread.isAlive()) return;
        streamThread = new Thread(() -> {
            try (ServerSocket server = new ServerSocket(STREAM_PORT, 1, InetAddress.getLoopbackAddress())) {
                streamServer = server;
                postStreamState("Listening on 127.0.0.1:" + STREAM_PORT);
                while (!server.isClosed() && !stopping) {
                    try (Socket client = server.accept()) {
                        streamClient = client;
                        client.setTcpNoDelay(true);
                        postStreamState("Connected: " + client.getInetAddress().getHostAddress());
                        InputStream input = new BufferedInputStream(client.getInputStream());
                        while (!client.isClosed() && !stopping) {
                            String line = readBoundedLine(input);
                            if (line == null) break;
                            if (line.isEmpty()) continue;
                            try {
                                Snapshot snapshot = Snapshot.parse(line);
                                mainHandler.post(() -> { if (overlay != null) overlay.setSnapshot(snapshot); });
                            } catch (Exception badFrame) {
                                postStreamState("Rejected frame: " + safeMessage(badFrame));
                            }
                        }
                        streamClient = null;
                        if (!stopping) postStreamState("Sender disconnected; waiting for reconnect");
                    }
                }
            } catch (Exception e) {
                if (!stopping) postStreamState("Stream stopped: " + safeMessage(e));
            } finally {
                streamServer = null;
                streamClient = null;
                streamThread = null;
            }
        }, "ffth-local-telemetry");
        streamThread.setDaemon(true);
        streamThread.start();
    }

    private void postStreamState(String message) {
        mainHandler.post(() -> { if (overlay != null) overlay.setStreamState(message); });
    }

    private static String safeMessage(Exception e) {
        String message = e.getMessage();
        return message == null ? e.getClass().getSimpleName() : message;
    }

    private static String readBoundedLine(InputStream in) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        int value;
        while ((value = in.read()) != -1) {
            if (value == '\n') break;
            if (value != '\r') {
                if (out.size() >= MAX_LINE_BYTES) throw new IllegalArgumentException("frame exceeds 2 MiB");
                out.write(value);
            }
        }
        if (value == -1 && out.size() == 0) return null;
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    private void stopStream() {
        try { if (streamClient != null) streamClient.close(); } catch (Exception ignored) {}
        try { if (streamServer != null) streamServer.close(); } catch (Exception ignored) {}
        if (streamThread != null) streamThread.interrupt();
        streamClient = null;
        streamServer = null;
    }

    private void removeOverlay() {
        if (overlay != null) {
            try { wm.removeView(overlay); } catch (Exception ignored) {}
            overlay = null;
        }
    }

    @Override public void onDestroy() {
        stopping = true;
        stopStream();
        removeOverlay();
        super.onDestroy();
    }
    @Override public IBinder onBind(Intent intent) { return null; }

    private final class ProjectionView extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private Snapshot snapshot;
        private String error;
        private String streamState = "Offline replay input";

        ProjectionView() {
            super(ProjectionOverlayService.this);
            setLayerType(View.LAYER_TYPE_HARDWARE, null);
        }
        void setSnapshot(Snapshot s) { snapshot = s; error = null; streamState = "LIVE LOCAL STREAM"; postInvalidate(); }
        void setError(String e) { error = e == null ? "invalid snapshot" : e; postInvalidate(); }
        void setStreamState(String state) { streamState = state; postInvalidate(); }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (error != null) {
                status(canvas, "SNAPSHOT ERROR: " + error, Color.RED);
                return;
            }
            if (snapshot == null) {
                status(canvas, streamState, Color.YELLOW);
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
            status(canvas, streamState + " | boxes " + count + "/" +
                    snapshot.entities.size(), 0xFFBDE8CE);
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
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0x99000000);
            c.drawRect(0, 0, getWidth(), 34f * d, paint);
            paint.setColor(color);
            paint.setTextSize(13f * d);
            c.drawText(text, 10f * d, 23f * d, paint);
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