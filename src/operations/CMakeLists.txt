add_library(mindweave_operations STATIC
    analytics_engine.cpp
    communication_service.cpp
    coordination_service.cpp
    document_store.cpp
)
add_library(MINDWEAVE::operations ALIAS mindweave_operations)

target_include_directories(mindweave_operations
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_operations
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
        MINDWEAVE::runtime
        MINDWEAVE::sentinel
        MINDWEAVE::treasury
)
