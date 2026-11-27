package com.playbridge.app;
import org.junit.Test;
import static org.junit.Assert.*;
public final class BluetoothHandoffTest {
  @Test public void sameBondedReceiverCanReplaceItsStaleConnection() {
    assertTrue(BluetoothHandoff.canReplace("AA:BB:CC:DD:EE:FF", "aa:bb:cc:dd:ee:ff", true));
  }
  @Test public void anotherReceiverCannotTakeOver() {
    assertFalse(BluetoothHandoff.canReplace("AA:BB:CC:DD:EE:FF", "11:22:33:44:55:66", true));
    assertFalse(BluetoothHandoff.canReplace("", "", true));
  }
  @Test public void backgroundDialCannotDisplaceIncomingInvitation() {
    assertFalse(BluetoothHandoff.canReplace("AA:BB:CC:DD:EE:FF", "AA:BB:CC:DD:EE:FF", false));
  }
}
