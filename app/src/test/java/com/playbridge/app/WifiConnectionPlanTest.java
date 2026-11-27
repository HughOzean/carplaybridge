package com.playbridge.app;
import org.junit.Test;
import static org.junit.Assert.*;

public final class WifiConnectionPlanTest {
  @Test public void credentialsBeforeEndpointNeverAskToJoin() {
    assertEquals(WifiConnectionPlan.Action.WAIT, WifiConnectionPlan.choose("", 0, "CarPlay", false));
    assertEquals(WifiConnectionPlan.Action.WAIT, WifiConnectionPlan.choose("10.0.0.5", 0, "CarPlay", false));
  }
  @Test public void existingWifiWinsEvenWithNegotiatedCredentials() {
    assertEquals(WifiConnectionPlan.Action.REUSE, WifiConnectionPlan.choose("10.0.0.5", 7100, "CarPlay", true));
  }
  @Test public void matchingSsidReusesWifiBeforeEndpointArrives() {
    boolean matches = WifiConnectionPlan.sameSsid("CarPlay", "\"CarPlay\"");
    assertEquals(WifiConnectionPlan.Action.REUSE, WifiConnectionPlan.choose("", 0, "CarPlay", matches));
    assertEquals(WifiConnectionPlan.Action.REUSE, WifiConnectionPlan.choose("10.0.0.5", 0, "CarPlay", matches));
    assertEquals(WifiConnectionPlan.Action.WAIT, WifiConnectionPlan.choose("", 0, "Other", false));
  }
  @Test public void onlyCompleteEndpointOnDifferentNetworkAsksToJoin() {
    assertEquals(WifiConnectionPlan.Action.REQUEST_WIFI, WifiConnectionPlan.choose("10.0.0.5", 7100, "CarPlay", false));
    assertEquals(WifiConnectionPlan.Action.DIRECT, WifiConnectionPlan.choose("10.0.0.5", 7100, "", false));
    assertEquals(WifiConnectionPlan.Action.WAIT, WifiConnectionPlan.choose("999.0.0.1", 7100, "CarPlay", false));
  }
  @Test public void ssidQuotesAndUnicodeMatchButRedactionDoesNot() {
    assertTrue(WifiConnectionPlan.sameSsid("车机", "\"车机\""));
    assertFalse(WifiConnectionPlan.sameSsid("car", "<unknown ssid>"));
    assertFalse(WifiConnectionPlan.sameSsid("", "\"\""));
    assertFalse(WifiConnectionPlan.sameSsid("car", "Car"));
  }
  @Test public void subnetMatchesActualPrefixAndExcludesOwnAddress() {
    assertTrue(WifiConnectionPlan.sameSubnet("10.0.0.5", "10.0.0.107", 24));
    assertTrue(WifiConnectionPlan.sameSubnet("172.16.2.5", "172.16.3.7", 23));
    assertFalse(WifiConnectionPlan.sameSubnet("10.0.1.5", "10.0.0.107", 24));
    assertFalse(WifiConnectionPlan.sameSubnet("10.0.0.107", "10.0.0.107", 24));
    assertFalse(WifiConnectionPlan.sameSubnet("", "10.0.0.107", 24));
  }
}
