package com.playbridge.app;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import javax.net.ssl.SSLException;
import org.junit.Test;
import static org.junit.Assert.*;

public final class AndroidAutoTlsTest {
  private static String pem(String name) throws Exception {
    try (InputStream in = AndroidAutoTlsTest.class.getResourceAsStream("/" + name)) {
      return new String(in.readAllBytes(), StandardCharsets.US_ASCII);
    }
  }
  private static byte[] deliver(AndroidAutoTls target, byte[] wire, int fragment) throws Exception {
    ByteArrayOutputStream out = new ByteArrayOutputStream();
    for (int p = 0; p < wire.length; p += fragment)
      out.write(target.handshake(Arrays.copyOfRange(wire, p, Math.min(wire.length, p + fragment))));
    return out.toByteArray();
  }
  private static AndroidAutoTls[] pair(int fragment) throws Exception {
    String cert = pem("aap-cert.pem"), key = pem("aap-key.pem");
    AndroidAutoTls client = AndroidAutoTls.create(cert, key), server = AndroidAutoTls.create(cert, key, false);
    byte[] wire = client.handshake(new byte[0]);
    for (int i = 0; i < 30 && (!client.complete() || !server.complete()); i++) {
      byte[] back = deliver(server, wire, fragment);
      wire = deliver(client, back, fragment);
    }
    assertTrue("client mutual TLS 1.2", client.complete());
    assertTrue("server requiring client identity", server.complete());
    return new AndroidAutoTls[]{client, server};
  }
  @Test public void mutualTlsHandlesFragmentedHandshakeAndBidirectionalPcm() throws Exception {
    AndroidAutoTls[] p = pair(17);
    byte[] pcm = new byte[16000];
    for (int i = 0; i < pcm.length; i++) pcm[i] = (byte) i;
    assertArrayEquals(pcm, p[1].decrypt(p[0].encrypt(pcm)));
    assertArrayEquals(new byte[]{0, 7, 8}, p[0].decrypt(p[1].encrypt(new byte[]{0, 7, 8})));
  }
  @Test public void coalescedRecordsKeepAllPlaintext() throws Exception {
    AndroidAutoTls[] p = pair(65535);
    byte[] one = p[0].encrypt(new byte[]{1, 2}), two = p[0].encrypt(new byte[]{3, 4, 5});
    ByteArrayOutputStream wire = new ByteArrayOutputStream(); wire.write(one); wire.write(two);
    assertArrayEquals(new byte[]{1, 2, 3, 4, 5}, p[1].decrypt(wire.toByteArray()));
  }
  @Test public void malformedAndTruncatedRecordsAreRejected() throws Exception {
    AndroidAutoTls[] p = pair(65535);
    byte[] wire = p[0].encrypt(new byte[]{1, 2, 3});
    assertThrows(SSLException.class, () -> p[1].decrypt(Arrays.copyOf(wire, wire.length - 1)));
    assertThrows(SSLException.class, () -> p[0].encrypt(new byte[16001]));
    assertThrows(SSLException.class, () -> p[1].handshake(new byte[0]));
  }
  @Test public void sessionsCannotDecryptEachOthersTraffic() throws Exception {
    AndroidAutoTls[] a = pair(65535), b = pair(65535);
    byte[] wire = a[0].encrypt(new byte[]{4, 5, 6});
    assertThrows(SSLException.class, () -> b[1].decrypt(wire));
  }
}
