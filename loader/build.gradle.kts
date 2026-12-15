import java.nio.file.Paths
import org.gradle.internal.os.OperatingSystem

plugins {
    alias(libs.plugins.agp.lib)
}

val verCode: Int by rootProject.extra
val verName: String by rootProject.extra
val commitHash: String by rootProject.extra
val workDirectory: String by rootProject.extra
val minAPatchVersion: Int by rootProject.extra
val minKsuVersion: Int by rootProject.extra
val maxKsuVersion: Int by rootProject.extra
val minMagiskVersion: Int by rootProject.extra

fun Project.findInPath(executable: String, property: String): String? {
    val pathEnv = System.getenv("PATH")
    return pathEnv.split(File.pathSeparator).map { folder ->
        Paths.get("${folder}${File.separator}${executable}${if (OperatingSystem.current().isWindows) ".exe" else ""}")
            .toFile()
    }.firstOrNull { path ->
        path.exists()
    }?.absolutePath ?: properties.getOrDefault(property, null) as? String?
}

val ccachePath by lazy {
    project.findInPath("ccache", "ccache.path")?.also {
        println("loader: Use ccache: $it")
    }
}

val defaultCFlags = arrayOf(
    "-Wall", "-Wextra",
    "-fno-rtti", "-fno-exceptions",
    "-fno-stack-protector", "-fomit-frame-pointer",
    "-Wno-builtin-macro-redefined", "-D__FILE__=__FILE_NAME__",
    "-DWORK_DIRECTORY=\"${workDirectory}\""
)

// -fno-plt: calls to libc and friends load their address from the GOT instead of going through a
// PLT stub. Every binary is linked with BIND_NOW, so nothing is resolved lazily either way. Only
// the x86_64 code generator acts on it (about 5.4 KB less there); arm, arm64 and riscv64 code
// is unchanged (zygiskd differs only in its build id).
val releaseFlags = arrayOf(
    "-Oz", "-flto", "-fno-plt",
    "-Wno-unused", "-Wno-unused-parameter",
    "-fvisibility=hidden", "-fvisibility-inlines-hidden",
    "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
    "-ffunction-sections", "-fdata-sections",
    "-g0", // after the NDK's -g; yukiplt_static keeps -g so libzygisk's unwind info stays (external/CMakeLists.txt)
)

val releaseLinkerFlags = listOf(
    "-Oz", "-flto", "-fno-plt",
    "-Wl,--exclude-libs,ALL",
    "-Wl,--gc-sections",
    "-Wl,--icf=safe",
    "-Wl,--strip-all",
    "-Wl,--pack-dyn-relocs=android",
).joinToString(" ")

android {
    buildFeatures {
        androidResources = false
        buildConfig = false
        prefab = true
    }

    externalNativeBuild.cmake {
        path("src/CMakeLists.txt")
        version = "4.1.2"
        buildStagingDirectory = layout.buildDirectory.get().asFile
    }

    defaultConfig {
        ndk.abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64", "riscv64")
        externalNativeBuild.cmake {
            cFlags("-std=c18", *defaultCFlags)
            cppFlags("-std=c++20", *defaultCFlags)
            ccachePath?.let {
                arguments += "-DNDK_CCACHE=$it"
            }
            // 16 KiB page kernels (arm64-v8a, x86_64; Android 15+ incl. 17): NDK 27 links with
            // 4 KiB PT_LOAD alignment by default, which neither bionic nor the kernel can map
            // there. This sets -z max-page-size=16384 on those ABIs and drops the compile-time
            // PAGE_SIZE macro, so page sizes come from the running kernel. 4 KiB kernels load
            // 16 KiB-aligned files unchanged. Checked by module/test/elf_pages/check.py.
            arguments += "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"
            // Root-implementation version gates of the daemon (zygiskd, loader/src/daemon).
            arguments += "-DMIN_APATCH_VERSION=$minAPatchVersion"
            arguments += "-DMIN_KSU_VERSION=$minKsuVersion"
            arguments += "-DMAX_KSU_VERSION=$maxKsuVersion"
            arguments += "-DMIN_MAGISK_VERSION=$minMagiskVersion"
        }
    }

    buildTypes {
        debug {
            externalNativeBuild.cmake {
                cFlags += "-DZYGISK_DEBUG"
                cppFlags += "-DZYGISK_DEBUG"
                arguments += "-DZKSU_VERSION=$verName-$verCode-$commitHash-debug"
            }
        }
        release {
            externalNativeBuild.cmake {
                cFlags += releaseFlags
                cppFlags += releaseFlags
                arguments += "-DZKSU_VERSION=$verName-$verCode-$commitHash-release"
                // AGP configures release as CMAKE_BUILD_TYPE=RelWithDebInfo, whose per-config
                // flags ("-O2 -g -DNDEBUG") come after cFlags/cppFlags and so silently turned the
                // -Oz above into -O2. Keep NDEBUG (as before) and drop the rest: -Oz takes effect
                // (arm64: libzygisk.so -61 KB, libzygisk_ptrace.so -23 KB). -g never shipped
                // (--strip-all), and CMAKE_BUILD_TYPE stays, so Dobby keeps its release mode.
                arguments += "-DCMAKE_C_FLAGS_RELWITHDEBINFO=-DNDEBUG"
                arguments += "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-DNDEBUG"
                arguments += "-DCMAKE_SHARED_LINKER_FLAGS=$releaseLinkerFlags"
                arguments += "-DCMAKE_EXE_LINKER_FLAGS=$releaseLinkerFlags"
            }
        }
    }
}
