# Generates C++20 build metadata header from CMake project properties

set(MINDWEAVE_GENERATED_INCLUDE_DIR "${CMAKE_BINARY_DIR}/generated/include")
file(MAKE_DIRECTORY "${MINDWEAVE_GENERATED_INCLUDE_DIR}/mindweave/foundation")

if(NOT CMAKE_BUILD_TYPE)
    set(MINDWEAVE_BUILD_TYPE_VALUE "MultiConfig")
else()
    set(MINDWEAVE_BUILD_TYPE_VALUE "${CMAKE_BUILD_TYPE}")
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/templates/build_config.hpp.in"
    "${MINDWEAVE_GENERATED_INCLUDE_DIR}/mindweave/foundation/build_config.hpp"
    @ONLY
)
