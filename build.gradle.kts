import com.android.build.api.dsl.LibraryExtension

plugins {
    alias(libs.plugins.agp.lib) apply false
}

fun String.execute(currentWorkingDir: File = file("./")): String =
    providers.exec {
        workingDir = currentWorkingDir
        commandLine = split("\\s".toRegex())
    }.standardOutput.asText.get().trim()

val gitCommitCount = "git rev-list HEAD --count".execute().toInt()
val gitCommitHash = "git rev-parse --verify --short HEAD".execute()

// KriZygisk keeps the Zygisk family's shared module id `zygisksu` on purpose: Zygisk Next,
// NeoZygisk and NyaZygisk all install under it, other modules and tools look for it, and one
// id means installing KriZygisk replaces an existing family member instead of running next to
// it (two Zygisk implementations at once). Name, version, artifacts and update channel are
// KriZygisk's own. See UPSTREAM.md.
val moduleId by extra("zygisksu")
val moduleName by extra("KriZygisk")
// KriZygisk's own version line (v2.7 follows v2.6-kri.1, which was based on NyaZygisk v2.6).
// module.prop shows only this name; the build number and commit stay in the ZIP name, the
// daemon/injector logs (ZKSU_VERSION) and versionCode.
val verName by extra("v4.7")
// main was squashed on 15.12.2026 (old history: branch history-2026-12-15, 672 commits). A
// pre-squash build shipped versionCode 779 (seen installed on device), so the base must clear
// that number or a manager treats every post-squash build as a downgrade and stops offering the
// update. 800 keeps the computed versionCode above any known pre-squash build, with margin.
val verCode by extra(800 + gitCommitCount)
val commitHash by extra(gitCommitHash)
val minAPatchVersion by extra(10762)
val minKsuVersion by extra(10940)
val minKsudVersion by extra(11425)
val maxKsuVersion by extra(50000)
val minMagiskVersion by extra(26402)
// Inherited storage/protocol namespace, not branding: the daemon, the injector, the monitor,
// the WebUI and existing config.prop files all use this path. Kept as is for this release.
val workDirectory by extra("/data/system_de/kzd")
// Update channel: module.prop points managers at update.json in this repository; the Release
// workflow rewrites it for every published release (version, versionCode, the release ZIP).

val androidMinSdkVersion by extra(25)
val androidTargetSdkVersion by extra(37)
val androidCompileSdkVersion by extra(37)
val androidBuildToolsVersion by extra("37.0.0")
// Don't update NDK unless after careful and detailed tests,
// as explained in https://github.com/JingMatrix/NeoZygisk/pull/36
val androidCompileNdkVersion by extra("27.2.12479018")
val androidSourceCompatibility by extra(JavaVersion.VERSION_21)
val androidTargetCompatibility by extra(JavaVersion.VERSION_21)

tasks.register("Delete", Delete::class) {
    delete(rootProject.layout.buildDirectory)
}

fun Project.configureBaseExtension() {
    extensions.findByType(LibraryExtension::class)?.run {
        namespace = "org.matrix.zygisk"
        compileSdk = androidCompileSdkVersion
        ndkVersion = androidCompileNdkVersion
        buildToolsVersion = androidBuildToolsVersion

        defaultConfig {
            minSdk = androidMinSdkVersion
        }

        lint {
            abortOnError = true
        }
    }
}

subprojects {
    plugins.withId("com.android.library") {
        configureBaseExtension()
    }
}
