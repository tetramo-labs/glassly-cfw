plugins {
    id("com.android.application")
}

android {
    namespace = "ai.glassly.rokid"
    compileSdk = 36

    defaultConfig {
        applicationId = "ai.glassly.rokid"
        minSdk = 31
        targetSdk = 34
        versionCode = 1
        versionName = "0.1.0-dev"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    testOptions {
        unitTests.isReturnDefaultValues = true
    }
}

dependencies {
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20260814")
}
