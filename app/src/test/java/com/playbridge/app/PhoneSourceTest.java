package com.playbridge.app;

import static org.junit.Assert.*;
import org.junit.Test;

public final class PhoneSourceTest {
  private static final class Apps implements PhoneSource.Availability {
    final boolean androidAuto, carWith;
    int carWithChecks;
    Apps(boolean androidAuto, boolean carWith) {
      this.androidAuto = androidAuto;
      this.carWith = carWith;
    }
    public boolean androidAuto() { return androidAuto; }
    public boolean carWith() { ++carWithChecks; return carWith; }
  }
  @Test public void androidAutoWinsWhenBothAreUsable() {
    Apps apps = new Apps(true, true);
    assertEquals(PhoneSource.ANDROID_AUTO, PhoneSource.select(apps));
    assertEquals(0, apps.carWithChecks);
  }
  @Test public void androidAutoDoesNotDependOnCarWith() {
    assertEquals(PhoneSource.ANDROID_AUTO, PhoneSource.select(new Apps(true, false)));
  }
  @Test public void unavailableAndroidAutoFallsBackToUsableCarWith() {
    Apps apps = new Apps(false, true);
    assertEquals(PhoneSource.CARWITH, PhoneSource.select(apps));
    assertEquals(1, apps.carWithChecks);
  }
  @Test public void missingOrUnusableSourcesRequireAndroidAuto() {
    assertEquals(PhoneSource.NONE, PhoneSource.select(new Apps(false, false)));
  }
  @Test public void carPlusWorksWithoutAndroidAutoOrCarWith() {
    PhoneSource.Availability oppo = new PhoneSource.Availability() {
      public boolean androidAuto() { return false; }
      public boolean carWith() { return false; }
      public boolean carPlus() { return true; }
    };
    assertEquals(PhoneSource.CARPLUS, PhoneSource.select(oppo));
    assertEquals(2, PhoneSource.CARPLUS.nativeId);
  }
  @Test public void androidAutoStillWinsOverCarPlus() {
    PhoneSource.Availability all = new PhoneSource.Availability() {
      public boolean androidAuto() { return true; }
      public boolean carWith() { throw new AssertionError("CarWith should not be queried"); }
      public boolean carPlus() { throw new AssertionError("Car+ should not be queried"); }
    };
    assertEquals(PhoneSource.ANDROID_AUTO, PhoneSource.select(all));
  }
  @Test public void localCarLifeIsDetectedAutomaticallyAsFallback() {
    PhoneSource.Availability local = new PhoneSource.Availability() {
      public boolean androidAuto() { return false; }
      public boolean carWith() { return false; }
      public boolean carLife() { return true; }
    };
    assertEquals(PhoneSource.CARLIFE, PhoneSource.select(local));
    assertEquals(3, PhoneSource.CARLIFE.nativeId);
  }
  @Test public void automaticSelectionKeepsAndroidAutoAheadOfLocalCarLife() {
    PhoneSource.Availability local = new PhoneSource.Availability() {
      public boolean androidAuto() { return true; }
      public boolean carWith() { throw new AssertionError("Should not inspect fallback"); }
      public boolean carLife() { throw new AssertionError("Should not inspect fallback"); }
    };
    assertEquals(PhoneSource.ANDROID_AUTO, PhoneSource.select(local));
  }
}
