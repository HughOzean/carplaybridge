package com.playbridge.app;

import android.app.*;
import android.content.*;
import android.content.res.Configuration;
import android.os.*;
import android.net.wifi.WifiManager;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class ConnectionService extends Service {
  static volatile ConnectionService current;
  private static final ExecutorService worker = Executors.newSingleThreadExecutor();
  private AutoConnection auto;
  private PhoneSource source = PhoneSource.NONE;
  PhoneSource source() { return source; }
  private PowerManager.WakeLock wake;
  private WifiManager.WifiLock wifi;
  private volatile boolean stopping;
  private int notificationStatus;
  boolean enabled() {
    return !stopping;
  }

  private Notification notification(String status) {
    PendingIntent activity =
        PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP
                    | Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    PendingIntent stop = PendingIntent.getService(this, 1,
        new Intent(this, ConnectionService.class).setAction("STOP"), PendingIntent.FLAG_IMMUTABLE);
    return new Notification.Builder(this, "connection")
        .setSmallIcon(R.drawable.ic_notification)
        .setColor(getColor(R.color.accent))
        .setColorized(true)
        .setContentTitle(status)
        .setContentText(getString(R.string.tap_to_view_connection_status))
        .setContentIntent(activity)
        .setOngoing(true)
        .setOnlyAlertOnce(true)
        .addAction(new Notification.Action.Builder(null, getString(R.string.pause_connection), stop).build())
        .build();
  }
  @Override
  public void onCreate() {
    super.onCreate();
    current = this;
    updateNotificationChannel();
  }
  @Override
  public void onConfigurationChanged(Configuration config) {
    super.onConfigurationChanged(config);
    updateNotificationChannel();
    if (!stopping && notificationStatus != 0)
      getSystemService(NotificationManager.class).notify(1, notification(getString(notificationStatus)));
  }
  private void updateNotificationChannel() {
    getSystemService(NotificationManager.class)
        .createNotificationChannel(new NotificationChannel(
            "connection", getString(R.string.carplay_connection), NotificationManager.IMPORTANCE_LOW));
  }
  @Override
  public int onStartCommand(Intent intent, int flags, int startId) {
    if (intent == null || "STOP".equals(intent.getAction())) {
      finish();
      return START_NOT_STICKY;
    }
    if ("DISCONNECT".equals(intent.getAction()) && auto != null && !stopping) {
      auto.disconnectSession();
      worker.execute(() -> {
        stopNative();
        new Handler(Looper.getMainLooper()).post(() -> {
          if (!stopping) {
            releaseWake();
            NativeBridge.waiting(true);
            showStatus(R.string.ready_for_carplay);
          }
        });
      });
      return START_NOT_STICKY;
    }
    if (auto != null && !stopping) {
      auto.enableBluetooth();
      return START_NOT_STICKY;
    }
    notificationStatus = R.string.ready_for_carplay;
    startForeground(1, notification(getString(notificationStatus)));
    if (auto == null) {
      source = PhoneSource.detect(this);
      if (source == PhoneSource.NONE) {
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
        return START_NOT_STICKY;
      }
      stopping = false;
      NativeBridge.waiting(true);
      auto = new AutoConnection(this);
      auto.start();
    } else
      auto.enableBluetooth();
    return START_NOT_STICKY;
  }
  void permissionsUpdated() {
    if (auto != null && !stopping)
      auto.enableBluetooth();
  }
  void endpoint(String json) {
    if (auto != null && !stopping)
      auto.endpoint(json);
  }
  void openEndpoint(String host, int port, String device) {
    if (stopping || BuildConfig.UI_PREVIEW)
      return;
    worker.execute(() -> {
      if (!stopping)
        NativeBridge.start(host, port, getFilesDir().getAbsolutePath(), device, source);
    });
  }
  void networkLost() {
    if (!stopping)
      worker.execute(ConnectionService::stopNative);
  }
  void event(String code) {
    if (stopping) return;
    if (code.equals("stats") || code.equals("night"))
      return;
    if (auto != null)
      auto.coreState(code);
    if (code.equals("connecting") || code.equals("connected")) {
      if (wake == null) {
        wake = getSystemService(PowerManager.class)
                   .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "PlayBridge:connection");
        wake.setReferenceCounted(false);
      }
      if (!wake.isHeld())
        wake.acquire();
      if (wifi == null) {
        WifiManager manager = getApplicationContext().getSystemService(WifiManager.class);
        if (manager != null) {
          wifi = manager.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "PlayBridge:wifi");
          wifi.setReferenceCounted(false);
        }
      }
      if (wifi != null && !wifi.isHeld()) wifi.acquire();
    }
    if (code.equals("carwith") || code.equals("carplus")) {
      try {
        source.launch(this);
      } catch (Exception e) {
        NativeBridge.onNativeEvent("error", getString(R.string.could_not_open_car_app, source.label));
        worker.execute(ConnectionService::stopNative);
      }
    }
    if (code.equals("stopped")) releaseWake();
    if (!stopping) {
      int status = switch (code) {
        case "joining" -> R.string.connecting_to_car_wi_fi;
        case "connecting" -> NativeBridge.phase.equals("waiting")
            ? R.string.ready_for_carplay : R.string.connecting_to_carplay;
        case "carwith", "carplus" -> R.string.preparing_projection;
        case "carlife" -> R.string.enable_wireless_connection_in_your_phone_s_car;
        case "carlife_handshake" -> R.string.connecting_to_carlife;
        case "carlife_video" -> R.string.waiting_for_the_car_app_s_video;
        case "androidauto" -> R.string.connecting_to_android_auto;
        case "connected" -> R.string.carplay_connected;
        case "error" -> NativeBridge.phase.equals("waiting")
            ? R.string.ready_for_carplay : R.string.connection_incomplete_open_playbridge_for_details;
        case "stopped", "waiting", "bluetooth" -> R.string.ready_for_carplay;
        default -> 0;
      };
      if (status != 0) showStatus(status);
    }
  }
  private void showStatus(int status) {
    if (status == notificationStatus) return;
    notificationStatus = status;
    getSystemService(NotificationManager.class).notify(1, notification(getString(status)));
  }
  private void finish() {
    if (stopping)
      return;
    stopping = true;
    NativeBridge.waiting(false);
    releaseWake();
    if (auto != null) {
      auto.close();
      auto = null;
    }
    worker.execute(() -> {
      stopNative();
      new Handler(Looper.getMainLooper()).post(() -> { if (stopping) stopSelf(); });
    });
  }
  private static void stopNative() {
    if (!BuildConfig.UI_PREVIEW) NativeBridge.stop();
  }
  private void releaseWake() {
    if (wake != null && wake.isHeld()) wake.release();
    if (wifi != null && wifi.isHeld()) wifi.release();
  }
  @Override
  public void onDestroy() {
    stopping = true;
    current = null;
    NativeBridge.waiting(false);
    if (auto != null) {
      auto.close();
      auto = null;
    }
    worker.execute(ConnectionService::stopNative);
    releaseWake();
    stopForeground(STOP_FOREGROUND_REMOVE);
    super.onDestroy();
  }
  @Override
  public IBinder onBind(Intent intent) {
    return null;
  }
}
