cmake_minimum_required(VERSION 3.22.1)
project(andropc CXX)

set(CMAKE_CXX_STANDARD 17)
# Vulkan structs are meant to be started with sType only; the rest is zeroed.
add_compile_options(-Wall -Wextra -Werror -Wno-missing-field-initializers)

# Every picture that the player sees goes through it, also in the debug builds that are played.
add_library(andropc SHARED vulkan_probe.cpp screen.cpp sharp_scaler.cpp between.cpp)
target_compile_options(andropc PRIVATE -O2)
target_link_libraries(andropc PRIVATE vulkan android nativewindow log EGL GLESv3)

# Loaded by Wine, not by the app. It runs with every picture of a game, so it is always optimized.
add_library(windowsvulkan SHARED windows_vulkan.cpp windows_side.cpp windows_screen.cpp windows_opengl.cpp)
target_compile_options(windowsvulkan PRIVATE -O2 -fvisibility=hidden)
target_link_libraries(windowsvulkan PRIVATE dl -Wl,--exclude-libs,ALL)

# Also loaded by Wine, which asks for the name libpulse.so and for functions of the version PULSE_0.
add_library(windowsaudio SHARED windows_audio.cpp)
target_compile_options(windowsaudio PRIVATE -O2 -fvisibility=hidden)
set_target_properties(windowsaudio PROPERTIES NO_SONAME ON LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/windows_audio.map)
target_link_libraries(windowsaudio PRIVATE dl -Wl,-soname,libpulse.so -Wl,--exclude-libs,ALL
    -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/windows_audio.map)
