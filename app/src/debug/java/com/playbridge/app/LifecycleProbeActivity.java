package com.playbridge.app;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;

/** Real service lifecycle regression, without a native library or phone in UI-preview builds. */
public final class LifecycleProbeActivity extends Activity {
  private final Handler handler = new Handler(Looper.getMainLooper());
  private int round;
  private NativeBridge.Listener retryListener;
  private boolean retryFlickered;
  @Override public void onCreate(Bundle saved) {
    super.onCreate(saved);
    if (!BuildConfig.UI_PREVIEW) { finish(); return; }
    if (getIntent().getBooleanExtra("inspectNotification", false)) {
      startForegroundService(new Intent(this, ConnectionService.class));
      if (getIntent().getBooleanExtra("verifyNavigation", false)) {
        handler.postDelayed(new Runnable() {
          int sent;
          public void run() {
            try {
              boolean found = false;
              for (var item : getSystemService(android.app.NotificationManager.class).getActiveNotifications())
                if (item.getId() == 1) {
                  item.getNotification().contentIntent.send();
                  found = true;
                }
              if (!found) throw new AssertionError("No active connection notification");
              if (++sent < 8) handler.postDelayed(this, 250);
              else Log.i("PlayBridgeTest", "Sent notification content intent eight times");
            } catch (android.app.PendingIntent.CanceledException e) { throw new AssertionError(e); }
          }
        }, 400);
      }
      handler.postDelayed(() -> {
        startService(new Intent(this, ConnectionService.class).setAction("STOP"));
        finish();
      }, 15000);
      return;
    }
    startRound();
  }
  private void check(boolean condition, String message) {
    if (!condition) throw new AssertionError(message);
  }
  private void startRound() {
    startForegroundService(new Intent(this, ConnectionService.class));
    handler.postDelayed(() -> {
      check(ConnectionService.current != null && ConnectionService.current.enabled(), "standby service missing");
      check(NativeBridge.phase.equals("waiting"), "standby state missing");
      check(!wifiHeld(ConnectionService.current), "standby should not hold Wi-Fi lock");
      if (round == 0) {
        long posted = notificationTime();
        retryListener = (code, detail) -> {
          if (NativeBridge.phase.equals("connecting") || NativeBridge.phase.equals("error")) retryFlickered = true;
        };
        NativeBridge.listen(retryListener);
        NativeBridge.onNativeEvent("connecting", "retry probe");
        NativeBridge.onNativeEvent("error", "TCP connection refused");
        NativeBridge.onNativeEvent("stopped", "retry probe ended");
        handler.postDelayed(() -> {
          check(!retryFlickered && NativeBridge.phase.equals("waiting"), "quick retry flickered home state");
          check(notificationTime() == posted, "quick retry reposted the waiting notification");
          NativeBridge.listen(null);
          retryListener = null;
          pauseRound();
        }, 400);
      }
      else {
        NativeBridge.onNativeEvent("connecting", "test connection");
        handler.postDelayed(() -> {
          check(wakeHeld(ConnectionService.current), "active session did not acquire wake lock");
          check(wifiHeld(ConnectionService.current), "active session did not acquire Wi-Fi lock");
          if (round == 1) {
            ConnectionService service = ConnectionService.current;
            startService(new Intent(this, ConnectionService.class).setAction("DISCONNECT"));
            handler.postDelayed(() -> {
              check(!wakeHeld(service), "disconnect did not release wake lock");
              check(!wifiHeld(service), "disconnect did not release Wi-Fi lock");
              check(ConnectionService.current == service && service.enabled(), "disconnect stopped standby service");
              check(NativeBridge.phase.equals("waiting") && !NativeBridge.running,
                  "disconnect did not return to waiting");
              pauseRound();
            }, 100);
          } else {
            check(NativeBridge.phase.equals("connecting"), "sustained connection progress never appeared");
            pauseRound();
          }
        }, round == 2 ? 400 : 100);
      }
    }, 400);
  }
  private long notificationTime() {
    for (var item : getSystemService(android.app.NotificationManager.class).getActiveNotifications())
      if (item.getId() == 1) return item.getPostTime();
    throw new AssertionError("Missing waiting notification");
  }
  private boolean wakeHeld(ConnectionService service) {
    try {
      java.lang.reflect.Field field = ConnectionService.class.getDeclaredField("wake");
      field.setAccessible(true);
      PowerManager.WakeLock wake = (PowerManager.WakeLock) field.get(service);
      return wake != null && wake.isHeld();
    } catch (ReflectiveOperationException e) { throw new AssertionError(e); }
  }
  private boolean wifiHeld(ConnectionService service) {
    try {
      var field = ConnectionService.class.getDeclaredField("wifi");
      field.setAccessible(true);
      var wifi = (android.net.wifi.WifiManager.WifiLock) field.get(service);
      return wifi != null && wifi.isHeld();
    } catch (ReflectiveOperationException e) { throw new AssertionError(e); }
  }
  private void pauseRound() {
      ConnectionService pausedService = ConnectionService.current;
      startService(new Intent(this, ConnectionService.class).setAction("STOP"));
      handler.postDelayed(() -> {
        check(NativeBridge.phase.equals("paused"), "pause did not publish paused state");
        check(!NativeBridge.running, "pause left native session running");
        check(!wakeHeld(pausedService), "pause did not release wake lock");
        check(!wifiHeld(pausedService), "pause did not release Wi-Fi lock");
        check(ConnectionService.current == null || !ConnectionService.current.enabled(), "pause left discovery enabled");
        // A late native callback must not undo the user's pause.
        NativeBridge.onNativeEvent("connected", "late callback");
        handler.postDelayed(() -> {
          check(NativeBridge.phase.equals("paused"), "late callback overwrote pause");
          check(ConnectionService.current == null, "paused service did not stop");
          if (++round < 3) startRound();
          else { Log.i("PlayBridgeTest", "PASS standby / pause / resume x3 / late callback / wake lock acquire and release on disconnect and pause"); finish(); }
        }, 300);
      }, 100);
  }
}
