cmake_minimum_required(VERSION 3.22.1)
project("loader")

set(CMAKE_CXX_STANDARD 23)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_definitions(-DZKSU_VERSION=\"${ZKSU_VERSION}\")

add_subdirectory(external)

aux_source_directory(common COMMON_SRC_LIST)
add_library(common STATIC ${COMMON_SRC_LIST})
target_include_directories(common PRIVATE include external/lzma)
target_link_libraries(common log lzma)

# From-scratch module loader (keeps Zygisk/ZN modules out of the dynamic
# linker's solist; see linker/linker.hpp).
aux_source_directory(linker LINKER_SRC_LIST)
add_library(modlinker STATIC ${LINKER_SRC_LIST})
target_include_directories(modlinker PRIVATE include linker)
target_link_libraries(modlinker log)

aux_source_directory(injector INJECTOR_SRC_LIST)
# The module-callback boundary is the only code of libzygisk that catches C++ exceptions. Not on
# riscv64: there nothing else links the C++ exception runtime, which would cost about 18 KB.
if(NOT ANDROID_ABI STREQUAL "riscv64")
    set_source_files_properties(injector/module_boundary.cpp PROPERTIES COMPILE_OPTIONS "-fexceptions;-funwind-tables")
endif()
add_library(zygisk SHARED ${INJECTOR_SRC_LIST})
target_compile_options(zygisk PRIVATE -Wno-invalid-offsetof -Wno-unused-private-field)
target_include_directories(zygisk PRIVATE include external/lzma linker)
target_link_libraries(zygisk log common modlinker lsplt_static lzma)
# hygiene.cpp: freed heap of libzygisk is wiped before it goes back to the allocator.
target_link_options(zygisk PRIVATE "-Wl,--wrap=free" "-Wl,--wrap=realloc")
# No machine outliner in the LTO code generation of the two loader binaries: every outlined
# fragment carries its own unwind-table entry (FDE), which costs more than the outlining saves.
target_link_options(zygisk PRIVATE "-Wl,-mllvm,-enable-machine-outliner=never")
if(NOT ANDROID_ABI STREQUAL "riscv64")
    target_include_directories(zygisk PRIVATE external/dobby/include external/bhook/bytehook/src/main/cpp/include)
    target_link_libraries(zygisk dobby bytehook_static yukiplt_static)
    # quiesce.cpp holds other threads while Dobby writes a hook into live code.
    target_link_options(zygisk PRIVATE "-Wl,--wrap=DobbyCodePatch")
else()
    target_include_directories(zygisk PRIVATE external/rv64hook/compat)
    target_link_libraries(zygisk rv64hook-static)
endif()

aux_source_directory(ptracer PTRACER_SRC_LIST)
add_executable(libzygisk_ptrace.so ${PTRACER_SRC_LIST})
target_include_directories(libzygisk_ptrace.so PRIVATE include)
# No libzygisk in the monitor's process, so its logs need no app-process gate (logging.hpp).
target_compile_definitions(libzygisk_ptrace.so PRIVATE KZ_LOG_ALWAYS)
# The ptracer uses no C++ exceptions, so it links no C++ exception runtime and no unwinder
# (ptracer/new_delete.cpp, int_to_string in ptracer/utils.cpp). It is single-threaded (it never
# creates a thread), so its two function-local statics need no __cxa_guard_*, whose exception
# tables would link both back in. Unwind tables stay for every function, so a tombstone of the
# monitor still unwinds through it (before, only some of its functions had them).
target_compile_options(libzygisk_ptrace.so PRIVATE -fno-threadsafe-statics -funwind-tables -fasynchronous-unwind-tables)
target_link_options(libzygisk_ptrace.so PRIVATE "-Wl,-mllvm,-enable-machine-outliner=never")
target_link_libraries(libzygisk_ptrace.so log common)

# The resident init lifecycle bridge (init_agent=1, off by default; upstream NyaZygisk): GOT/PLT
# hooks on init's exec* calls that tell the monitor about Zygote and ZN service execs before they
# happen, so init itself is never ptraced. Syscall-only and allocation-free (it runs in init and in
# init's children before execve): no C++ runtime, and no LTO across the hook boundary.
add_library(sys_bridge SHARED init_bridge/agent.cpp init_bridge/helper.cpp init_bridge/plt_hook.cpp)
target_include_directories(sys_bridge PRIVATE include)
target_compile_options(sys_bridge PRIVATE -fno-lto -fvisibility=hidden -fvisibility-inlines-hidden -fno-exceptions -fno-rtti)
target_link_options(sys_bridge PRIVATE -fno-lto -nostdlib++ "-Wl,--as-needed" "-Wl,--hash-style=both")
if(ANDROID_ABI STREQUAL "arm64-v8a")
    target_compile_options(sys_bridge PRIVATE -mbranch-protection=standard)
endif()

add_subdirectory(daemon)

# Release: no compiler/linker banner (.comment, not loaded, 204 bytes per file), as zygiskd's
# strip already does; on riscv64 also no .riscv.attributes (the ISA string for linkers, not
# loaded: about 250 bytes per file), on armeabi-v7a no .ARM.attributes (the same, about 100
# bytes). The build id and every allocated section stay as linked.
if(CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo" AND CMAKE_OBJCOPY)
    foreach(kz_t zygisk libzygisk_ptrace.so sys_bridge)
        add_custom_command(TARGET ${kz_t} POST_BUILD
            COMMAND "${CMAKE_OBJCOPY}" --remove-section=.comment --remove-section=.riscv.attributes --remove-section=.ARM.attributes "$<TARGET_FILE:${kz_t}>")
    endforeach()
endif()
