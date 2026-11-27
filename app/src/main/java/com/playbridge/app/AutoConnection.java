package com.playbridge.app;

import android.Manifest;
import android.annotation.SuppressLint;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.net.*;
import android.net.nsd.*;
import android.net.wifi.WifiNetworkSpecifier;
import android.net.wifi.WifiInfo;
import android.os.*;
import android.provider.Settings;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.concurrent.atomic.AtomicReference;
import org.json.JSONObject;

/**
 * Android owns discovery, RFCOMM sockets and OS network consent. Protocol
 * bytes are interpreted by the native iAP2 client, never by the UI.
 */
final class AutoConnection implements AutoCloseable {
  private static final UUID PHONE = UUID.fromString("00000000-deca-fade-deca-deafdecacafe");
  private static final UUID ACCESSORY = UUID.fromString("00000000-deca-fade-deca-deafdecacaff");
  private static final UUID MARKER = UUID.fromString("2d8d2466-e14d-451c-88bc-7301abea291a");
  private final ConnectionService service;
  private final Handler main = new Handler(Looper.getMainLooper());
  private final ConnectivityManager connectivity;
  private final NsdManager nsd;
  private final SharedPreferences preferences;
  private final Map<String, JSONObject> candidates = new LinkedHashMap<>();
  private final Queue<NsdServiceInfo> resolveQueue = new ArrayDeque<>();
  private final AtomicReference<BluetoothSocket> active = new AtomicReference<>();
  private volatile boolean closed;
  private volatile long bootstrapSession;
  private volatile BluetoothServerSocket listener;
  private volatile BluetoothServerSocket markerListener;
  private volatile BluetoothSocket dialing;
  private NsdManager.DiscoveryListener discovery;
  private ConnectivityManager.NetworkCallback wifiCallback;
  private boolean resolving, launching, joining, bluetoothStarted;
  private long retryAfter;
  private long wifiRound;
  private JSONObject negotiated;
  private boolean sessionReady;
  private int startupFailures;
  final String deviceId;

