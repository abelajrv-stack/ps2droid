cmake_minimum_required(VERSION 3.22.1)
project(ps2core LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(ps2core STATIC
    src/bus.cpp
    src/dmac.cpp
    src/ee.cpp
    src/ee_disasm.cpp
    src/elf_loader.cpp
    src/gif.cpp
    src/gs.cpp
    src/vu.cpp
    src/vif.cpp
    src/spu2.cpp
    src/iop.cpp
    src/iso_reader.cpp
    src/demo_homebrew.cpp
    src/ps2_system.cpp
)

target_include_directories(ps2core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(ps2core PUBLIC Threads::Threads)
target_compile_features(ps2core PUBLIC cxx_std_20)

# Enable aggressive optimization even in Debug APKs for real-time 60 FPS on Helio G81+
target_compile_options(ps2core PRIVATE
    -O3
    -fno-math-errno
    -Wall
    -Wextra
)

# ARMv8-A + NEON (100% compatible across Helio G81+, Dimensity 7000+, Exynos 1300+, Snapdragon 6+)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(ps2core PRIVATE -march=armv8-a)
endif()

if(PS2CORE_BUILD_TESTS)
    enable_testing()
    add_executable(test_ps2_core tests/test_ps2_core.cpp)
    target_link_libraries(test_ps2_core PRIVATE ps2core)
    add_test(NAME ps2_core_suite COMMAND test_ps2_core)
endif()
