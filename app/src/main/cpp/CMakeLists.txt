cmake_minimum_required(VERSION 3.22.1)
project(ps2droid_jni LANGUAGES CXX)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../core ${CMAKE_CURRENT_BINARY_DIR}/ps2core)

add_library(ps2droid SHARED
    jni_bridge.cpp
    cpu_affinity.cpp
    audio_aaudio.cpp
)

target_compile_features(ps2droid PRIVATE cxx_std_20)
target_compile_options(ps2droid PRIVATE -O3 -fno-math-errno)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(ps2droid PRIVATE -march=armv8-a)
endif()

target_link_libraries(ps2droid PRIVATE
    ps2core
    android
    aaudio
    log
)
