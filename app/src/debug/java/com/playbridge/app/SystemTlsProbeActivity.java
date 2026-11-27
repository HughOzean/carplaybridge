package com.playbridge.app;
import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/** Exercises the device's actual TLS provider without networking or native libraries. */
public final class SystemTlsProbeActivity extends Activity {
  private String pem(String name) throws Exception {
    try (InputStream in = getAssets().open(name)) {
      return new String(in.readAllBytes(), StandardCharsets.US_ASCII);
    }
  }
  @Override public void onCreate(Bundle state) {
    super.onCreate(state);
    new Thread(() -> {
      try {
        String cert = pem("aap-cert.pem"), key = pem("aap-key.pem");
        AndroidAutoTls client = AndroidAutoTls.create(cert, key), server = AndroidAutoTls.create(cert, key, false);
        byte[] wire = client.handshake(new byte[0]);
        for (int i = 0; i < 30 && (!client.complete() || !server.complete()); i++) {
          ByteArrayOutputStream back = new ByteArrayOutputStream();
          for (int p = 0; p < wire.length; p += 17)
            back.write(server.handshake(Arrays.copyOfRange(wire, p, Math.min(wire.length, p + 17))));
          byte[] reply = back.toByteArray();
          wire = reply.length == 0 ? new byte[0] : client.handshake(reply);
        }
        if (!client.complete() || !server.complete()) throw new IOException("Handshake incomplete");
        byte[] pcm = new byte[16000];
        for (int i = 0; i < pcm.length; i++) pcm[i] = (byte) i;
        if (!Arrays.equals(pcm, server.decrypt(client.encrypt(pcm)))) throw new IOException("PCM mismatch");
        if (!Arrays.equals(new byte[]{0, 7}, client.decrypt(server.encrypt(new byte[]{0, 7})))) throw new IOException("Reply mismatch");
        Log.i("PlayBridgeTest", "PASS system provider mutual TLS1.2, fragmented handshake and 16000-byte PCM roundtrip");
      } catch (Exception e) { Log.e("PlayBridgeTest", "FAIL system TLS provider", e); }
      finally { runOnUiThread(this::finish); }
    }, "system-tls-probe").start();
  }
}
