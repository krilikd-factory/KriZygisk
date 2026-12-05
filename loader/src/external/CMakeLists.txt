project(external)

option(LSPLT_BUILD_SHARED OFF)
add_subdirectory(lsplt/lsplt/src/main/jni)


if(NOT ANDROID_ABI STREQUAL "riscv64")
    # Pinned explicitly (NyaZygisk a4c3e23 does the same): newer bhook defaults to ShadowHook and a
    # shared library, and to -Os. KriZygisk links only the static library, without ShadowHook.
    set(BYTEHOOK_USE_SHADOWHOOK OFF CACHE BOOL "" FORCE)
    set(BYTEHOOK_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(BYTEHOOK_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    add_subdirectory(bhook)
    target_compile_options(bytehook_static PRIVATE -Oz)
    include(yukiplt/cmake/YukiPLTSources.cmake)
    add_library(yukiplt_static STATIC ${YUKIPLT_SOURCES})
    target_compile_definitions(yukiplt_static PUBLIC YUKIPLT_STATIC=1)
    target_include_directories(yukiplt_static
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/yukiplt/include"
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/yukiplt/src")
    target_compile_options(yukiplt_static PRIVATE
        -fexceptions -funwind-tables -fasynchronous-unwind-tables
        -fvisibility=hidden -fvisibility-inlines-hidden
        -Wno-unused-parameter)
    target_link_libraries(yukiplt_static PRIVATE dl)
endif()

# Dobby has no riscv64 backend; inline hook is unavailable there.
if(NOT ANDROID_ABI STREQUAL "riscv64")
    option(DOBBY_BUILD_SHARED OFF)
    option(DOBBY_GENERATE_SHARED OFF)
    add_subdirectory(dobby)
else()
    add_subdirectory(rv64hook)
endif()

add_subdirectory(lzma)

# Hygiene: the hook libraries log under their own tags (LSPlt, bytehook_tag, Dobby, ...), outside
# KriZygisk's logging.hpp. Some of it can run in an app process after specialization (a hook
# restore, a module's pltHookCommit, bytehook's lazy init with its always-on line), where logcat
# entries carry the app's uid. Their logcat calls go through kz_ext_log_* (injector/hygiene.cpp),
# which drop the line once kz_log_quiet is set; zygote and debug builds log as before.
foreach(kz_t lsplt_static bytehook_static yukiplt_static dobby rv64hook-static)
    if(TARGET ${kz_t})
        target_compile_definitions(${kz_t} PRIVATE
            __android_log_print=kz_ext_log_print
            __android_log_vprint=kz_ext_log_vprint
            __android_log_write=kz_ext_log_write)
    endif()
endforeach()
