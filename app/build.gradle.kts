import java.util.Properties
plugins { id("com.android.application") }
fun option(name: String) = providers.gradleProperty("playbridge.$name").orNull
    ?: providers.gradleProperty("carplaywith.$name").orNull // Legacy script compatibility.
val uiPreview = option("uiPreview") == "true"
val signingPath = option("signingProperties")
    ?: providers.environmentVariable("PLAYBRIDGE_SIGNING_PROPERTIES").orNull
    ?: providers.environmentVariable("CARPLAYWITH_SIGNING_PROPERTIES").orNull
    ?: ".signing/release.properties"
val signingPropertiesFile = rootProject.file(signingPath)
val signing = Properties().apply { if (signingPropertiesFile.isFile) signingPropertiesFile.inputStream().use { load(it) } }
android {
    namespace = "com.playbridge.app"
    compileSdk = 35
    defaultConfig {
        applicationId = "com.playbridge.app"
        minSdk = 31
        targetSdk = 34
        versionCode = 21
        versionName = "0.3.0"
        ndk { abiFilters += "arm64-v8a" }
        manifestPlaceholders["appLabel"] = if (uiPreview) "PlayBridge Preview" else "PlayBridge"
        buildConfigField("boolean", "UI_PREVIEW", uiPreview.toString())
    }
    buildFeatures { buildConfig = true }
    if (uiPreview) sourceSets.getByName("main").jniLibs.setSrcDirs(emptyList<String>())
    signingConfigs {
        if (signingPropertiesFile.isFile) create("portableRelease") {
            storeFile = signingPropertiesFile.parentFile.resolve(signing.getProperty("storeFile"))
            storeType = signing.getProperty("storeType", "PKCS12")
            storePassword = signing.getProperty("storePassword")
            keyAlias = signing.getProperty("keyAlias")
            keyPassword = signing.getProperty("keyPassword")
        }
    }
    buildTypes {
        debug { isMinifyEnabled = false; if (uiPreview) { applicationIdSuffix = ".preview"; versionNameSuffix = "-preview" } }
        release {
            isDebuggable = false
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            if (signingPropertiesFile.isFile) signingConfig = signingConfigs.getByName("portableRelease")
        }
    }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    bundle { language { enableSplit = false } }
    packaging {
        jniLibs { useLegacyPackaging = true }
        dex { useLegacyPackaging = true }
    }
}
tasks.matching { it.name in setOf("packageRelease", "packageReleaseBundle", "signReleaseBundle") }.configureEach {
    doFirst { check(signingPropertiesFile.isFile && !uiPreview) { "Release requires a persistent signing key. Run python init_signing.py once or supply -Pplaybridge.signingProperties=<file>." } }
}

dependencies { testImplementation("junit:junit:4.13.2") }
