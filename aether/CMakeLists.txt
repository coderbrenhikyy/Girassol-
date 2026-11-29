cmake_minimum_required(VERSION 3.20)
project(AetherWorld VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Threads REQUIRED)

add_library(aether_core STATIC
    src/phenomena.cpp
    src/active_inference.cpp
    src/world.cpp
)

target_include_directories(aether_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

if(MSVC)
    target_compile_options(aether_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(aether_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(aether_sim src/main.cpp)
target_link_libraries(aether_sim PRIVATE aether_core Threads::Threads)
if(NOT MSVC)
    target_compile_options(aether_sim PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_executable(aether_tests tests/test_suite.cpp)
target_link_libraries(aether_tests PRIVATE aether_core Threads::Threads)
if(NOT MSVC)
    target_compile_options(aether_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME AetherCoreVerification COMMAND aether_tests)
