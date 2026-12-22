import java.io.File

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Read HAMSTERBALL_SDL3_TAG directly from root CMakeLists.txt so Java org.libsdl.app.*
// and native libSDL3.so always come from the exact same SDL3 release tag.
val rootCmakeFile = rootProject.file("../CMakeLists.txt")
val sdl3Tag: String = run {
    val content = rootCmakeFile.readText()
    val match = Regex("""set\(\s*HAMSTERBALL_SDL3_TAG\s+"([^"]+)"""").find(content)
        ?: error("Could not find HAMSTERBALL_SDL3_TAG in ${rootCmakeFile.absolutePath}")
    match.groupValues[1]
}

val explicitSdl3Dir: String? = (findProperty("SDL3_SOURCE_DIR") as String?)?.takeIf { it.isNotBlank() }
    ?: System.getenv("SDL3_SOURCE_DIR")?.takeIf { it.isNotBlank() }

val sdl3SourceDir: File = if (explicitSdl3Dir != null) {
    File(explicitSdl3Dir).canonicalFile
} else {
    layout.buildDirectory.dir("sdl3-src/$sdl3Tag").get().asFile
}

val prepareSdl3Sources = tasks.register("prepareSdl3Sources") {
    group = "build setup"
    description = "Ensures SDL3 source tree ($sdl3Tag) is available for both Java sources and NDK CMake."

    doLast {
        val sdlActivityJava = File(sdl3SourceDir, "android-project/app/src/main/java/org/libsdl/app/SDLActivity.java")
        val tagMarker = File(sdl3SourceDir, ".hamsterball_sdl3_tag")

        if (explicitSdl3Dir != null) {
            if (!sdlActivityJava.isFile) {
                error(
                    "SDL3_SOURCE_DIR points to '${sdl3SourceDir.absolutePath}', " +
                        "but '${sdlActivityJava.absolutePath}' was not found."
                )
            }
            logger.lifecycle("Using provided SDL3_SOURCE_DIR: ${sdl3SourceDir.absolutePath} (expected $sdl3Tag)")
            return@doLast
        }

        val markerMatches = tagMarker.isFile && tagMarker.readText().trim() == sdl3Tag
        if (sdlActivityJava.isFile && markerMatches) {
            logger.lifecycle("SDL3 $sdl3Tag already prepared at ${sdl3SourceDir.absolutePath}")
            return@doLast
        }

        if (sdl3SourceDir.exists()) {
            sdl3SourceDir.deleteRecursively()
        }
        sdl3SourceDir.parentFile?.mkdirs()

        logger.lifecycle("Cloning SDL3 ($sdl3Tag) into ${sdl3SourceDir.absolutePath}...")
        val proc = ProcessBuilder(
            "git",
            "clone",
            "--depth",
            "1",
            "--branch",
            sdl3Tag,
            "https://github.com/libsdl-org/SDL.git",
            sdl3SourceDir.absolutePath
        ).inheritIO().start()
        val exitCode = proc.waitFor()
        if (exitCode != 0 || !sdlActivityJava.isFile) {
            error("Failed to clone SDL3 tag '$sdl3Tag' (exit code $exitCode)")
        }
        tagMarker.writeText(sdl3Tag)
    }
}

val explicitNdkVersion: String? = (findProperty("ANDROID_NDK_VERSION") as String?)?.takeIf { it.isNotBlank() }
    ?: System.getenv("ANDROID_NDK_VERSION")?.takeIf { it.isNotBlank() }

android {
    namespace = "com.sulthonfn.hamsterballport"
    compileSdk = 35
    if (explicitNdkVersion != null) {
        ndkVersion = explicitNdkVersion
    }

    defaultConfig {
        applicationId = "com.sulthonfn.hamsterballport"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "0.1.0"

        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                abiFilters += listOf("arm64-v8a")
                arguments += listOf(
                    "-DANDROID_PLATFORM=android-26",
                    "-DANDROID_STL=c++_static",
                    "-DHAMSTERBALL_ENABLE_SDL3=ON",
                    "-DHAMSTERBALL_BUILD_CLI_TOOLS=OFF",
                    "-DHAMSTERBALL_BUILD_TESTS=OFF",
                    "-DFETCHCONTENT_SOURCE_DIR_SDL3=${sdl3SourceDir.absolutePath}"
                )
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
        }
    }

    sourceSets["main"] {
        // Always compile org.libsdl.app.* from the exact same SDL3 source tree used by CMake.
        java.srcDir(File(sdl3SourceDir, "android-project/app/src/main/java"))
        java.srcDir("src/main/kotlin")
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    buildTypes {
        getByName("release") {
            isMinifyEnabled = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
        }
    }

    lint {
        abortOnError = false
    }
}

afterEvaluate {
    tasks.matching {
        it.name == "preBuild" ||
            it.name.startsWith("configureCMake") ||
            it.name.startsWith("buildCMake") ||
            it.name.startsWith("compile")
    }.configureEach {
        dependsOn(prepareSdl3Sources)
    }
}
