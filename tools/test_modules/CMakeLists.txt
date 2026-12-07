cmake_minimum_required(VERSION 3.22)
project(kz_test_modules CXX)
# No C++ runtime (ANDROID_STL=none in build.sh): the modules use none of it.
set(CMAKE_CXX_STANDARD 20)
# The public module APIs exactly as KriZygisk implements them.
set(API ${CMAKE_CURRENT_LIST_DIR}/../../loader/src/include)
foreach(m zygisk_test unload_test zn_test)
    add_library(${m} SHARED src/${m}.cpp)
    target_include_directories(${m} PRIVATE ${API})
    target_compile_options(${m} PRIVATE -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -fno-threadsafe-statics -fvisibility=hidden)
    target_link_libraries(${m} PRIVATE log)
    target_link_options(${m} PRIVATE -Wl,--no-undefined)
endforeach()
