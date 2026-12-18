add_library(mindweave_org_model STATIC
    in_memory_store.cpp
    integration.cpp
    model_service.cpp
    validation.cpp
)
add_library(MINDWEAVE::org_model ALIAS mindweave_org_model)

target_include_directories(mindweave_org_model
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_org_model
    PUBLIC
        MINDWEAVE::core
)
