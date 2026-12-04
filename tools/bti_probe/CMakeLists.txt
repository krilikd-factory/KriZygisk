cmake_minimum_required(VERSION 3.22)
project(kz_bti_probe CXX C ASM)
set(CMAKE_CXX_STANDARD 20)
# The same pinned Dobby and the same options as the loader (loader/src/external/CMakeLists.txt).
option(DOBBY_BUILD_SHARED OFF)
option(DOBBY_GENERATE_SHARED OFF)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../loader/src/external/dobby dobby)
add_executable(kz_bti_probe probe.cpp)
# Only libc pages matter here: the probe itself (with Dobby) is not BTI-marked, so its
# replacements land on unguarded pages, as ZN module code usually does.
target_compile_options(kz_bti_probe PRIVATE -mbranch-protection=standard -O1)
target_link_libraries(kz_bti_probe PRIVATE dobby)
target_include_directories(kz_bti_probe PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../loader/src/external/dobby/include)
target_link_options(kz_bti_probe PRIVATE -static-libstdc++)
