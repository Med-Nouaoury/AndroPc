cmake_minimum_required(VERSION 3.22.1)
project(andropc CXX)

add_library(andropc SHARED vulkan_probe.cpp)
target_compile_features(andropc PRIVATE cxx_std_17)
# Vulkan structs are meant to be started with sType only; the rest is zeroed.
target_compile_options(andropc PRIVATE -Wall -Wextra -Werror -Wno-missing-field-initializers)
target_link_libraries(andropc PRIVATE vulkan)
