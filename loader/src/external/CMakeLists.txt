project(external)

option(LSPLT_BUILD_SHARED OFF)
add_subdirectory(lsplt/lsplt/src/main/jni)
include(lsplt_restore.cmake)
set(kz_lsplt "${CMAKE_CURRENT_SOURCE_DIR}/lsplt/lsplt/src/main/jni")
kz_lsplt_restore("${kz_lsplt}/lsplt.cc" "${CMAKE_CURRENT_BINARY_DIR}/kz_lsplt.cc")
set_property(TARGET lsplt_static PROPERTY SOURCES "${CMAKE_CURRENT_BINARY_DIR}/kz_lsplt.cc" "${kz_lsplt}/elf_util.cc")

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
    # -g here, against the release -g0: LLVM writes frame info for every function of a module
    # that has any debug info, and LTO makes libzygisk one module. Without it -g0 dropped ~550
    # .eh_frame FDEs (bytehook, Dobby, libc++ instances, own code) and so tombstone backtraces
    # through libzygisk. The debug info itself never ships (--strip-all).
    # YukiPLT is exception-free and its source manifest adds -fno-exceptions to each of its
    # files, so no -fexceptions here; the unwind tables stay for backtraces.
    target_compile_options(yukiplt_static PRIVATE
        -funwind-tables -fasynchronous-unwind-tables -g
        -fvisibility=hidden -fvisibility-inlines-hidden
        -Wno-unused-parameter)
    target_link_libraries(yukiplt_static PRIVATE dl)
endif()

# Dobby has no riscv64 backend; inline hook is unavailable there.
if(NOT ANDROID_ABI STREQUAL "riscv64")
    option(DOBBY_BUILD_SHARED OFF)
    option(DOBBY_GENERATE_SHARED OFF)
    add_subdirectory(dobby)
    target_compile_definitions(dobby PRIVATE $<$<NOT:$<CONFIG:Debug>>:LOGGING_DISABLE>)
else()
    # rv64hook's trampoline is only a template: AllocSecondTrampoline (riscv64_support.cc) copies
    # it into memory it allocates and runs the copy, so where the template sits in libzygisk does
    # not matter. Its source aligns it to 64 KiB for the recipe that dumps it (od -j 65536), which
    # in libzygisk cost about 64 KiB of zeros inside .text and the 64 KiB segment alignment in
    # front of it. KriZygisk builds the same source (the submodule stays as it is) aligned to 16.
    set(RV64HOOK_BUILD_TRAMPOLINE OFF)
    add_subdirectory(rv64hook)
    set(kz_rv_dir "${CMAKE_CURRENT_SOURCE_DIR}/rv64hook/src/arch")
    file(READ "${kz_rv_dir}/riscv64/trampoline_riscv64.S" kz_tramp)
    string(REPLACE ".balign 64 * 1024" ".balign 16" kz_tramp16 "${kz_tramp}")
    string(REPLACE "\"../common/asm.h\"" "\"${kz_rv_dir}/common/asm.h\"" kz_tramp16 "${kz_tramp16}")
    string(FIND "${kz_tramp16}" "64 * 1024" kz_left)
    string(FIND "${kz_tramp16}" "${kz_rv_dir}/common/asm.h" kz_inc)
    if(kz_tramp16 STREQUAL kz_tramp OR NOT kz_left EQUAL -1 OR kz_inc EQUAL -1)
        message(FATAL_ERROR "rv64hook trampoline_riscv64.S changed; update loader/src/external/CMakeLists.txt")
    endif()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kz_trampoline_riscv64.S" CONTENT "${kz_tramp16}" @ONLY)
    target_sources(rv64hook-static PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/kz_trampoline_riscv64.S")
    target_compile_definitions(rv64hook-static PRIVATE RV64HOOK_BUILD_TRAMPOLINE)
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
