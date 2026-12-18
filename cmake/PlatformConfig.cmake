# Cross-platform build foundation for Windows and Linux

add_library(mindweave_platform_config INTERFACE)
add_library(MINDWEAVE::platform_config ALIAS mindweave_platform_config)

# Standardize binary and archive output directories across single- and multi-config generators
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

foreach(_cfg IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_BINARY_DIR}/bin")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_BINARY_DIR}/lib")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_BINARY_DIR}/lib")
endforeach()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    set(MINDWEAVE_TARGET_PLATFORM "Windows")
    target_compile_definitions(mindweave_platform_config INTERFACE
        MINDWEAVE_PLATFORM_WINDOWS=1
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
        _WIN32_WINNT=0x0A00
    )
elseif(UNIX AND NOT APPLE)
    set(MINDWEAVE_TARGET_PLATFORM "Linux")
    target_compile_definitions(mindweave_platform_config INTERFACE
        MINDWEAVE_PLATFORM_LINUX=1
    )
else()
    set(MINDWEAVE_TARGET_PLATFORM "${CMAKE_SYSTEM_NAME}")
    message(WARNING
        "MINDWEAVE: Initial target platforms are Windows and Linux. "
        "Detected '${CMAKE_SYSTEM_NAME}', which is not an initial supported target."
    )
endif()

message(STATUS "MINDWEAVE: Target platform = ${MINDWEAVE_TARGET_PLATFORM} (${CMAKE_SYSTEM_PROCESSOR})")
