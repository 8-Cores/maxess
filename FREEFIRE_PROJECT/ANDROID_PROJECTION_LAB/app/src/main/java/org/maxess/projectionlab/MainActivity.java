package org.maxess.projectionlab;
import android.app.Activity;
import android.os.Bundle;
public final class MainActivity extends Activity {
    static { System.loadLibrary("projectionlab"); }
    @Override protected void onCreate(Bundle state) { super.onCreate(state); setContentView(new ProjectionView(this)); }
}
