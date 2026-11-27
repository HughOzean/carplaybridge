package com.playbridge.app;

import android.os.Handler;
import android.os.Looper;
import java.lang.ref.WeakReference;

public final class NativeBridge {
  static {
    if (!BuildConfig.UI_PREVIEW) System.loadLibrary("playbridge");
  }
  public interface Listener {
    void event(String code, String detail);
  }
  private static WeakReference<Listener> listener = new WeakReference<>(null);
  private static final Handler main = new Handler(Looper.getMainLooper());
  public static volatile String stats = "";
  public static volatile boolean running = false;
  public static volatile String phase = "idle";
  private static boolean waitingEnabled;
  private static long phaseGeneration;
  // Called on the main thread by the service, independently of native session callbacks.
  static void waiting(boolean enabled) {
    waitingEnabled = enabled;
    ++phaseGeneration;
    running = false;
    stats = "";
    phase = enabled ? "waiting" : "paused";
    Listener current = listener.get();
    if (current != null) current.event(phase, "");
  }
  public static void listen(Listener value) {
    listener = new WeakReference<>(value);
  }
  public static void start(String host, int port, String directory, String deviceId, PhoneSource source) {
    startWithCapture(host, port, directory, deviceId, source.nativeId, null);
  }
  static native void startWithCapture(String host, int port, String directory,
      String deviceId, int source, String captureFile);
  public static native String androidAutoProbe(int durationMs);
  public static native void stop();
  public static native long bootstrapOpen(String deviceId);
  public static native byte[] bootstrapFeed(long session, byte[] bytes, long nowMillis);
  public static native void bootstrapClose(long session);
  public static void onBootstrapEndpoint(String value) {
    main.post(() -> {
      ConnectionService service = ConnectionService.current;
      if (service != null)
        service.endpoint(value);
    });
  }
  public static void onNativeEvent(String code, String detail) {
    main.post(() -> {
      if (!waitingEnabled) return;
      if (code.equals("stats"))
        stats = detail;
      if (code.equals("connecting")) {
        running = true;
        phase = "waiting";
        long generation = ++phaseGeneration;
        main.postDelayed(() -> {
          if (!waitingEnabled || !running || phaseGeneration != generation || !phase.equals("waiting")) return;
          phase = "connecting";
          Listener active = listener.get();
          if (active != null) active.event("connecting", detail);
          ConnectionService service = ConnectionService.current;
          if (service != null) service.event("connecting");
        }, 300);
      }
      if (code.equals("stopped")) {
        running = false;
        ++phaseGeneration;
      }
      boolean transientFailure = code.equals("error") && running && phase.equals("waiting");
      if (!code.equals("stats") && !code.equals("night") && !code.equals("connecting") && !transientFailure)
        phase = code.equals("stopped") || code.equals("bluetooth") ? "waiting" : code;
      Listener current = listener.get();
      if (current != null)
        current.event(code, detail);
      ConnectionService service = ConnectionService.current;
      if (service != null)
        service.event(code);
    });
  }
  private NativeBridge() {}
}
