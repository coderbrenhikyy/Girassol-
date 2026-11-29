// Projeto Girassol v3.1.0 — app/build.gradle.kts
plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Fechamento do Lote 3 (pendência A): backends nativos reais ativados por propriedades Gradle.
//   gradle -Pgirassol.llamaDir=<llama.cpp> -Pgirassol.filamentDir=<filament android-native> :app:assembleDebug
// Sem as propriedades, o APK usa os backends Null/simbólico (build local sem downloads).
val llamaDir: String? = providers.gradleProperty("girassol.llamaDir").orNull?.takeIf { it.isNotBlank() }
val filamentDir: String? = providers.gradleProperty("girassol.filamentDir").orNull?.takeIf { it.isNotBlank() }

android {
    namespace = "com.girassol"
    compileSdk = 36
    ndkVersion = "30.0.16248370"

    defaultConfig {
        applicationId = "com.girassol"
        minSdk = 26
        targetSdk = 36
        versionCode = 310
        versionName = "3.1.0"
        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-fexceptions", "-frtti")
                arguments += listOf("-DANDROID_STL=c++_shared")
                llamaDir?.let { arguments += listOf("-DGIRASSOL_WITH_LLAMA=ON", "-DLLAMA_CPP_DIR=$it") }
                filamentDir?.let { arguments += listOf("-DGIRASSOL_WITH_FILAMENT=ON", "-DFILAMENT_DIR=$it") }
            }
        }
        ndk { abiFilters += listOf("arm64-v8a") }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    // O modelo .gguf é estritamente externo ao APK (carregado de <filesDir>/models sob demanda).
    androidResources {
        ignoreAssetsPattern = "!.svn:!.git:!.ds_store:!*.scc:.*:!CVS:!thumbs.db:!picasa.ini:!*~:!*.gguf"
    }
    packaging { resources.excludes += listOf("**/*.gguf") }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures { compose = true }
    sourceSets["main"].java.srcDirs("src/main/kotlin")
    sourceSets["test"].java.srcDirs("src/test/kotlin")
    testOptions { unitTests.isReturnDefaultValues = true }
}

kotlin {
    compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2025.09.00")
    implementation(composeBom)
    implementation("androidx.core:core-ktx:1.17.0")
    implementation("androidx.activity:activity-compose:1.11.0")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.9.4")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.9.4")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.10.2")
    debugImplementation("androidx.compose.ui:ui-tooling")
    implementation("androidx.compose.ui:ui-tooling-preview")

    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20250517")   // org.json real na JVM (o android.jar só tem stubs)
}
