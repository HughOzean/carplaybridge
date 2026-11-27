package com.playbridge.app;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

/** Debug-only loopback receiver. It does not start a CarPlay connection. */
public final class AndroidAutoProbeActivity extends Activity {
  @Override public void onCreate(Bundle saved) {
    super.onCreate(saved);
    TextView status = new TextView(this);
    status.setPadding(24, 48, 24, 24);
    status.setText("Android Auto loopback probe running…");
    setContentView(status);
    int duration = getIntent().getIntExtra("durationMs", 30000);
    if (BuildConfig.UI_PREVIEW || ConnectionService.current != null) {
      status.setText("Stop the connection service before running the native probe.");
      return;
    }
    new Thread(() -> {
      String result = NativeBridge.androidAutoProbe(duration);
      Log.i("PlayBridgeTest", "AAP_PROBE " + result);
      runOnUiThread(() -> status.setText(result));
    }, "CPW-AA-probe").start();
  }
}
