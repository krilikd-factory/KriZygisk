# zygiskd, the root daemon (C since stage 2 of docs/SIZE_PLAN.md; it replaced the Rust daemon
# with the same protocol, files and behaviour). Installed as bin/zygiskd64 / bin/zygiskd32.
#
# Its own directory so that its link keeps the symbols: module/build.gradle.kts splits them
# into zygiskd.debug and ships the binary stripped, with a gnu-debuglink and the build id.
string(REPLACE "-Wl,--strip-all" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")

aux_source_directory(. ZYGISKD_SRC_LIST)
add_executable(libzygiskd.so ${ZYGISKD_SRC_LIST})
target_compile_definitions(libzygiskd.so PRIVATE
    _GNU_SOURCE
    MIN_APATCH_VERSION=${MIN_APATCH_VERSION}
    MIN_KSU_VERSION=${MIN_KSU_VERSION}
    MAX_KSU_VERSION=${MAX_KSU_VERSION}
    MIN_MAGISK_VERSION=${MIN_MAGISK_VERSION})
# Debug info for the detached symbol file only; the shipped binary is stripped. Paths in it are
# relative to the repository (K18): the build id and the debuglink CRC of the shipped binary are
# computed over the debug info, so an absolute checkout path made the release ZIP differ by
# where it was built. The build directory is inside the repository too, so one map covers both.
get_filename_component(KZ_REPO_ROOT "${CMAKE_SOURCE_DIR}/../.." ABSOLUTE)
target_compile_options(libzygiskd.so PRIVATE -g "-ffile-prefix-map=${KZ_REPO_ROOT}=.")
# arm64: atomics inline (LL/SC) instead of the outline helpers, which bring compiler-rt's CPU
# feature probe (a constructor run at every start) along with them. The daemon's atomics are
# flags and counters, not a contended hot path.
if(ANDROID_ABI STREQUAL "arm64-v8a")
    target_compile_options(libzygiskd.so PRIVATE -mno-outline-atomics)
endif()
target_link_options(libzygiskd.so PRIVATE "-Wl,--build-id=sha1")
target_link_libraries(libzygiskd.so log dl)
