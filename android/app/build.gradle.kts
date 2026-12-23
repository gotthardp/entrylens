plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "io.github.gotthardp.entrylens"
    compileSdk {
        version = release(37) {
            minorApiLevel = 2
        }
    }

    defaultConfig {
        applicationId = "io.github.gotthardp.entrylens"
        minSdk = 26
        targetSdk = 37
        versionName = "0.1.0"
        // Android installs no update with a lower code: 1.2.3 gives 1002003
        versionCode = versionName!!.split('.').fold(0) { code, part -> code * 1000 + part.toInt() }
        manifestPlaceholders["cleartext"] = "false"
    }

    buildTypes {
        debug {
            // Plain HTTP, for the development server
            manifestPlaceholders["cleartext"] = "true"
        }
        release {
            isMinifyEnabled = false
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures {
        compose = true
        buildConfig = true
    }
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.activity.compose)
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.material3)
    implementation(libs.zxing.android.embedded) // the QR code scanner
    debugImplementation(libs.androidx.compose.ui.tooling)
    testImplementation(libs.junit)
    testImplementation(libs.kotlinx.coroutines.test)
    testImplementation(libs.org.json) // Android's org.json is a stub in unit tests
}
