# Keep only the names resolved through JNI; Java-only helpers remain shrinkable.
-keep class com.playbridge.app.NativeBridge {
    native <methods>;
    public static void onNativeEvent(java.lang.String, java.lang.String);
    public static void onBootstrapEndpoint(java.lang.String);
}
-keep class com.playbridge.app.AndroidAutoTls {
    static com.playbridge.app.AndroidAutoTls create(java.lang.String, java.lang.String);
    byte[] handshake(byte[]);
    boolean complete();
    byte[] encrypt(byte[]);
    byte[] decrypt(byte[]);
}
