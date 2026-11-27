package com.playbridge.app;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.*;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.drawable.GradientDrawable;
import android.os.*;
import android.provider.Settings;
import android.net.Uri;
import android.view.View;
import android.widget.*;
import java.util.*;
import org.json.JSONObject;

public final class MainActivity extends Activity implements NativeBridge.Listener {
  private TextView title, subtitle, badge, hint, phone, resolution, fps, bitrate;
  private ConnectionVisual visual;
  private View metrics;
  private Button action;
  private Dialog helpDialog;
  private LinearLayout permissionCard;
  private SharedPreferences preferences;
  private boolean starting, previewRunning, sourceUnavailable;
  private boolean requestingPermissions;
  private final Handler permissionUpdates = new Handler(Looper.getMainLooper());
  private final List<String> pendingPermissions = new ArrayList<>();
  private List<String> lastPermissionState = Collections.emptyList();
  private final Runnable permissionCheck = this::checkPermissionUpdates;
  private boolean rendered, renderPosted;
  private final Map<String, PermissionRowView> permissionRows = new LinkedHashMap<>();
  private final List<PermissionRowView> visiblePermissionRows = new ArrayList<>();
  private PhoneSource source = PhoneSource.NONE;
  private String uiError = "", previewPhase = "waiting";

  @Override
  public void onCreate(Bundle saved) {
    super.onCreate(saved);
    setContentView(R.layout.activity_main);
    preferences = getSharedPreferences("settings", MODE_PRIVATE);
    if (saved != null) {
      requestingPermissions = saved.getBoolean("requestingPermissions", false);
      ArrayList<String> pending = saved.getStringArrayList("pendingPermissions");
      if (pending != null) pendingPermissions.addAll(pending);
    }
    refreshSource();
    title = findViewById(R.id.hero_title);
    subtitle = findViewById(R.id.hero_subtitle);
    badge = findViewById(R.id.status_badge);
    hint = findViewById(R.id.connection_hint);
    visual = findViewById(R.id.connection_visual);
    phone = findViewById(R.id.phone_name);
    metrics = findViewById(R.id.metrics_card);
    resolution = findViewById(R.id.metric_resolution);
    fps = findViewById(R.id.metric_fps);
    bitrate = findViewById(R.id.metric_bitrate);
    action = findViewById(R.id.connection_action);
    permissionCard = findViewById(R.id.permission_card);
    findViewById(R.id.wireless_badge).setBackground(rounded(R.color.badge, 15));
    findViewById(R.id.connection_card).setOnClickListener(v -> {
      try {
        startActivity(new Intent(Settings.ACTION_BLUETOOTH_SETTINGS));
      } catch (ActivityNotFoundException e) {
        Toast.makeText(this, getString(R.string.open_bluetooth_in_system_settings_to_pair_your), Toast.LENGTH_LONG).show();
      }
    });
    action.setOnClickListener(v -> {
      if (BuildConfig.UI_PREVIEW) {
        if (previewRunning && previewPhase.equals("connected")) {
          previewPhase = "waiting";
          render();
          return;
        }
        previewRunning = !previewRunning;
        previewPhase = previewRunning ? "waiting" : "idle";
        render();
      } else if (running()) {
        action.setEnabled(false);
        startService(new Intent(this, ConnectionService.class)
            .setAction(phase().equals("connected") ? "DISCONNECT" : "STOP"));
      } else
        requestAndStart(true);
    });
    findViewById(R.id.connection_help).setOnClickListener(v -> help());
    if (BuildConfig.UI_PREVIEW) {
      String state = getIntent().getStringExtra("previewState");
      if (state != null)
        previewPhase = state;
      if (previewPhase.equals("missing")) {
        uiError = sourceProblem();
        sourceUnavailable = !uiError.isEmpty();
      }
      previewRunning = !previewPhase.equals("idle") && !previewPhase.equals("error");
      if (saved != null) {
        previewPhase = saved.getString("previewPhase", previewPhase);
        previewRunning = saved.getBoolean("previewRunning", previewRunning);
      }
    }
    starting = !BuildConfig.UI_PREVIEW && saved == null && !running() && !sourceUnavailable;
    render();
    if (!BuildConfig.UI_PREVIEW && saved == null)
      afterFirstFrame(() -> {
        if (source == PhoneSource.CARLIFE && !preferences.getBoolean("carLifeGuideShown", false)) {
          starting = false;
          render();
          help();
        }
        else requestAndStart(false);
      });
    if (BuildConfig.UI_PREVIEW && getIntent().getBooleanExtra("showHelp", false))
      new Handler(Looper.getMainLooper()).post(this::help);
  }
  private boolean running() {
    return BuildConfig.UI_PREVIEW
        ? previewRunning
        : starting || (ConnectionService.current != null && ConnectionService.current.enabled());
  }
  private void afterFirstFrame(Runnable action) {
    View content = findViewById(android.R.id.content);
    content.getViewTreeObserver().addOnPreDrawListener(new android.view.ViewTreeObserver.OnPreDrawListener() {
      @Override public boolean onPreDraw() {
        content.getViewTreeObserver().removeOnPreDrawListener(this);
        content.post(() -> {
          if (!isFinishing() && !isDestroyed()) action.run();
        });
        return true;
      }
    });
  }
  private String phase() {
    if (!uiError.isEmpty())
      return "error";
    if (BuildConfig.UI_PREVIEW)
      return previewPhase;
    return starting ? "waiting" : NativeBridge.phase;
  }
  private List<String> missingPermissions() {
    List<String> permissions = new ArrayList<>(Arrays.asList(Manifest.permission.BLUETOOTH_CONNECT,
        Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_ADVERTISE));
    if (Build.VERSION.SDK_INT >= 33) {
      permissions.add(Manifest.permission.NEARBY_WIFI_DEVICES);
      permissions.add(Manifest.permission.POST_NOTIFICATIONS);
    } else {
      permissions.add(Manifest.permission.ACCESS_FINE_LOCATION);
      permissions.add(Manifest.permission.ACCESS_COARSE_LOCATION);
    }
    permissions.removeIf(p -> checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED);
    return permissions;
  }
  private void requestAndStart(boolean explicit) {
    uiError = sourceProblem();
    sourceUnavailable = !uiError.isEmpty();
    if (sourceUnavailable) {
      starting = false;
      if (ConnectionService.current != null && ConnectionService.current.enabled())
        startService(new Intent(this, ConnectionService.class).setAction("STOP"));
      render();
      return;
    }
    if (ConnectionService.current != null && ConnectionService.current.enabled()) {
      ConnectionService.current.permissionsUpdated();
      render();
      return;
    }
    List<String> missing = missingPermissions();
    if (!missing.isEmpty()
        && (explicit || !preferences.getBoolean("connectionPermissionsAsked", false))) {
      preferences.edit().putBoolean("connectionPermissionsAsked", true).apply();
      requestRuntime(missing, 1);
      return;
    }
    startWaiting();
  }
  private void refreshSource() {
    ConnectionService service = ConnectionService.current;
    source = service != null && service.enabled() && service.source() != PhoneSource.NONE
        ? service.source() : PhoneSource.detect(this);
    if (BuildConfig.UI_PREVIEW) {
      String previewSource = getIntent().getStringExtra("previewSource");
      source = "carlife".equals(previewSource) ? PhoneSource.CARLIFE
          : "carplus".equals(previewSource) ? PhoneSource.CARPLUS
          : "carwith".equals(previewSource) ? PhoneSource.CARWITH : PhoneSource.ANDROID_AUTO;
      if ("missing".equals(getIntent().getStringExtra("previewState"))) source = PhoneSource.NONE;
    }
    ((TextView) findViewById(R.id.source_description)).setText(source == PhoneSource.NONE
        ? getString(R.string.your_phone_s_car_apps_on_wireless_carplay) : getString(R.string.source_over_wireless_carplay, source.label));
    if (source == PhoneSource.NONE) uiError = getString(R.string.android_auto_missing);
    else if (sourceUnavailable) uiError = "";
    sourceUnavailable = source == PhoneSource.NONE;
  }
  private String sourceProblem() {
    refreshSource();
    return source == PhoneSource.NONE ? getString(R.string.android_auto_missing) : "";
  }
  private void startWaiting() {
    uiError = "";
    starting = true;
    try {
      startForegroundService(new Intent(this, ConnectionService.class));
    } catch (Exception e) {
      starting = false;
      uiError = getString(R.string.could_not_start_the_connection_service_reopen_playbridge);
      android.util.Log.w("PlayBridge", "Connection service could not start", e);
    }
    render();
  }
  @SuppressLint("MissingPermission")
  private BluetoothAdapter adapter() {
    BluetoothManager manager = getSystemService(BluetoothManager.class);
    return manager == null ? null : manager.getAdapter();
  }
  @SuppressLint("MissingPermission")
  private void discoverable() {
    if (checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE)
        != PackageManager.PERMISSION_GRANTED) {
      List<String> missing = missing(Manifest.permission.BLUETOOTH_CONNECT,
          Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_ADVERTISE);
      if (!missing.isEmpty())
        requestRuntime(missing, 2);
      return;
    }
    try {
      startActivity(new Intent(BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE)
              .putExtra(BluetoothAdapter.EXTRA_DISCOVERABLE_DURATION, 300));
    } catch (Exception e) {
      startActivity(new Intent(android.provider.Settings.ACTION_BLUETOOTH_SETTINGS));
    }
  }
  private void help() {
    if (helpDialog != null && helpDialog.isShowing()) return;
    Dialog dialog = new Dialog(this, R.style.HelpDialogTheme);
    helpDialog = dialog;
    dialog.setContentView(R.layout.dialog_help);
    ((TextView) dialog.findViewById(R.id.help_phone_name)).setText(phone.getText());
    if (source == PhoneSource.ANDROID_AUTO || source == PhoneSource.NONE) {
      ((TextView) dialog.findViewById(R.id.help_title)).setText(getString(R.string.set_up_and_connect));
      ((TextView) dialog.findViewById(R.id.help_requirement)).setText(
          getString(R.string.set_up_android_auto_then_pair_with_a));
      dialog.findViewById(R.id.help_tabs).setVisibility(View.VISIBLE);
      dialog.findViewById(R.id.help_tab_android_auto).setOnClickListener(v -> selectHelpTab(dialog, true));
      dialog.findViewById(R.id.help_tab_carplay).setOnClickListener(v -> selectHelpTab(dialog, false));
      selectHelpTab(dialog, true);
      dialog.findViewById(R.id.help_android_auto_settings).setOnClickListener(v -> openAndroidAutoSettings());
      ((TextView) dialog.findViewById(R.id.help_connect_body)).setText(
          getString(R.string.return_to_playbridge_then_open_carplay_on_your));
      ((TextView) dialog.findViewById(R.id.help_reconnect_hint)).setText(
          getString(R.string.next_time_keep_the_head_unit_server_running));
    }
    if (source == PhoneSource.CARPLUS)
      ((TextView) dialog.findViewById(R.id.help_requirement)).setText(
          getString(R.string.complete_sign_in_and_first_time_setup_in));
    if (source == PhoneSource.CARLIFE) {
      if (!BuildConfig.UI_PREVIEW) preferences.edit().putBoolean("carLifeGuideShown", true).apply();
      ((TextView) dialog.findViewById(R.id.help_title)).setText(getString(R.string.set_up_and_connect));
      ((TextView) dialog.findViewById(R.id.help_requirement)).setText(
          getString(R.string.enable_carlife_wireless_connection_in_this_phone_s));
      dialog.findViewById(R.id.help_tabs).setVisibility(View.VISIBLE);
      ((Button) dialog.findViewById(R.id.help_tab_android_auto)).setText(getString(R.string.set_up_carlife));
      dialog.findViewById(R.id.help_tab_android_auto).setOnClickListener(v -> selectHelpTab(dialog, true));
      dialog.findViewById(R.id.help_tab_carplay).setOnClickListener(v -> selectHelpTab(dialog, false));
      dialog.findViewById(R.id.help_carlife_open).setOnClickListener(v -> PhoneSource.openCarLife(this));
      dialog.findViewById(R.id.help_carlife_continue).setOnClickListener(v -> {
        selectHelpTab(dialog, false);
        if (!BuildConfig.UI_PREVIEW) requestAndStart(true);
      });
      ((TextView) dialog.findViewById(R.id.help_connect_body)).setText(
          getString(R.string.start_waiting_in_playbridge_then_open_carplay_on));
      ((TextView) dialog.findViewById(R.id.help_reconnect_hint)).setText(
          getString(R.string.only_a_welcome_screen_or_no_video_reopen));
      selectHelpTab(dialog, true);
    }
    dialog.findViewById(R.id.help_close).setOnClickListener(v -> dialog.dismiss());
    Button discover = dialog.findViewById(R.id.help_discover);
    if (sourceUnavailable) {
      ((TextView) dialog.findViewById(R.id.help_requirement)).setText(uiError);
      discover.setEnabled(false);
      discover.setAlpha(0.5f);
      discover.setText(getString(R.string.setup_required));
    }
    discover.setOnClickListener(v -> { dialog.dismiss(); discoverable(); });
    dialog.findViewById(R.id.help_settings).setOnClickListener(v -> { dialog.dismiss(); openAppSettings(); });
    dialog.setOnDismissListener(value -> { if (helpDialog == dialog) helpDialog = null; });
    dialog.show();
    android.view.Window window = dialog.getWindow();
    window.setGravity(android.view.Gravity.BOTTOM);
    window.setDimAmount(0.45f);
    window.setLayout(-1, -2);
    resizeHelp(dialog);
  }
  private void selectHelpTab(Dialog dialog, boolean androidAuto) {
    dialog.findViewById(R.id.help_android_auto).setVisibility(androidAuto && source != PhoneSource.CARLIFE ? View.VISIBLE : View.GONE);
    dialog.findViewById(R.id.help_carlife).setVisibility(androidAuto && source == PhoneSource.CARLIFE ? View.VISIBLE : View.GONE);
    dialog.findViewById(R.id.help_carplay).setVisibility(androidAuto ? View.GONE : View.VISIBLE);
    int[] ids = {R.id.help_tab_android_auto, R.id.help_tab_carplay};
    for (int i = 0; i < ids.length; i++) {
      Button tab = dialog.findViewById(ids[i]);
      boolean selected = androidAuto == (i == 0);
      tab.setSelected(selected);
      tab.setStateDescription(selected ? getString(R.string.selected) : getString(R.string.not_selected));
      tab.setBackground(rounded(selected ? R.color.accent : R.color.badge, 12));
      tab.setForeground(getDrawable(R.drawable.bg_touch_feedback));
      tab.setTextColor(getColor(selected ? R.color.on_accent : R.color.muted));
    }
    ((ScrollView) dialog.findViewById(R.id.help_scroll)).scrollTo(0, 0);
    resizeHelp(dialog);
  }
  private void resizeHelp(Dialog dialog) {
    ScrollView scroll = dialog.findViewById(R.id.help_scroll);
    scroll.post(() -> {
      int maxHeight = Math.round(getWindowManager().getCurrentWindowMetrics().getBounds().height() * 0.88f)
          - dp(32) - dialog.findViewById(R.id.help_header).getHeight();
      android.view.ViewGroup.LayoutParams layout = scroll.getLayoutParams();
      layout.height = Math.min(scroll.getChildAt(0).getMeasuredHeight(), Math.max(dp(96), maxHeight));
      scroll.setLayoutParams(layout);
    });
  }
  private GradientDrawable rounded(int color, int radius) {
    GradientDrawable d = new GradientDrawable();
    d.setColor(getColor(color));
    d.setCornerRadius(radius * getResources().getDisplayMetrics().density);
    return d;
  }
  private int dp(int value) {
    return Math.round(value * getResources().getDisplayMetrics().density);
  }
  private List<String> missing(String... names) {
    List<String> result = new ArrayList<>();
    for (String name : names)
      if (checkSelfPermission(name) != PackageManager.PERMISSION_GRANTED) result.add(name);
    return result;
  }
  private void requestRuntime(List<String> permissions, int code) {
    SharedPreferences.Editor editor = preferences.edit();
    for (String permission : permissions) editor.putBoolean("asked:" + permission, true);
    editor.apply();
    requestingPermissions = true;
    pendingPermissions.clear();
    pendingPermissions.addAll(permissions);
    render();
    try {
      requestPermissions(permissions.toArray(new String[0]), code);
      watchPermissionUpdates();
    } catch (RuntimeException e) {
      requestingPermissions = false;
      pendingPermissions.clear();
      permissionUpdates.removeCallbacks(permissionCheck);
      render();
      throw e;
    }
  }
  private void watchPermissionUpdates() {
    permissionUpdates.removeCallbacks(permissionCheck);
    if (!requestingPermissions) return;
    lastPermissionState = missingPermissions();
    permissionUpdates.postDelayed(permissionCheck, 150);
  }
  private void checkPermissionUpdates() {
    if (!requestingPermissions || isFinishing() || isDestroyed()) return;
    List<String> current = missingPermissions();
    if (!current.equals(lastPermissionState)) {
      lastPermissionState = current;
      render();
    }
    permissionUpdates.postDelayed(permissionCheck, 150);
  }
  private boolean needsSettings(List<String> permissions) {
    for (String permission : permissions)
      if (!pendingPermissions.contains(permission) && preferences.getBoolean("asked:" + permission, false)
          && !shouldShowRequestPermissionRationale(permission)) return true;
    return false;
  }
  private void openAppSettings() {
    startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
        Uri.parse("package:" + getPackageName())));
  }
  private void openAndroidAutoSettings() {
    try {
      startActivity(new Intent("com.google.android.projection.gearhead.SETTINGS")
          .setPackage("com.google.android.projection.gearhead"));
    } catch (ActivityNotFoundException | SecurityException e) {
      try {
        startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
            Uri.parse("package:com.google.android.projection.gearhead")));
      } catch (ActivityNotFoundException | SecurityException unavailable) {
        Toast.makeText(this, getString(R.string.search_for_android_auto_in_system_settings_and), Toast.LENGTH_LONG).show();
      }
    }
  }
  private void requestBackgroundRunning() {
    try {
      startActivity(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
          Uri.parse("package:" + getPackageName())));
    } catch (android.content.ActivityNotFoundException | SecurityException e) {
      openAppSettings();
    }
  }
  private void permissionRow(String title, String consequence, String cta, Runnable click) {
    PermissionRowView row = permissionRows.get(title);
    if (row == null) {
      row = new PermissionRowView(this);
      permissionRows.put(title, row);
    }
    row.update(title, consequence, cta, click);
    visiblePermissionRows.add(row);
  }
  private void runtimeRow(String title, String consequence, List<String> permissions) {
    if (permissions.isEmpty()) return;
    boolean settings = needsSettings(permissions);
    permissionRow(title, consequence, settings ? getString(R.string.settings) : getString(R.string.allow), () -> {
      if (needsSettings(permissions)) openAppSettings();
      else requestRuntime(permissions, 3);
    });
  }
  private void renderPermissions() {
    visiblePermissionRows.clear();
    if (source == PhoneSource.ANDROID_AUTO || source == PhoneSource.NONE)
      permissionRow(getString(R.string.android_auto_setup), getString(R.string.enable_developer_mode_once_then_start_the_head), getString(R.string.guide), this::help);
    if (source == PhoneSource.CARPLUS)
      permissionRow(getString(R.string.oppo_car_setup), getString(R.string.complete_car_setup_and_allow_background_activity_launches), getString(R.string.guide), this::help);
    if (source == PhoneSource.CARLIFE)
      permissionRow(getString(R.string.carlife_setup), getString(R.string.enable_wireless_connection_in_the_phone_s_car), getString(R.string.guide), this::help);
    if (!sourceUnavailable) {
      if (!getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(getPackageName()))
        permissionRow(getString(R.string.allow_background_operation), getString(R.string.battery_restrictions_may_pause_projection_when_you_switch), getString(R.string.allow),
            this::requestBackgroundRunning);
      List<String> bluetooth = missing(Manifest.permission.BLUETOOTH_CONNECT,
          Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_ADVERTISE);
      runtimeRow(getString(R.string.bluetooth_permission_needed), getString(R.string.allow_bluetooth_to_discover_pair_with_and_reconnect), bluetooth);
      if (bluetooth.isEmpty()) {
        try {
          BluetoothAdapter adapter = adapter();
          if (adapter != null && !adapter.isEnabled())
            permissionRow(getString(R.string.bluetooth_is_off), getString(R.string.turn_on_bluetooth_to_connect_to_carplay), getString(R.string.turn_on), () ->
                startActivity(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE)));
        } catch (SecurityException ignored) {}
      }
      if (Build.VERSION.SDK_INT >= 33) {
        runtimeRow(getString(R.string.nearby_wi_fi_permission_needed), getString(R.string.allow_nearby_wi_fi_access_to_join_your),
            missing(Manifest.permission.NEARBY_WIFI_DEVICES));
      } else {
        List<String> location = missing(Manifest.permission.ACCESS_FINE_LOCATION,
            Manifest.permission.ACCESS_COARSE_LOCATION);
        runtimeRow(getString(R.string.location_permission_needed_for_wi_fi), getString(R.string.android_needs_this_permission_to_join_car_wi), location);
        if (location.isEmpty() && !getSystemService(android.location.LocationManager.class).isLocationEnabled())
          permissionRow(getString(R.string.location_services_are_off), getString(R.string.android_12_requires_location_services_to_connect_to), getString(R.string.turn_on), () ->
              startActivity(new Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS)));
      }
      List<String> notifications = Build.VERSION.SDK_INT >= 33
          ? missing(Manifest.permission.POST_NOTIFICATIONS) : Collections.emptyList();
      if (!notifications.isEmpty())
        runtimeRow(getString(R.string.notification_permission_needed), getString(R.string.allow_notifications_to_see_connection_status_and_pause), notifications);
      else if (!getSystemService(NotificationManager.class).areNotificationsEnabled())
        permissionRow(getString(R.string.notifications_are_off), getString(R.string.enable_notifications_for_connection_status_and_pause_controls), getString(R.string.settings), () ->
            startActivity(new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                .putExtra(Settings.EXTRA_APP_PACKAGE, getPackageName())));
    }
    for (int i = permissionCard.getChildCount() - 1; i >= 0; --i)
      if (!visiblePermissionRows.contains(permissionCard.getChildAt(i))) permissionCard.removeViewAt(i);
    for (int i = 0; i < visiblePermissionRows.size(); ++i) {
      PermissionRowView row = visiblePermissionRows.get(i);
      row.first(i == 0);
      if (permissionCard.indexOfChild(row) != i) {
        if (row.getParent() != null) permissionCard.removeView(row);
        permissionCard.addView(row, i, new LinearLayout.LayoutParams(-1, -2));
      }
    }
    permissionCard.setVisibility(visiblePermissionRows.isEmpty() ? View.GONE : View.VISIBLE);
  }
  private void render() {
    if (!rendered) {
      renderNow();
      rendered = true;
      return;
    }
    if (renderPosted) return;
    renderPosted = true;
    findViewById(android.R.id.content).postOnAnimation(() -> {
      renderPosted = false;
      if (!isFinishing() && !isDestroyed()) renderNow();
    });
  }
  @SuppressLint("MissingPermission")
  private void renderNow() {
    String state = phase();
    boolean active = running(), connected = state.equals("connected"),
            failed = state.equals("error");
    boolean waiting = state.equals("waiting") || state.equals("idle");
    renderPermissions();
    visual.state(connected, active && !failed);
    badge.setBackground(rounded(connected ? R.color.connected_badge : failed ? R.color.error_badge : R.color.neutral_badge, 14));
    badge.setTextColor(getColor(connected ? R.color.connected_text : failed ? R.color.error_text : R.color.neutral_text));
    badge.setText(connected ? getString(R.string.connected)
            : failed        ? getString(R.string.not_ready)
            : active        ? waiting ? getString(R.string.ready) : getString(R.string.connecting)
                            : getString(R.string.paused));
    if (failed) {
      title.setText(sourceUnavailable ? getString(R.string.setup_required) : getString(R.string.connection_incomplete));
      subtitle.setText(uiError.isEmpty() ? getString(R.string.waiting_for_carplay_to_reconnect_2) : uiError);
    } else if (connected) {
      title.setText(getString(R.string.carplay_connected));
      subtitle.setText(getString(R.string.your_maps_and_music_on_the_car_display));
    } else if (active && !waiting) {
      title.setText(state.equals("androidauto") ? getString(R.string.connecting_to_android_auto)
              : state.equals("carlife") ? getString(R.string.waiting_for_your_car_app)
              : state.equals("carlife_handshake") ? getString(R.string.connecting_to_carlife)
              : state.equals("carlife_video") ? getString(R.string.waiting_for_video)
              : state.equals("carplus") ? getString(R.string.opening_oppo_car)
              : state.equals("carwith") ? getString(R.string.opening_carwith)
              : state.equals("joining")     ? getString(R.string.connecting_to_car_wi_fi)
                                            : getString(R.string.connecting_to_carplay));
      subtitle.setText(state.equals("carlife") ? getString(R.string.enable_carlife_wireless_connection_on_this_phone_see)
          : state.equals("carlife_handshake") || state.equals("carlife_video")
          ? getString(R.string.keep_the_phone_s_car_app_running_if)
          : getString(R.string.please_wait_while_the_connection_gets_ready));
    } else if (active) {
      title.setText(getString(R.string.ready_for_carplay));
      subtitle.setText(source == PhoneSource.CARLIFE ? getString(R.string.enable_wireless_connection_in_the_phone_s_car_2)
          : getString(R.string.pair_this_phone_with_a_wireless_carplay_receiver));
    } else {
      title.setText(getString(R.string.connection_paused));
      subtitle.setText(getString(R.string.resume_whenever_you_re_ready));
    }
    String name = null;
    boolean bluetooth = false;
    try {
      BluetoothAdapter a = adapter();
      if (a != null
          && checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
              == PackageManager.PERMISSION_GRANTED) {
        name = a.getName();
        bluetooth = a.isEnabled();
      }
    } catch (Exception ignored) {
    }
    if (name == null || name.trim().isEmpty()) {
      try { name = Settings.Global.getString(getContentResolver(), Settings.Global.DEVICE_NAME); }
      catch (SecurityException ignored) {}
    }
    if (name != null && !name.trim().isEmpty()) {
      if (!name.equals(preferences.getString("phoneName", "")))
        preferences.edit().putString("phoneName", name).apply();
    }
    else name = preferences.getString("phoneName", Build.MODEL);
    phone.setText(name);
    findViewById(R.id.connection_card).setContentDescription(
        getString(R.string.phone_pairing_description, name));
    action.setEnabled(!sourceUnavailable && !requestingPermissions);
    action.setAlpha(sourceUnavailable ? 0.5f : 1f);
    action.setText(sourceUnavailable ? getString(R.string.setup_required) : active ? connected ? getString(R.string.disconnect) : getString(R.string.pause_connection) : getString(R.string.start_waiting));
    action.setBackgroundResource(connected || sourceUnavailable ? R.drawable.bg_disconnect : R.drawable.bg_connect);
    action.setTextColor(getColor(connected || sourceUnavailable ? R.color.button_text : R.color.on_accent));
    hint.setText(sourceUnavailable ? getString(R.string.android_auto_missing) : connected ? getString(R.string.source_streaming_to_carplay, source.label)
            : active
            ? (bluetooth || BuildConfig.UI_PREVIEW ? getString(R.string.paired_carplay_receivers_reconnect_automatically)
                                                   : getString(R.string.turn_on_bluetooth_or_connect_to_a_receiver))
            : getString(R.string.open_playbridge_to_wait_for_a_connection));
    metrics.setVisibility(connected ? View.VISIBLE : View.GONE);
    if (connected)
      updateMetrics(BuildConfig.UI_PREVIEW
              ? "{\"width\":1920,\"height\":1080,\"fps\":60,\"kbps\":2400}"
              : NativeBridge.stats);
  }
  private void updateMetrics(String value) {
    try {
      JSONObject s = new JSONObject(value);
      resolution.setText(s.getInt("width") + " × " + s.getInt("height"));
      fps.setText(getString(R.string.frame_rate_value, s.getInt("fps")));
      bitrate.setText(getString(R.string.bitrate_value, s.getLong("kbps") / 1000.));
    } catch (Exception ignored) {
      resolution.setText("—");
      fps.setText("—");
      bitrate.setText("—");
    }
  }
  @Override
  protected void onNewIntent(Intent intent) {
    super.onNewIntent(intent);
    setIntent(intent);
    render();
  }
  @Override
  public void onSaveInstanceState(Bundle saved) {
    super.onSaveInstanceState(saved);
    saved.putBoolean("requestingPermissions", requestingPermissions);
    saved.putStringArrayList("pendingPermissions", new ArrayList<>(pendingPermissions));
    if (BuildConfig.UI_PREVIEW) {
      saved.putString("previewPhase", previewPhase);
      saved.putBoolean("previewRunning", previewRunning);
    }
  }
  @Override
  public void onResume() {
    super.onResume();
    refreshSource();
    if (!BuildConfig.UI_PREVIEW) {
      NativeBridge.listen(this);
      if (ConnectionService.current != null)
        ConnectionService.current.permissionsUpdated();
    }
    render();
    watchPermissionUpdates();
  }
  @Override public void onStop() {
    permissionUpdates.removeCallbacks(permissionCheck);
    super.onStop();
  }
  @Override
  public void onDestroy() {
    permissionUpdates.removeCallbacks(permissionCheck);
    if (helpDialog != null) helpDialog.dismiss();
    if (!BuildConfig.UI_PREVIEW)
      NativeBridge.listen(null);
    super.onDestroy();
  }
  @Override
  public void onRequestPermissionsResult(int code, String[] names, int[] grants) {
    super.onRequestPermissionsResult(code, names, grants);
    requestingPermissions = false;
    pendingPermissions.clear();
    permissionUpdates.removeCallbacks(permissionCheck);
    if (code == 1)
      startWaiting();
    else if (code == 2) {
      if (ConnectionService.current != null)
        ConnectionService.current.permissionsUpdated();
      if (checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE)
          == PackageManager.PERMISSION_GRANTED)
        discoverable();
    } else if (code == 3) {
      if (ConnectionService.current != null) ConnectionService.current.permissionsUpdated();
      render();
    }
  }
  @Override
  public void event(String code, String detail) {
    if (code.equals("stats")) {
      if (phase().equals("connected"))
        updateMetrics(detail);
    } else if (!code.equals("night")) {
      starting = false;
      if (source == PhoneSource.CARLIFE && code.equals("error") && NativeBridge.phase.equals("error"))
        uiError = getString(R.string.carlife_connection_failed);
      else if (code.equals("connecting") || code.equals("connected") || code.equals("waiting")) uiError = "";
      if (code.equals("error")) android.util.Log.w("PlayBridge", detail);
      render();
    }
  }
}
