cmake_minimum_required(VERSION 3.22.1)
project(andropc CXX)

set(CMAKE_CXX_STANDARD 17)
# Vulkan structs are meant to be started with sType only; the rest is zeroed.
add_compile_options(-Wall -Wextra -Werror -Wno-missing-field-initializers)

add_library(andropc SHARED vulkan_probe.cpp screen.cpp)
target_link_libraries(andropc PRIVATE vulkan android nativewindow log)

# Loaded by Wine, not by the app. It runs with every picture of a game, so it is always optimized.
add_library(windowsvulkan SHARED windows_vulkan.cpp)
target_compile_options(windowsvulkan PRIVATE -O2 -fvisibility=hidden)
target_link_libraries(windowsvulkan PRIVATE dl -Wl,--exclude-libs,ALL)
