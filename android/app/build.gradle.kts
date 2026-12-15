import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Release signing comes from android/keystore.properties, which is never committed
// (see docs/RELEASE.md), or from environment variables of the same names in CI:
//   storeFile=/path/to/release.jks  storePassword=...  keyAlias=...  keyPassword=...
val signing = Properties().apply {
    val f = rootProject.file("keystore.properties")
    if (f.exists()) f.inputStream().use { load(it) }
    for (k in listOf("storeFile", "storePassword", "keyAlias", "keyPassword")) {
        System.getenv("HANDHELDEMU_" + k.uppercase())?.let { setProperty(k, it) }
    }
}
val hasSigning = signing.getProperty("storeFile") != null

fun prop(name: String) = providers.gradleProperty(name).get()

// Output files are named like MnemoEmu-0.1.0-release.apk.
base.archivesName = prop("appName").replace(" ", "") + "-" + prop("versionName")

android {
    // The Kotlin package stays dev.handheldemu; the published id comes from appId.
    namespace = "dev.handheldemu"
    compileSdk = 36

    defaultConfig {
        applicationId = prop("appId")
        minSdk = 24
        targetSdk = 36  // Google Play requires API 36 for new apps and updates since August 2026
        versionCode = prop("versionCode").toInt()
        versionName = prop("versionName")
        resValue("string", "app_name", prop("appName"))
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }
        externalNativeBuild {
            cmake {
                cppFlags += "-std=c++17"
                arguments += "-DANDROID_STL=c++_static"
            }
        }
    }

    signingConfigs {
        if (hasSigning) {
            create("release") {
                storeFile = file(signing.getProperty("storeFile"))
                storePassword = signing.getProperty("storePassword")
                keyAlias = signing.getProperty("keyAlias")
                keyPassword = signing.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            if (hasSigning) signingConfig = signingConfigs.getByName("release")
            ndk { debugSymbolLevel = "SYMBOL_TABLE" }  // readable native crash reports in Play Console
        }
        debug {
            // Emulation is too slow without optimisation, even when debugging.
            externalNativeBuild { cmake { arguments += "-DCMAKE_BUILD_TYPE=Release" } }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }

    buildFeatures {
        resValues = true
    }
}