  AutoConnection(ConnectionService service) {
    this.service = service;
    connectivity = service.getSystemService(ConnectivityManager.class);
    nsd = service.getSystemService(NsdManager.class);
    preferences = service.getSharedPreferences("settings", Context.MODE_PRIVATE);
    String id = null;
    try {
      id = Settings.Secure.getString(service.getContentResolver(), "bluetooth_address");
    } catch (Exception ignored) {
    }
    if (id == null || !id.matches("(?i)([0-9a-f]{2}:){5}[0-9a-f]{2}")
        || id.equals("02:00:00:00:00:00"))
      id = preferences.getString("device", null);
    if (id == null)
      id = "02:"
          + UUID.randomUUID()
                .toString()
                .replace("-", "")
                .substring(0, 10)
                .replaceAll("(..)(?!$)", "$1:")
                .toUpperCase(Locale.ROOT);
    deviceId = id;
    preferences.edit().putString("device", deviceId).apply();
  }
  private void state(String phase, String text) {
    if (!closed && !NativeBridge.running && !launching)
      NativeBridge.onNativeEvent(phase, text);
  }
  void start() {
    state("waiting", service.getString(R.string.ready_for_carplay));
    startDiscovery();
    enableBluetooth();
    main.post(tick);
  }
  void enableBluetooth() {
    if (closed || bluetoothStarted)
      return;
    if (service.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
            == PackageManager.PERMISSION_GRANTED
        && service.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN)
            == PackageManager.PERMISSION_GRANTED) {
      bluetoothStarted = true;
      thread("PlayBridge-BT-listen", () -> listen(false));
      thread("PlayBridge-BT-marker", () -> listen(true));
      thread("PlayBridge-BT-connect", this::dial);
    }
  }
  private void thread(String name, Runnable r) {
    Thread t = new Thread(r, name);
    t.setDaemon(true);
    t.start();
  }
  private void startDiscovery() {
    if (closed || discovery != null)
      return;
    discovery = new NsdManager.DiscoveryListener() {
      public void onDiscoveryStarted(String type) {}
      public void onDiscoveryStopped(String type) {}
      public void onStartDiscoveryFailed(String type, int error) {
        main.post(() -> {
          stopDiscovery();
          if (!closed)
            main.postDelayed(AutoConnection.this::startDiscovery, 5000);
        });
      }
      public void onStopDiscoveryFailed(String type, int error) {}
      public void onServiceFound(NsdServiceInfo info) {
        main.post(() -> {
          if (!closed) {
            resolveQueue.add(info);
            resolveNext();
          }
        });
      }
      public void onServiceLost(NsdServiceInfo info) {
        main.post(() -> candidates.remove(info.getServiceName()));
      }
    };
    try {
      nsd.discoverServices("_airplay._tcp.", NsdManager.PROTOCOL_DNS_SD, discovery);
    } catch (Exception e) {
      discovery = null;
      main.postDelayed(this::startDiscovery, 5000);
    }
  }
  private void stopDiscovery() {
    if (discovery != null) {
      try {
        nsd.stopServiceDiscovery(discovery);
      } catch (Exception ignored) {
      }
      discovery = null;
    }
  }
  private void resolveNext() {
    if (closed || resolving || resolveQueue.isEmpty())
      return;
    NsdServiceInfo info = resolveQueue.remove();
    resolving = true;
    try {
      nsd.resolveService(info, new NsdManager.ResolveListener() {
        public void onResolveFailed(NsdServiceInfo service, int error) {
          main.post(() -> {
            resolving = false;
            resolveNext();
          });
        }
        public void onServiceResolved(NsdServiceInfo found) {
          main.post(() -> {
            resolving = false;
            try {
              String model = attribute(found, "model").toLowerCase(Locale.ROOT);
              String name = found.getServiceName();
              // Do not initiate CarPlay pairing with unrelated TVs/speakers.
              boolean carplay = model.contains("carplay") || model.contains("diplay")
                  || name.toLowerCase(Locale.ROOT).contains("carplay")
                  || name.equals(preferences.getString("receiverName", ""));
              List<InetAddress> addresses = Build.VERSION.SDK_INT >= 34
                  ? found.getHostAddresses()
                  : Collections.singletonList(found.getHost());
              InetAddress ipv4 = null;
              for (InetAddress address : addresses)
                if (address instanceof Inet4Address) {
                  ipv4 = address;
                  break;
                }
              if (carplay && ipv4 != null && found.getPort() > 0) {
                JSONObject value = new JSONObject()
                                       .put("host", ipv4.getHostAddress())
                                       .put("port", found.getPort())
                                       .put("name", name);
                candidates.put(name, value);
                attemptConnection();
              }
            } catch (Exception ignored) {
            }
            resolveNext();
          });
        }
      });
    } catch (RuntimeException e) {
      resolving = false;
      if (!closed)
        main.postDelayed(this::resolveNext, 1000);
    }
  }
  private String attribute(NsdServiceInfo info, String key) {
    byte[] value = info.getAttributes().get(key);
    return value == null ? "" : new String(value, StandardCharsets.UTF_8);
  }
  private final Runnable tick = new Runnable() {
    public void run() {
      if (closed)
        return;
      attemptConnection();
      main.postDelayed(this, 1500);
    }
  };
  private void attemptConnection() {
    if (closed) return;
    if (!NativeBridge.running && !launching && !joining
        && SystemClock.elapsedRealtime() >= retryAfter) {
      if (negotiated != null && negotiated.optInt("port") > 0
          && !negotiated.optString("host").isEmpty())
        connectNegotiated();
      else if (active.get() == null && !candidates.isEmpty()) {
        String preferred = preferences.getString("receiverName", "");
        JSONObject value = candidates.containsKey(preferred)
            ? candidates.get(preferred)
            : candidates.values().iterator().next();
        launch(value);
      }
    }
  }
  private void launch(JSONObject endpoint) {
    if (closed || NativeBridge.running || launching)
      return;
    String host = endpoint.optString("host");
    int port = endpoint.optInt("port");
    if (host.isEmpty() || port < 1 || port > 65535)
      return;
    launching = true;
    retryAfter = SystemClock.elapsedRealtime() + 8000;
    if (endpoint.has("name"))
      preferences.edit().putString("receiverName", endpoint.optString("name")).apply();
    service.openEndpoint(host, port, deviceId);
  }
  void coreState(String code) {
    if (code.equals("connecting")) {
      launching = false;
      sessionReady = false;
    }
    if (code.equals("connected")) {
      sessionReady = true;
      startupFailures = 0;
    }
    if (code.equals("stopped")) {
      launching = false;
      long delay = 5000;
      if (!sessionReady) {
        startupFailures = Math.min(startupFailures + 1, 4);
        if (startupFailures <= 3) delay = 300L << (startupFailures - 1);
      }
      sessionReady = false;
      retryAfter = SystemClock.elapsedRealtime() + delay;
      main.postDelayed(this::attemptConnection, delay);
      main.postDelayed(() -> state("waiting", service.getString(R.string.disconnected_waiting_to_reconnect)), 1800);
    }
  }
  void disconnectSession() {
    // End the session while retaining automatic discovery and reconnect standby.
    retryAfter = SystemClock.elapsedRealtime() + 5000;
  }
  void endpoint(String json) {
    if (closed)
      return;
    try {
      JSONObject next = new JSONObject(json);
      if (next.optLong("bootstrapSession") != bootstrapSession || bootstrapSession == 0) return;
      BluetoothSocket peer = active.get();
      if (peer != null && service.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
              == PackageManager.PERMISSION_GRANTED)
        preferences.edit().putString("bluetoothPeer", peer.getRemoteDevice().getAddress()).apply();
      if (negotiated == null || (next.has("ssid") && !next.has("host") && !next.has("port")))
        negotiated = new JSONObject();
      for (Iterator<String> keys = next.keys(); keys.hasNext();) {
        String key = keys.next();
        negotiated.put(key, next.get(key));
      }
      // Credentials can arrive immediately before the actual 0x4301 endpoint.
      main.removeCallbacks(joinPending);
      main.post(joinPending);
    } catch (Exception ignored) {
    }
  }
  private final Runnable joinPending = this::connectNegotiated;
  private void connectNegotiated() {
    if (closed || negotiated == null || NativeBridge.running || launching || joining)
      return;
    String host = negotiated.optString("host");
    String ssid = negotiated.optString("ssid");
    int port = negotiated.optInt("port");
    // Credentials (0x5703) can identify existing Wi-Fi before endpoint 0x4301.
    for (Network network : connectivity.getAllNetworks()) {
      NetworkCapabilities c = connectivity.getNetworkCapabilities(network);
      if (c == null || !c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) continue;
      boolean matches = c.getTransportInfo() instanceof WifiInfo
          && WifiConnectionPlan.sameSsid(ssid, ((WifiInfo) c.getTransportInfo()).getSSID());
      // SSID may be redacted without location access; subnet matching needs no extra permission.
      if (!matches) {
        LinkProperties link = connectivity.getLinkProperties(network);
        if (link != null)
          for (LinkAddress address : link.getLinkAddresses()) matches |= sameSubnet(host, address);
      }
      if (WifiConnectionPlan.choose(host, port, ssid, matches) == WifiConnectionPlan.Action.REUSE) {
        if (connectivity.bindProcessToNetwork(network)) {
          android.util.Log.i("PlayBridge", "Reusing existing Wi-Fi for CarPlay");
          launch(negotiated);
        } else {
          retryAfter = SystemClock.elapsedRealtime() + 1500;
        }
        return;
      }
    }
    // A different/unknown Wi-Fi still needs a complete endpoint before requesting a join.
    if (WifiConnectionPlan.choose(host, port, ssid, false) == WifiConnectionPlan.Action.WAIT)
      return;
    if (ssid.isEmpty()) {
      launch(negotiated);
      return;
    }
    try {
      joining = true;
      state("joining", service.getString(R.string.connecting_to_car_wi_fi));
      WifiNetworkSpecifier.Builder wifi = new WifiNetworkSpecifier.Builder().setSsid(ssid);
      String pass = negotiated.optString("passphrase");
      if (!pass.isEmpty()) {
        if (negotiated.optInt("security", 2) == 3)
          wifi.setWpa3Passphrase(pass);
        else
          wifi.setWpa2Passphrase(pass);
      }
      NetworkRequest request = new NetworkRequest.Builder()
                                   .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                                   .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                                   .setNetworkSpecifier(wifi.build())
                                   .build();
      if (wifiCallback != null)
        connectivity.unregisterNetworkCallback(wifiCallback);
      final long generation = ++wifiRound;
      wifiCallback = new ConnectivityManager.NetworkCallback() {
        public void onAvailable(Network network) {
          main.post(() -> {
            if (!closed && generation == wifiRound) {
              joining = false;
              connectivity.bindProcessToNetwork(network);
              launch(negotiated);
            }
          });
        }
        public void onUnavailable() {
          main.post(() -> {
            if (!closed && generation == wifiRound) {
              joining = false;
              retryAfter = SystemClock.elapsedRealtime() + 10000;
              state("waiting", service.getString(R.string.car_wi_fi_is_unavailable_waiting_to_retry));
            }
          });
        }
        public void onLost(Network network) {
          main.post(() -> {
            if (!closed && generation == wifiRound) {
              connectivity.bindProcessToNetwork(null);
              service.networkLost();
            }
          });
        }
      };
      connectivity.requestNetwork(request, wifiCallback, 25000);
    } catch (Exception e) {
      joining = false;
      retryAfter = SystemClock.elapsedRealtime() + 10000;
      state("waiting", service.getString(R.string.allow_the_car_wi_fi_connection_then_try));
    }
  }
  static boolean sameSubnet(String host, LinkAddress link) {
    return link.getAddress() instanceof Inet4Address && WifiConnectionPlan.sameSubnet(
        host, link.getAddress().getHostAddress(), link.getPrefixLength());
  }
  @SuppressLint("MissingPermission")
  private BluetoothAdapter adapter() {
    BluetoothManager manager = service.getSystemService(BluetoothManager.class);
    return manager == null ? null : manager.getAdapter();
  }
  @SuppressLint("MissingPermission")
  private void listen(boolean marker) {
    while (!closed) {
      BluetoothServerSocket server = null;
      try {
        BluetoothAdapter adapter = adapter();
        if (adapter == null || !adapter.isEnabled() || (marker && listener == null)) {
          Thread.sleep(2000);
          continue;
        }
        server = marker
            ? adapter.listenUsingRfcommWithServiceRecord("CarPlay Phone", MARKER)
            : adapter.listenUsingInsecureRfcommWithServiceRecord("PlayBridge iAP2", PHONE);
        if (marker)
          markerListener = server;
        else
          listener = server;
        while (!closed) {
          BluetoothSocket socket = server.accept();
          if (socket.getRemoteDevice().getBondState() == BluetoothDevice.BOND_BONDED)
            claim(socket, true);
          else
            socket.close();
        }
      } catch (Exception e) {
        try {
          Thread.sleep(1500);
        } catch (InterruptedException ignored) {
        }
      } finally {
        try {
          if (server != null)
            server.close();
        } catch (IOException ignored) {
        }
        if (marker)
          markerListener = null;
        else
          listener = null;
      }
    }
  }
  @SuppressLint("MissingPermission")
  private void dial() {
    while (!closed) {
      try {
        BluetoothAdapter adapter = adapter();
        if (adapter != null && adapter.isEnabled() && active.get() == null) {
          List<BluetoothDevice> devices = new ArrayList<>(adapter.getBondedDevices());
          String preferred = preferences.getString("bluetoothPeer", "");
          devices.sort((a, b)
                           -> Boolean.compare(
                               b.getAddress().equals(preferred), a.getAddress().equals(preferred)));
          for (BluetoothDevice device : devices) {
            if (closed || active.get() != null)
              break;
            ParcelUuid[] uuids = device.getUuids();
            boolean supported = false;
            if (uuids != null)
              for (ParcelUuid id : uuids)
                if (id.getUuid().equals(ACCESSORY))
                  supported = true;
            if (!supported) {
              device.fetchUuidsWithSdp();
              continue;
            }
            try {
              adapter.cancelDiscovery();
              dialing = device.createInsecureRfcommSocketToServiceRecord(ACCESSORY);
              dialing.connect();
              claim(dialing, false);
            } catch (Exception ignored) {
              try {
                if (dialing != null)
                  dialing.close();
              } catch (IOException ignoredClose) {
              }
            } finally {
              dialing = null;
            }
          }
        }
        Thread.sleep(5000);
      } catch (Exception e) {
        try {
          Thread.sleep(2000);
        } catch (InterruptedException ignored) {
        }
      }
    }
  }
  private synchronized void claim(BluetoothSocket socket, boolean incoming) throws IOException {
    BluetoothSocket previous = active.get();
    if (closed || (previous != null && !BluetoothHandoff.canReplace(
        previous.getRemoteDevice().getAddress(), socket.getRemoteDevice().getAddress(), incoming))) {
      socket.close();
      return;
    }
    active.set(socket);
    bootstrapSession = 0;
    if (previous != null) {
      android.util.Log.i("PlayBridge", "Replacing previous Bluetooth session for the same receiver");
      try { previous.close(); } catch (IOException ignored) {}
    }
    main.post(() -> {
      if (active.get() == socket) negotiated = null;
    });
    thread("PlayBridge-iAP2", () -> {
      long session = 0;
      try {
        main.post(() -> state("bluetooth", service.getString(R.string.bluetooth_connected_preparing_carplay)));
        session = NativeBridge.bootstrapOpen(deviceId);
        if (session == 0)
          throw new IOException("iAP2 initialization failed");
        synchronized (AutoConnection.this) {
          if (active.get() != socket) return;
          bootstrapSession = session;
        }
        InputStream input = socket.getInputStream();
        OutputStream output = socket.getOutputStream();
        byte[] buffer = new byte[8192];
        while (!closed && active.get() == socket && socket.isConnected()) {
          int available = input.available(), count = 0;
          if (available > 0) {
            count = input.read(buffer, 0, Math.min(available, buffer.length));
            if (count < 0)
              break;
          }
          byte[] reply = NativeBridge.bootstrapFeed(
              session, Arrays.copyOf(buffer, count), SystemClock.elapsedRealtime());
          if (reply == null)
            throw new IOException("iAP2 session ended");
          if (reply.length > 0) {
            output.write(reply);
            output.flush();
          }
          if (count == 0)
            Thread.sleep(NativeBridge.running ? 40 : 10);
        }
      } catch (Exception ignored) {
      } finally {
        if (session != 0)
          NativeBridge.bootstrapClose(session);
        boolean released;
        synchronized (AutoConnection.this) {
          released = active.compareAndSet(socket, null);
          if (released) bootstrapSession = 0;
        }
        try {
          socket.close();
        } catch (IOException ignored) {
        }
        if (released) main.post(() -> {
          if (active.get() == null) {
            if (!NativeBridge.running) negotiated = null;
            state("waiting", service.getString(R.string.waiting_for_carplay_to_reconnect));
          }
        });
      }
    });
  }
  public void close() {
    closed = true;
    main.removeCallbacksAndMessages(null);
    stopDiscovery();
    BluetoothSocket socket = active.getAndSet(null);
    try {
      if (socket != null)
        socket.close();
    } catch (IOException ignored) {
    }
    try {
      if (dialing != null)
        dialing.close();
    } catch (IOException ignored) {
    }
    try {
      if (listener != null)
        listener.close();
    } catch (IOException ignored) {
    }
    try {
      if (markerListener != null)
        markerListener.close();
    } catch (IOException ignored) {
    }
    if (wifiCallback != null)
      try {
        connectivity.unregisterNetworkCallback(wifiCallback);
      } catch (Exception ignored) {
      }
    connectivity.bindProcessToNetwork(null);
  }
}
