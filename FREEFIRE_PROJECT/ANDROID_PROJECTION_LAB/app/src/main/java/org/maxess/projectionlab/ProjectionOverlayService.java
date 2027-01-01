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
                        String state = "LIVE IFIX 2-ANCHOR  PID " + frame.pid +
                                "  BOXES " + frame.entities.size() +
                                "  DICT " + frame.dictionaryCount +
                                "  TARGET 30 HZ" +
                                "\nANCHORS " + frame.entities.size() + "/" + frame.anchorRecords +
                                "  CHILD REJECT " + frame.parentRejected +
                                "\nROOT -1 " + frame.rootParentless + "/" + frame.anchorRecords +
                                "  HIP -1 " + frame.hipParentless + "/" + frame.anchorRecords +
                                "\nHIP PARENT " + frame.hipParentMin + ".." + frame.hipParentMax +
                                "  SAMPLE " + frame.rootParentSample + "/" + frame.hipParentSample +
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
        if (magic != FRAME_MAGIC || version != 2 || headerBytes != FRAME_HEADER_BYTES)
            throw new IOException("BINARY_PROTOCOL_MISMATCH");
        if (status != 0) return Snapshot.error(status);
        if (width <= 0 || height <= 0) throw new IOException("INVALID_DISPLAY_SIZE");

        float[] view = getFloats(b, 16);
        float[] projection = getFloats(b, 16);
        float[] viewport = getFloats(b, 4);
        int count = b.getInt();
        if (count < 0 || count > MAX_ENTITIES) throw new IOException("INVALID_ENTITY_COUNT");

        List<Entity> entities = new ArrayList<>(count);
        int anchorRecords = 0, parentRejected = 0;
        int rootParentless = 0, hipParentless = 0;
        int hipParentMin = Integer.MAX_VALUE, hipParentMax = Integer.MIN_VALUE;
        int rootParentSample = Integer.MIN_VALUE, hipParentSample = Integer.MIN_VALUE;
        byte[] record = new byte[ENTITY_BYTES];
        for (int i = 0; i < count; i++) {
            in.readFully(record);
            ByteBuffer e = ByteBuffer.wrap(record).order(ByteOrder.LITTLE_ENDIAN);
            int dictionaryIndex = e.getInt();
            int entityFlags = e.getInt();
            float rx = e.getFloat(), ry = e.getFloat(), rz = e.getFloat();
            float hx = e.getFloat(), hy = e.getFloat(), hz = e.getFloat();
            int rootParent = e.getInt(), hipParent = e.getInt();
            if ((entityFlags & 3) != 3 ||
                    !finite(rx) || !finite(ry) || !finite(rz) ||
                    !finite(hx) || !finite(hy) || !finite(hz)) continue;
            anchorRecords++;
            if (rootParent == -1) rootParentless++;
            if (hipParent == -1) hipParentless++;
            if (anchorRecords == 1) {
                rootParentSample = rootParent;
                hipParentSample = hipParent;
            }
            if (hipParent != -1) {
                hipParentMin = Math.min(hipParentMin, hipParent);
                hipParentMax = Math.max(hipParentMax, hipParent);
            }
            /* A parented Transform record may contain local rather than world
             * position. Do not invent a hierarchy composition. */
            if (rootParent != -1 || hipParent != -1) {
                parentRejected++;
                continue;
            }
            entities.add(makeEntity(dictionaryIndex, rx, ry, rz, hx, hy, hz));
        }
        return new Snapshot(status, pid, camera, dictionaryCount, viewDirty,
                projectionDirty, view, projection, viewport, width, height,
                anchorRecords, parentRejected, rootParentless, hipParentless,
                hipParentMin == Integer.MAX_VALUE ? -1 : hipParentMin,
                hipParentMax == Integer.MIN_VALUE ? -1 : hipParentMax,
                rootParentSample, hipParentSample, entities);
    }

    private static float[] getFloats(ByteBuffer b, int count) throws IOException {
        float[] out = new float[count];
        for (int i = 0; i < count; i++) {
            out[i] = b.getFloat();
            if (!finite(out[i])) throw new IOException("NONFINITE_CAMERA_MATRIX");
        }
        return out;
    }

    private static Entity makeEntity(int index,
            float rx, float ry, float rz, float hx, float hy, float hz) {
        return new Entity("#" + index, "TARGET", Color.rgb(70, 220, 150),
                new float[] {rx, ry, rz}, new float[] {hx, hy, hz});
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
                float[] bounds=projectPatchBounds(entity.root,entity.hip,snapshot);
                if (bounds==null) continue;
                rect.set(bounds[0],bounds[1],bounds[2],bounds[3]);
                if (rect.width()<1f || rect.height()<1f) continue;
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f);
                paint.setColor(entity.color);
                /* IFix's first point is screen top-center; the next is box top-center. */
                canvas.drawLine(snapshot.width*0.5f,0f,bounds[4],bounds[1],paint);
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
        private float[] projectPatchBounds(float[] root, float[] hip, Snapshot s) {
            /* IFix anchors: Player Transform +0.69 and GetHipTF -0.69 on world Y. */
            float[] topWorld = {root[0], root[1] + 0.69f, root[2], 1f};
            float[] bottomWorld = {hip[0], hip[1] - 0.69f, hip[2], 1f};
            float[] topClip = mul(s.projection, mul(s.view, topWorld));
            float[] bottomClip = mul(s.projection, mul(s.view, bottomWorld));
            if (!finite(topClip[3]) || !finite(bottomClip[3]) ||
                    topClip[3] <= 0.1f || bottomClip[3] <= 0.1f) return null;

            float[] top = toScreen(topClip, s);
            float[] bottom = toScreen(bottomClip, s);
            if (top == null || bottom == null) return null;

            float boxHeight = Math.abs(top[1] - bottom[1]);
            if (!finite(boxHeight) || boxHeight <= 2f) return null;
            float centerX = (top[0] + bottom[0]) * 0.5f;
            float halfWidth = Math.max(0.26f * boxHeight,
                    0.5f * Math.abs(top[0] - bottom[0]) + 0.1f * boxHeight);
            float left = centerX - halfWidth;
            float right = centerX + halfWidth;
            float topY = Math.min(top[1], bottom[1]);
            float bottomY = Math.max(top[1], bottom[1]);

            float vpLeft = s.viewport[0] * s.width;
            float vpRight = (s.viewport[0] + s.viewport[2]) * s.width;
            float vpTop = (1f - s.viewport[1] - s.viewport[3]) * s.height;
            float vpBottom = (1f - s.viewport[1]) * s.height;
            if (right < vpLeft || left > vpRight ||
                    bottomY < vpTop || topY > vpBottom) return null;
            left = Math.max(left, vpLeft);
            right = Math.min(right, vpRight);
            topY = Math.max(topY, vpTop);
            bottomY = Math.min(bottomY, vpBottom);
            if (!finite(left) || !finite(right) || !finite(topY) ||
                    !finite(bottomY) || right <= left || bottomY <= topY) return null;
            return new float[] {left, topY, right, bottomY, centerX};
        }

        private float[] toScreen(float[] clip, Snapshot s) {
            if (!finite(clip[0]) || !finite(clip[1]) ||
                    !finite(clip[3]) || clip[3] <= 0f) return null;
            float nx = clip[0] / clip[3];
            float ny = clip[1] / clip[3];
            if (!finite(nx) || !finite(ny)) return null;
            float u = s.viewport[0] + (nx + 1f) * 0.5f * s.viewport[2];
            float viewportY = s.viewport[1] + (ny + 1f) * 0.5f * s.viewport[3];
            float sx = u * s.width;
            float sy = (1f - viewportY) * s.height;
            if (!finite(sx) || !finite(sy)) return null;
            return new float[] {sx, sy};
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
        final float[] root,hip;
        Entity(String l,String s,int c,float[] r,float[] h){
            label=l;state=s;color=c;root=r;hip=h;
        }
    }
    private static final class Snapshot {
        final int status,pid,camera,dictionaryCount,viewDirty,projectionDirty,width,height;
        final int anchorRecords,parentRejected;
        final int rootParentless,hipParentless,hipParentMin,hipParentMax;
        final int rootParentSample,hipParentSample;
        final float[] view,projection,viewport;
        final List<Entity> entities;
        Snapshot(int st,int id,int cam,int dict,int vd,int pd,float[] v,float[] p,
                float[] vp,int w,int h,int ar,int pr,int rpl,int hpl,
                int hpmin,int hpmax,int rps,int hps,List<Entity> e) {
            status=st;pid=id;camera=cam;dictionaryCount=dict;viewDirty=vd;
            projectionDirty=pd;view=v;projection=p;viewport=vp;width=w;height=h;
            anchorRecords=ar;parentRejected=pr;
            rootParentless=rpl;hipParentless=hpl;
            hipParentMin=hpmin;hipParentMax=hpmax;
            rootParentSample=rps;hipParentSample=hps;entities=e;
        }
        static Snapshot error(int status) {
            return new Snapshot(status,0,0,0,0,0,new float[16],new float[16],
                    new float[4],1,1,0,0,0,0,-1,-1,
                    Integer.MIN_VALUE,Integer.MIN_VALUE,new ArrayList<>());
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
