import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// App build number = the shared engine's FW_BUILD, so phone, tablet and portable line up.
val fwBuild: Int = Regex("#define FW_BUILD\\s+(\\d+)")
    .find(rootProject.file("../src/app/app.h").readText())!!.groupValues[1].toInt()

// Release signing: a keystore from the environment (CI secret) when present, else the
// build falls back to the debug key (installs fine; switching keys needs one reinstall).
val ksFile = System.getenv("FAB_KEYSTORE_FILE")

android {
    namespace = "com.tinkerhaus.fab"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.tinkerhaus.fab"
        minSdk = 31          // Android 12+
        targetSdk = 35
        versionCode = fwBuild
        versionName = "1.0.$fwBuild"
        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++17", "-DFAB_PHONE", "-fexceptions", "-frtti")
                arguments += listOf("-DANDROID_STL=c++_shared")
            }
        }
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
    }

    signingConfigs {
        if (ksFile != null && file(ksFile).exists()) {
            create("release") {
                storeFile = file(ksFile)
                storePassword = System.getenv("FAB_KEYSTORE_PASS")
                keyAlias = System.getenv("FAB_KEY_ALIAS") ?: "fab"
                keyPassword = System.getenv("FAB_KEY_PASS") ?: System.getenv("FAB_KEYSTORE_PASS")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = if (ksFile != null && file(ksFile).exists()) signingConfigs.getByName("release")
                            else signingConfigs.getByName("debug")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    // The on-device feature databases (same files the tablet carries) ship as assets/db.
    sourceSets["main"].assets.srcDirs("../../data")

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures {
        compose = true
        buildConfig = true
    }
    packaging { resources.excludes += "/META-INF/{AL2.0,LGPL2.1}" }
}

dependencies {
    val bom = platform("androidx.compose:compose-bom:2024.12.01")
    implementation(bom)
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-extended")
    implementation("androidx.compose.ui:ui-tooling-preview")
}
