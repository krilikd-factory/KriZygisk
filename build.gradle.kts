import com.android.build.api.dsl.LibraryExtension

plugins {
    alias(libs.plugins.agp.lib) apply false
}

fun String.execute(currentWorkingDir: File = file("./")): String =
    providers.exec {
        workingDir = currentWorkingDir
        commandLine = split("\\s".toRegex())
    }.standardOutput.asText.get().trim()

// The fork point in NyaZygisk. Its history is joined to main and is not counted in versionCode.
val upstreamBase = "8612bc4599278de89cc093b51d42c1c864bec9c4"
val gitCommitCount = "git rev-list HEAD ^$upstreamBase --count".execute().toInt()
val gitCommitHash = "git rev-parse --verify --short HEAD".execute()

// KriZygisk's own module id. Up to v4.8 it was `zygisksu`, the id Zygisk Next and its forks use,
// and tools that go by the id listed KriZygisk as one of them. customize.sh retires an earlier
// KriZygisk found under the old id and stops next to any other Zygisk. See UPSTREAM.md, rule 1.
val moduleId by extra("krizygisk")
val moduleName by extra("KriZygisk")
// KriZygisk's own version line (v2.7 follows v2.6-kri.1, which was based on NyaZygisk v2.6).
// module.prop shows only this name; the build number and commit stay in the ZIP name, the
// daemon/injector logs (ZKSU_VERSION) and versionCode.
val verName by extra("v4.9.7")
// main was squashed on 15.12.2026 (old history: branch history-2026-12-15, 672 commits); the
// base keeps versionCode rising past v4.1 (671). CI's full checkout counts the whole history,
// so 81ddb10 already built as versionCode 779 and the count only ever rises from there; the
// base needs no lift. Only the version name is bumped (all prior builds showed v4.6).
val verCode by extra(672 + gitCommitCount)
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
