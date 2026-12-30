cmake_minimum_required(VERSION 3.22.1)
project(ffth_driver_validator C)

add_executable(ffth_driver_selftest ffth_driver_selftest.c)
set_target_properties(ffth_driver_selftest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/driver-tools/${ANDROID_ABI}"
)
target_compile_options(ffth_driver_selftest PRIVATE
    -Wall -Wextra -Wpedantic -Werror
)
