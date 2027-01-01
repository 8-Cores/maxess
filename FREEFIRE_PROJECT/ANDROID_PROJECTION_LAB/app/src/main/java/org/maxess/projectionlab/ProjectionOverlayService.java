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
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.List;

public final class ProjectionOverlayService extends Service {
    public static final String ACTION_STOP = "org.maxess.projectionlab.action.STOP_OVERLAY";
    public static final String ACTION_START_LIVE = "org.maxess.projectionlab.action.START_LIVE_READER";
    private static final String CHANNEL = "projection_overlay";
    private static final int FRAME_MAGIC = 0x48544646;
    private static final int FRAME_HEADER_BYTES = 184;
    private static final int ENTITY_BYTES = 40;
    private static final int MAX_ENTITIES = 128;
    private WindowManager wm;
    private ProjectionView overlay;
    private volatile boolean liveRunning;
    private volatile Process readerProcess;
    private Thread readerThread;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Object uiQueueLock = new Object();
    private Snapshot pendingFrame;
    private String pendingUiStatus;
    private boolean uiUpdatePosted;
    private final Runnable uiDrain = () -> {
        Snapshot frame;
        String status;
        synchronized (uiQueueLock) {
            frame = pendingFrame;
            status = pendingUiStatus;
            pendingFrame = null;
            pendingUiStatus = null;
            uiUpdatePosted = false;
        }
        if (overlay != null) {
            if (frame != null) {
                overlay.setVisibility(View.VISIBLE);
                overlay.setLiveFrame(frame, status);
            } else if (status != null) {
                if (status.endsWith("GAME PAUSED")) overlay.setVisibility(View.INVISIBLE);
                else overlay.setVisibility(View.VISIBLE);
                overlay.setLiveStatus(status);
            }
        }
    };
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
        if (intent == null || !ACTION_START_LIVE.equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        startForeground(7, notification());
        if (!Settings.canDrawOverlays(this)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        ensureOverlay();
        overlay.setLiveStatus("ROOT BINARY READER: STARTING");
        startLiveReader();
        return START_STICKY;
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
                        String line;
                        while ((line = err.readLine()) != null) {
                            synchronized (stderrTail) {
                                stderrTail.append(line).append('\n');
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

                try (DataInputStream in = new DataInputStream(p.getInputStream())) {
                    while (liveRunning) {
                        Snapshot frame = readFrame(in);
                        if (frame.status != 0) {
                            postLiveStatus("ROOT READER: " + frame.errorText());
                            continue;
                        }
                        String state = "LIVE BOUNDS  PID " + frame.pid +
                                "  BOXES " + frame.entities.size() +
                                "  DICT " + frame.dictionaryCount +
                                "  TARGET 30 HZ" +
                                "\nVIEW DIRTY " + frame.viewDirty +
                                "  PROJ DIRTY " + frame.projectionDirty;
                        postLiveFrame(frame, state);
                    }
                } catch (IOException streamEnd) {
                    if (liveRunning) throw streamEnd;
                }
                int exit = p.waitFor();
                if (liveRunning) {
                    String diagnostic;
                    synchronized (stderrTail) { diagnostic = stderrTail.toString().trim(); }
                    postLiveStatus("ROOT READER EXIT: " + exit +
                            (diagnostic.isEmpty() ? "" : "\n" + diagnostic));
                }
            } catch (Exception e) {
                postLiveStatus("ROOT READER FAILED: " +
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

    private Snapshot readFrame(DataInputStream in) throws IOException {
        byte[] header = new byte[FRAME_HEADER_BYTES];
        in.readFully(header);
        ByteBuffer b = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN);
        int magic = b.getInt();
        int version = (b.getShort() & 0xFFFF);
        int headerBytes = Short.toUnsignedInt(b.getShort());
        int status = b.getInt();
        int pid = b.getInt();
        int camera = b.getInt();
        int dictionaryCount = b.getInt();
        int width = b.getInt();
        int height = b.getInt();
        int viewDirty = (b.get() & 0xFF);
        int projectionDirty = Byte.toUnsignedInt(b.get());
        b.getShort();
        if (magic != FRAME_MAGIC || version != 1 || headerBytes != FRAME_HEADER_BYTES)
            throw new IOException("BINARY_PROTOCOL_MISMATCH");
        if (status != 0) return Snapshot.error(status);
        if (width <= 0 || height <= 0) throw new IOException("INVALID_DISPLAY_SIZE");

        float[] view = getFloats(b, 16);
        float[] projection = getFloats(b, 16);
        float[] viewport = getFloats(b, 4);
        int count = b.getInt();
        if (count < 0 || count > MAX_ENTITIES) throw new IOException("INVALID_ENTITY_COUNT");

        List<Entity> entities = new ArrayList<>(count);
        byte[] record = new byte[ENTITY_BYTES];
        for (int i = 0; i < count; i++) {
            in.readFully(record);
            ByteBuffer e = ByteBuffer.wrap(record).order(ByteOrder.LITTLE_ENDIAN);
            int dictionaryIndex = e.getInt();
            int entityFlags = e.getInt();
            float x = e.getFloat(), y = e.getFloat(), z = e.getFloat();
            float bodyHeight = e.getFloat(), radius = e.getFloat();
            float cx = e.getFloat(), cy = e.getFloat(), cz = e.getFloat();
            if ((entityFlags & 4) == 0 || !finite(bodyHeight) || !finite(radius) ||
                    bodyHeight <= 0f || radius <= 0f ||
                    !finite(cx) || !finite(cy) || !finite(cz) ||
                    Math.abs(cx) > 0.05f || Math.abs(cz) > 0.05f) continue;
            entities.add(makeEntity(dictionaryIndex, x, y, z, bodyHeight, radius));
        }
        return new Snapshot(status, pid, camera, dictionaryCount, viewDirty,
                projectionDirty, view, projection, viewport, width, height, entities);
    }

    private static float[] getFloats(ByteBuffer b, int count) throws IOException {
        float[] out = new float[count];
        for (int i = 0; i < count; i++) {
            out[i] = b.getFloat();
            if (!finite(out[i])) throw new IOException("NONFINITE_CAMERA_MATRIX");
        }
        return out;
    }

    private static Entity makeEntity(int index, float x, float y, float z,
            float height, float radius) {
        /* Top follows Player.GetCharacterControllerTopPosition in Legacy-CCT mode.
         * Bottom=root is the current provisional lower anchor; controller Transform
         * equivalence still requires a separate Component.get_transform check. */
        float centerX = x, centerZ = z;
        float bottom = y;
        float top = y + height;
        float[][] corners = new float[][] {
            {centerX-radius,bottom,centerZ-radius}, {centerX+radius,bottom,centerZ-radius},
            {centerX+radius,bottom,centerZ+radius}, {centerX-radius,bottom,centerZ+radius},
            {centerX-radius,top,centerZ-radius}, {centerX+radius,top,centerZ-radius},
            {centerX+radius,top,centerZ+radius}, {centerX-radius,top,centerZ+radius}
        };
        return new Entity("#" + index, "TARGET", Color.rgb(70, 220, 150), corners);
    }

    private File stageBundledReader() throws IOException {
        File staged = new File(getFilesDir(), "th_live_reader_binary_probe");
        try (InputStream in = getAssets().open("th_live_reader_binary_probe");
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

    private void enqueueUiUpdate(Snapshot frame, String status) {
        synchronized (uiQueueLock) {
            pendingFrame = frame;
            pendingUiStatus = status;
            if (!uiUpdatePosted) {
                uiUpdatePosted = true;
                mainHandler.post(uiDrain);
            }
        }
    }
    private void postLiveStatus(String value) {
        enqueueUiUpdate(null, value);
    }
    private void postLiveFrame(Snapshot frame, String value) {
        enqueueUiUpdate(frame, value);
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
                .setContentText("Binary live bounds reader (30 FPS)")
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
        private String liveStatus;
        ProjectionView() {
            super(ProjectionOverlayService.this);
            setLayerType(View.LAYER_TYPE_HARDWARE, null);
        }
        void setLiveStatus(String value) { liveStatus=value; snapshot=null; postInvalidate(); }
        void setLiveFrame(Snapshot value, String status) {
            snapshot=value; liveStatus=status; postInvalidate();
        }
        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (snapshot == null) {
                status(canvas, liveStatus == null ? "WAITING FOR LIVE READER" : liveStatus,
                        liveStatus == null ? Color.YELLOW : 0xFFBDE8CE);
                return;
            }
            canvas.save();
            canvas.scale(getWidth() / (float)snapshot.width,
                    getHeight() / (float)snapshot.height);
            int drawn=0;
            for (Entity entity : snapshot.entities) {
                float[] bounds=projectBounds(entity.corners,snapshot);
                if (bounds==null) continue;
                rect.set(bounds[0],bounds[1],bounds[2],bounds[3]);
                if (rect.width()<1f || rect.height()<1f) continue;
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f);
                paint.setColor(entity.color);
                canvas.drawRect(rect,paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setTextSize(16f);
                paint.setFakeBoldText(true);
                canvas.drawText(entity.label,rect.left,Math.max(18f,rect.top-5f),paint);
                paint.setFakeBoldText(false);
                drawn++;
            }
            canvas.restore();
            status(canvas,liveStatus+"  DRAWN "+drawn,0xFFBDE8CE);
        }
        private float[] projectBounds(float[][] corners, Snapshot s) {
            final float wEpsilon = 0.0001f;
            final int[][] edges = {
                {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},
                {6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
            };
            float[][] clipCorners = new float[8][];
            for (int i=0;i<8;i++) {
                float[] world = {corners[i][0],corners[i][1],corners[i][2],1f};
                clipCorners[i] = mul(s.projection, mul(s.view, world));
                if (!finite(clipCorners[i][3])) return null;
            }
            float[] bounds = {
                Float.POSITIVE_INFINITY, Float.POSITIVE_INFINITY,
                Float.NEGATIVE_INFINITY, Float.NEGATIVE_INFINITY
            };
            boolean any = false;
            for (int[] edge : edges) {
                float[] a = clipCorners[edge[0]].clone();
                float[] b = clipCorners[edge[1]].clone();
                boolean aBehind = a[3] <= wEpsilon;
                boolean bBehind = b[3] <= wEpsilon;
                if (aBehind && bBehind) continue;
                if (aBehind != bBehind) {
                    float denominator = b[3] - a[3];
                    if (!finite(denominator) || Math.abs(denominator) < 1.0e-12f)
                        continue;
                    float t = (wEpsilon - a[3]) / denominator;
                    t = Math.max(0f, Math.min(1f, t));
                    float[] cut = new float[4];
                    for (int k=0;k<4;k++) cut[k] = a[k] + (b[k]-a[k])*t;
                    cut[3] = wEpsilon;
                    if (aBehind) a = cut; else b = cut;
                }
                any |= includeClipPoint(a, s, bounds);
                any |= includeClipPoint(b, s, bounds);
            }
            if (!any || !finite(bounds[0]) || !finite(bounds[1]) ||
                    !finite(bounds[2]) || !finite(bounds[3])) return null;
            float vpLeft=s.viewport[0]*s.width;
            float vpRight=(s.viewport[0]+s.viewport[2])*s.width;
            float vpTop=(1f-s.viewport[1]-s.viewport[3])*s.height;
            float vpBottom=(1f-s.viewport[1])*s.height;
            if (bounds[2]<vpLeft || bounds[0]>vpRight ||
                    bounds[3]<vpTop || bounds[1]>vpBottom) return null;
            bounds[0]=Math.max(bounds[0],vpLeft);
            bounds[2]=Math.min(bounds[2],vpRight);
            bounds[1]=Math.max(bounds[1],vpTop);
            bounds[3]=Math.min(bounds[3],vpBottom);
            return bounds;
        }
        private boolean includeClipPoint(float[] clip, Snapshot s, float[] bounds) {
            if (!finite(clip[3]) || clip[3] <= 0f) return false;
            float nx=clip[0]/clip[3], ny=clip[1]/clip[3];
            if (!finite(nx) || !finite(ny)) return false;
            float u=s.viewport[0]+(nx+1f)*0.5f*s.viewport[2];
            float vb=s.viewport[1]+(ny+1f)*0.5f*s.viewport[3];
            float sx=u*s.width, sy=(1f-vb)*s.height;
            if (!finite(sx) || !finite(sy)) return false;
            bounds[0]=Math.min(bounds[0],sx);
            bounds[1]=Math.min(bounds[1],sy);
            bounds[2]=Math.max(bounds[2],sx);
            bounds[3]=Math.max(bounds[3],sy);
            return true;
        }
        private void status(Canvas c,String text,int color) {
            float d=getResources().getDisplayMetrics().density;
            String[] lines=text.split("\\n");
            float lineHeight=17f*d, h=lines.length*lineHeight+12f*d;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0x99000000);
            c.drawRect(0,0,getWidth(),h,paint);
            paint.setColor(color);
            paint.setTextSize(11.5f*d);
            for(int i=0;i<lines.length;i++) c.drawText(lines[i],10f*d,16f*d+i*lineHeight,paint);
        }
    }

    private static float[] mul(float[] m,float[] v) {
        float[] out=new float[4];
        for(int r=0;r<4;r++) out[r]=m[r]*v[0]+m[4+r]*v[1]+m[8+r]*v[2]+m[12+r]*v[3];
        return out;
    }
    private static boolean finite(float x) { return !Float.isNaN(x)&&!Float.isInfinite(x); }

    private static final class Entity {
        final String label,state;
        final int color;
        final float[][] corners;
        Entity(String l,String s,int c,float[][] p){label=l;state=s;color=c;corners=p;}
    }
    private static final class Snapshot {
        final int status,pid,camera,dictionaryCount,viewDirty,projectionDirty,width,height;
        final float[] view,projection,viewport;
        final List<Entity> entities;
        Snapshot(int st,int id,int cam,int dict,int vd,int pd,float[] v,float[] p,
                float[] vp,int w,int h,List<Entity> e) {
            status=st;pid=id;camera=cam;dictionaryCount=dict;viewDirty=vd;
            projectionDirty=pd;view=v;projection=p;viewport=vp;width=w;height=h;entities=e;
        }
        static Snapshot error(int status) {
            return new Snapshot(status,0,0,0,0,0,new float[16],new float[16],
                    new float[4],1,1,new ArrayList<>());
        }
        String errorText() {
            switch(status) {
                case 1:return "TARGET_NOT_FOUND";
                case 2:return "DRIVER_OPEN_FAILED";
                case 3:return "CONTEXT_READ_FAILED";
                case 4:return "INVALID_CAMERA_FRAME";
                case 5:return "GAME PAUSED";
                case 6:return "CAMERA_CHANGED_DURING_CAPTURE";
                default:return "READER_STATUS_"+status;
            }
        }
    }
}
