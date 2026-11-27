import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Properties;

/** Read Java signing properties without exposing passwords as process arguments. */
class SignApk {
  public static void main(String[] args) throws Exception {
    Path propertiesFile = Path.of(args[0]).toAbsolutePath();
    Properties properties = new Properties();
    try (var input = Files.newInputStream(propertiesFile)) { properties.load(input); }
    Path keystore = propertiesFile.getParent().resolve(properties.getProperty("storeFile"));
    String executable = System.getProperty("os.name").startsWith("Windows") ? "java.exe" : "java";
    String java = Path.of(System.getProperty("java.home"), "bin", executable).toString();
    var process = new ProcessBuilder(List.of(java, "-jar", args[1], "sign",
        "--ks", keystore.toString(), "--ks-type", properties.getProperty("storeType", "PKCS12"),
        "--ks-key-alias", properties.getProperty("keyAlias"),
        "--ks-pass", "env:PLAYBRIDGE_PACK_STORE_PASSWORD",
        "--key-pass", "env:PLAYBRIDGE_PACK_KEY_PASSWORD",
        "--v1-signing-enabled", "false", "--v2-signing-enabled", "true",
        "--v3-signing-enabled", "false", "--v4-signing-enabled", "false",
        "--out", args[3], args[2]));
    process.environment().put("PLAYBRIDGE_PACK_STORE_PASSWORD", properties.getProperty("storePassword"));
    process.environment().put("PLAYBRIDGE_PACK_KEY_PASSWORD", properties.getProperty("keyPassword"));
    int result = process.inheritIO().start().waitFor();
    if (result != 0) throw new IllegalStateException("APK signing failed: " + result);
  }
}
