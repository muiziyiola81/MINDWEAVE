add_library(mindweave_foundation STATIC
    project_metadata.cpp
)
add_library(MINDWEAVE::foundation ALIAS mindweave_foundation)

target_include_directories(mindweave_foundation
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${MINDWEAVE_GENERATED_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_foundation
    PUBLIC
        MINDWEAVE::compiler_options
        MINDWEAVE::platform_config
)
