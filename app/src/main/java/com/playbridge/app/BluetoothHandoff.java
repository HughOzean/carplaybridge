package com.playbridge.app;

/** A new invitation may replace a stale socket only for the same bonded receiver. */
final class BluetoothHandoff {
  static boolean canReplace(String current, String next, boolean incoming) {
    return incoming && current != null && current.matches("(?i)([0-9a-f]{2}:){5}[0-9a-f]{2}")
        && current.equalsIgnoreCase(next);
  }
}
