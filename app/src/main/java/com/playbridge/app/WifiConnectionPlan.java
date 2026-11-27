package com.playbridge.app;

import java.net.InetAddress;
import java.util.Arrays;

/** Keep partial iAP2 credentials from triggering an unnecessary system Wi-Fi request. */
final class WifiConnectionPlan {
  enum Action { WAIT, REUSE, DIRECT, REQUEST_WIFI }
  static Action choose(String host, int port, String ssid, boolean reusable) {
    if (reusable) return Action.REUSE;
    if (!ipv4(host) || port < 1 || port > 65535) return Action.WAIT;
    return ssid.isEmpty() ? Action.DIRECT : Action.REQUEST_WIFI;
  }
  static boolean sameSsid(String wanted, String current) {
    if (wanted == null || wanted.isEmpty() || current == null || current.equals("<unknown ssid>"))
      return false;
    if (current.length() >= 2 && current.startsWith("\"") && current.endsWith("\""))
      current = current.substring(1, current.length() - 1);
    return wanted.equals(current);
  }
  private static boolean ipv4(String host) {
    if (host == null || !host.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}")) return false;
    for (String part : host.split("\\."))
      if (Integer.parseInt(part) > 255) return false;
    return true;
  }
  static boolean sameSubnet(String host, String address, int prefix) {
    if (!ipv4(host) || !ipv4(address) || prefix < 1 || prefix > 32) return false;
    try {
      byte[] a = InetAddress.getByName(address).getAddress(), b = InetAddress.getByName(host).getAddress();
      for (int bit = 0; bit < prefix; bit++)
        if (((a[bit / 8] ^ b[bit / 8]) & (128 >> (bit % 8))) != 0) return false;
      return !Arrays.equals(a, b);
    } catch (Exception e) { return false; }
  }
}
