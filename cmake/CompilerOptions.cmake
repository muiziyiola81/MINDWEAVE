# C++20 compiler configuration for MINDWEAVE targets

add_library(mindweave_compiler_options INTERFACE)
add_library(MINDWEAVE::compiler_options ALIAS mindweave_compiler_options)

target_compile_features(mindweave_compiler_options INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(mindweave_compiler_options INTERFACE
        /W4
        /permissive-
        /Zc:__cplusplus
        /Zc:preprocessor
        /utf-8
        /EHsc
        /MP
    )
    if(MINDWEAVE_WARNINGS_AS_ERRORS)
        target_compile_options(mindweave_compiler_options INTERFACE /WX)
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(mindweave_compiler_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
        -Wshadow
        -Wnon-virtual-dtor
        -Wold-style-cast
        -Woverloaded-virtual
    )
    if(MINDWEAVE_WARNINGS_AS_ERRORS)
        target_compile_options(mindweave_compiler_options INTERFACE -Werror)
    endif()
else()
    message(WARNING "MINDWEAVE: Unrecognized compiler '${CMAKE_CXX_COMPILER_ID}', using default C++20 flags only.")
endif()
