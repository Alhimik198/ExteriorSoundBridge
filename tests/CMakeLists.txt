# Stands on its own: no game, no CommonLibSSE, no vcpkg. Built and run by tests.bat.
cmake_minimum_required(VERSION 3.23)
project(ExteriorSoundBridgeTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(curve curve.cpp)
target_include_directories(curve PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../include")

enable_testing()
add_test(NAME curve COMMAND curve)
