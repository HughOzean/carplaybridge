package com.playbridge.app;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyFactory;
import java.security.Principal;
import java.security.PrivateKey;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.security.spec.PKCS8EncodedKeySpec;
import java.util.Base64;
import javax.net.ssl.*;

/** Per-session system TLS for the native AAP loopback transport, never for HTTPS. */
final class AndroidAutoTls {
  private static final int MAX_WIRE = 128 * 1024, MAX_PLAIN = 65535;
  private final SSLEngine engine;
  private final ByteBuffer handshakeInput = ByteBuffer.allocate(MAX_WIRE);
  private boolean begun, complete;

  private AndroidAutoTls(SSLEngine engine) { this.engine = engine; }

  static AndroidAutoTls create(String certificate, String key) throws Exception {
    return create(certificate, key, true);
  }
  // The server branch is used by memory-only provider tests; production is client-only.
  static AndroidAutoTls create(String certificate, String key, boolean client) throws Exception {
    X509Certificate cert = (X509Certificate) CertificateFactory.getInstance("X.509")
        .generateCertificate(new ByteArrayInputStream(certificate.getBytes(StandardCharsets.US_ASCII)));
    String encoded = key.replace("-----BEGIN PRIVATE KEY-----", "")
        .replace("-----END PRIVATE KEY-----", "").replaceAll("\\s", "");
    PrivateKey privateKey = KeyFactory.getInstance("RSA")
        .generatePrivate(new PKCS8EncodedKeySpec(Base64.getDecoder().decode(encoded)));
    X509ExtendedKeyManager identity = new X509ExtendedKeyManager() {
      private boolean rsa(String[] types) {
        if (types != null) for (String type : types) if ("RSA".equals(type)) return true;
        return false;
      }
      public String[] getClientAliases(String type, Principal[] issuers) {
        return rsa(new String[]{type}) ? new String[]{"aap"} : null;
      }
      public String chooseClientAlias(String[] types, Principal[] issuers, Socket socket) {
        return rsa(types) ? "aap" : null;
      }
      public String chooseEngineClientAlias(String[] types, Principal[] issuers, SSLEngine peer) {
        return rsa(types) ? "aap" : null;
      }
      public String[] getServerAliases(String type, Principal[] issuers) { return getClientAliases(type, issuers); }
      public String chooseServerAlias(String type, Principal[] issuers, Socket socket) {
        return rsa(new String[]{type}) ? "aap" : null;
      }
      public String chooseEngineServerAlias(String type, Principal[] issuers, SSLEngine peer) {
        return rsa(new String[]{type}) ? "aap" : null;
      }
      public X509Certificate[] getCertificateChain(String alias) {
        return "aap".equals(alias) ? new X509Certificate[]{cert} : null;
      }
      public PrivateKey getPrivateKey(String alias) { return "aap".equals(alias) ? privateKey : null; }
    };
    // AAP's test identity is not Web PKI. This context is private to a single
    // 127.0.0.1 projection session; no process-wide trust defaults are changed.
    X509TrustManager projectionPeer = new X509TrustManager() {
      public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
      public void checkClientTrusted(X509Certificate[] chain, String auth) {}
      public void checkServerTrusted(X509Certificate[] chain, String auth) {}
    };
    SSLContext context = SSLContext.getInstance("TLS");
    context.init(new KeyManager[]{identity}, new TrustManager[]{projectionPeer}, null);
    SSLEngine engine = context.createSSLEngine();
    engine.setUseClientMode(client);
    engine.setEnabledProtocols(new String[]{"TLSv1.2"});
    if (!client) engine.setNeedClientAuth(true);
    return new AndroidAutoTls(engine);
  }
  private void tasks() {
    Runnable task;
    while ((task = engine.getDelegatedTask()) != null) task.run();
  }
  private void finished(SSLEngineResult result) throws SSLException {
    if (result.getStatus() == SSLEngineResult.Status.CLOSED) throw new SSLException("AAP TLS peer closed");
    if (result.getHandshakeStatus() == SSLEngineResult.HandshakeStatus.FINISHED) {
      if (!"TLSv1.2".equals(engine.getSession().getProtocol())) throw new SSLException("AAP requires TLS 1.2");
      complete = true;
    }
  }
  private SSLEngineResult wrap(ByteBuffer plain, ByteArrayOutputStream output) throws SSLException {
    ByteBuffer packet = ByteBuffer.allocate(engine.getSession().getPacketBufferSize());
    for (;;) {
      SSLEngineResult result = engine.wrap(plain, packet);
      finished(result);
      if (result.getStatus() == SSLEngineResult.Status.BUFFER_OVERFLOW) {
        if (packet.capacity() >= MAX_WIRE) throw new SSLException("AAP TLS packet too large");
        packet = ByteBuffer.allocate(Math.min(MAX_WIRE, packet.capacity() * 2));
        continue;
      }
      if (output.size() + packet.position() > MAX_WIRE) throw new SSLException("AAP TLS output limit");
      output.write(packet.array(), 0, packet.position());
      return result;
    }
  }
  synchronized byte[] handshake(byte[] input) throws SSLException {
    if (complete) throw new SSLException("AAP TLS handshake already complete");
    if (input.length > handshakeInput.remaining()) throw new SSLException("AAP TLS handshake input limit");
    handshakeInput.put(input);
    if (!begun) { engine.beginHandshake(); begun = true; }
    ByteArrayOutputStream output = new ByteArrayOutputStream();
    for (int steps = 0; steps < 256 && !complete; steps++) {
      switch (engine.getHandshakeStatus()) {
        case NEED_TASK: tasks(); break;
        case NEED_WRAP:
          wrap(ByteBuffer.allocate(0), output);
          break;
        case NEED_UNWRAP: {
          handshakeInput.flip();
          SSLEngineResult result;
          try { result = engine.unwrap(handshakeInput, ByteBuffer.allocate(MAX_PLAIN)); }
          finally { handshakeInput.compact(); }
          finished(result);
          if (result.bytesProduced() != 0 || result.getStatus() == SSLEngineResult.Status.BUFFER_OVERFLOW)
            throw new SSLException("Unexpected application data during AAP TLS handshake");
          if (result.getStatus() == SSLEngineResult.Status.BUFFER_UNDERFLOW) return output.toByteArray();
          if (result.bytesConsumed() == 0 && engine.getHandshakeStatus() == SSLEngineResult.HandshakeStatus.NEED_UNWRAP)
            return output.toByteArray();
          break;
        }
        default: throw new SSLException("Unexpected AAP TLS handshake state");
      }
    }
    if (!complete && engine.getHandshakeStatus() != SSLEngineResult.HandshakeStatus.NEED_UNWRAP)
      throw new SSLException("AAP TLS handshake made no progress");
    if (complete && handshakeInput.position() != 0) throw new SSLException("Trailing AAP TLS handshake bytes");
    return output.toByteArray();
  }
  synchronized boolean complete() { return complete; }
  synchronized byte[] encrypt(byte[] data) throws SSLException {
    if (!complete || data.length > 16000) throw new SSLException("Invalid AAP TLS write");
    ByteBuffer input = ByteBuffer.wrap(data);
    ByteArrayOutputStream output = new ByteArrayOutputStream();
    while (input.hasRemaining()) {
      SSLEngineResult result = wrap(input, output);
      if (result.getHandshakeStatus() == SSLEngineResult.HandshakeStatus.NEED_TASK) tasks();
      if (result.getStatus() != SSLEngineResult.Status.OK || result.bytesConsumed() == 0)
        throw new SSLException("AAP TLS write made no progress");
    }
    return output.toByteArray();
  }
  synchronized byte[] decrypt(byte[] data) throws SSLException {
    if (!complete || data.length == 0 || data.length > 65535) throw new SSLException("Invalid AAP TLS frame");
    ByteBuffer input = ByteBuffer.wrap(data), plain = ByteBuffer.allocate(MAX_PLAIN);
    while (input.hasRemaining()) {
      SSLEngineResult result = engine.unwrap(input, plain);
      finished(result);
      if (result.getHandshakeStatus() == SSLEngineResult.HandshakeStatus.NEED_TASK) tasks();
      if (result.getStatus() != SSLEngineResult.Status.OK || result.bytesConsumed() == 0)
        throw new SSLException("Incomplete or oversized AAP TLS record");
      if (engine.getHandshakeStatus() != SSLEngineResult.HandshakeStatus.NOT_HANDSHAKING)
        throw new SSLException("Unexpected AAP TLS renegotiation");
    }
    byte[] result = new byte[plain.position()];
    plain.flip(); plain.get(result);
    return result;
  }
}
