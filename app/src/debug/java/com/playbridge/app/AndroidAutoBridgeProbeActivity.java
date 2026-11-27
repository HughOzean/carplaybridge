package com.playbridge.app;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.WindowManager;
import android.widget.TextView;

/** Explicit CarPlay test target; no Bluetooth/network changes. */
public final class AndroidAutoBridgeProbeActivity extends Activity implements NativeBridge.Listener {
  private final Handler main = new Handler(Looper.getMainLooper());
  private final java.util.concurrent.ExecutorService worker =
      java.util.concurrent.Executors.newSingleThreadExecutor();
  private boolean ownsSession;
  private TextView status;
  @Override public void onCreate(Bundle saved) {
    super.onCreate(saved);
    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    status = new TextView(this);
    status.setPadding(24, 48, 24, 24);
    status.setText("Android Auto → CarPlay loopback probe");
    setContentView(status);
    if (PhoneSource.detect(this) != PhoneSource.ANDROID_AUTO || BuildConfig.UI_PREVIEW || ConnectionService.current != null) {
      status.setText("Requires the AA native build with the connection service stopped.");
      return;
    }
    ownsSession = true;
    NativeBridge.waiting(true);
    NativeBridge.listen(this);
    int port = getIntent().getIntExtra("carplayPort", 17100);
    String host = getIntent().getStringExtra("carplayHost");
    if (host == null) host = "127.0.0.1";
    final String target = host;
    worker.execute(() -> NativeBridge.startWithCapture(target, port,
        getDir("aa-bridge-probe", MODE_PRIVATE).getAbsolutePath(),
        "02:43:50:57:41:41", PhoneSource.ANDROID_AUTO.nativeId,
        new java.io.File(getCacheDir(), "aa-bridge.h264").getAbsolutePath()));
    main.postDelayed(this::finish, Math.max(1000, Math.min(120000,
        getIntent().getIntExtra("durationMs", 30000))));
  }
  @Override public void event(String code, String detail) {
    status.setText(code + "\n" + detail);
    Log.i("PlayBridgeTest", "AA_BRIDGE " + code + " " + detail);
  }
  @Override protected void onDestroy() {
    main.removeCallbacksAndMessages(null);
    if (ownsSession) {
      NativeBridge.waiting(false);
      NativeBridge.listen(null);
      worker.execute(NativeBridge::stop);
    }
    worker.shutdown();
    super.onDestroy();
  }
}
