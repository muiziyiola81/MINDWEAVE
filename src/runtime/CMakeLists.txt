add_library(mindweave_runtime STATIC
    app_registry.cpp
    environment_generator.cpp
    workflow_engine.cpp
)
add_library(MINDWEAVE::runtime ALIAS mindweave_runtime)

target_include_directories(mindweave_runtime
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_runtime
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
)
