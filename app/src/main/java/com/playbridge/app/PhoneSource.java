package com.playbridge.app;

import android.content.ComponentName;
import android.content.Context;
import android.content.pm.PackageManager;

/** Select a usable source before discovery starts; never switch an active session. */
enum PhoneSource {
  ANDROID_AUTO(1, "Android Auto"), CARWITH(0, "CarWith"), CARPLUS(2, "OPPO Car+"),
  CARLIFE(3, "CarLife"), NONE(-1, "");
  final int nativeId;
  final String label;
  PhoneSource(int nativeId, String label) { this.nativeId = nativeId; this.label = label; }
  private static final String[] CARPLUS_ENTRIES = {
      "com.oplus.ocar.CarlifeActivity",
      "com.oplus.ocar.connect.carlife.CarlifeAccessoryFoundActivity"};

  interface Availability {
    boolean androidAuto();
    boolean carWith();
    default boolean carPlus() { return false; }
    default boolean carLife() { return false; }
  }
  static PhoneSource select(Availability apps) {
    if (apps.androidAuto()) return ANDROID_AUTO;
    if (apps.carWith()) return CARWITH;
    if (apps.carPlus()) return CARPLUS;
    if (apps.carLife()) return CARLIFE;
    return NONE;
  }
  static PhoneSource detect(Context context) {
    PackageManager manager = context.getPackageManager();
    return select(new Availability() {
      private boolean enabled(String name) {
        try {
          return manager.getApplicationInfo(name, PackageManager.MATCH_DISABLED_COMPONENTS).enabled;
        } catch (PackageManager.NameNotFoundException | SecurityException e) {
          return false;
        }
      }
      public boolean androidAuto() {
        return enabled("com.google.android.projection.gearhead");
      }
      public boolean carLife() {
        return enabled("com.baidu.carlife.honor") || enabled("com.baidu.carlife")
            || enabled("com.baidu.carlife.oppo");
      }
      public boolean carPlus() {
        if (!enabled("com.oplus.ocar")) return false;
        for (String entry : CARPLUS_ENTRIES)
          if (launchable(context, "com.oplus.ocar", entry)) return true;
        return false;
      }
      public boolean carWith() {
        if (!enabled("com.miui.carlink")) return false;
        try {
          android.content.pm.ActivityInfo entry = manager.getActivityInfo(new ComponentName(
              "com.miui.carlink", "com.miui.carlink.castfwk.usb.CarlifeAdbActivity"),
              PackageManager.MATCH_DISABLED_COMPONENTS);
          return entry.enabled && entry.exported && (entry.permission == null ||
              context.checkSelfPermission(entry.permission) == PackageManager.PERMISSION_GRANTED);
        } catch (PackageManager.NameNotFoundException | SecurityException e) {
          return false;
        }
      }
    });
  }
  static void openCarLife(Context context) {
    // Open the vendor host, not its internal engine/Service: the host owns the dashboard.
    for (String app : new String[]{"com.hihonor.auto", "com.oplus.ocar",
        "com.miui.carlink", "com.baidu.carlife"}) {
      android.content.Intent intent = context.getPackageManager().getLaunchIntentForPackage(app);
      if (intent == null) continue;
      try {
        context.startActivity(intent.addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK));
        return;
      } catch (android.content.ActivityNotFoundException | SecurityException ignored) {}
    }
    android.widget.Toast.makeText(context, R.string.open_carlife_manually,
        android.widget.Toast.LENGTH_LONG).show();
  }
  private static boolean launchable(Context context, String app, String name) {
    try {
      android.content.pm.ActivityInfo entry = context.getPackageManager().getActivityInfo(
          new ComponentName(app, name), PackageManager.MATCH_DISABLED_COMPONENTS);
      return entry.enabled && entry.exported && (entry.permission == null ||
          context.checkSelfPermission(entry.permission) == PackageManager.PERMISSION_GRANTED);
    } catch (PackageManager.NameNotFoundException | SecurityException e) { return false; }
  }
  void launch(Context context) {
    String app = this == CARPLUS ? "com.oplus.ocar" : "com.miui.carlink";
    String[] entries = this == CARPLUS ? CARPLUS_ENTRIES : new String[]{
        "com.miui.carlink.castfwk.usb.CarlifeAdbActivity"};
    for (String name : entries) {
      if (!launchable(context, app, name)) continue;
      try {
        context.startActivity(new android.content.Intent().setComponent(new ComponentName(app, name))
            .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK));
        return;
      } catch (android.content.ActivityNotFoundException | SecurityException ignored) {}
    }
    throw new android.content.ActivityNotFoundException("No usable " + label + " entry");
  }

}
