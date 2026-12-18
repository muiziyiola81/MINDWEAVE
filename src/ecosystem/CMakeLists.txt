add_library(mindweave_ecosystem STATIC
    ecosystem_host.cpp
    enterprise_ops.cpp
)
add_library(MINDWEAVE::ecosystem ALIAS mindweave_ecosystem)

target_include_directories(mindweave_ecosystem
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_ecosystem
    PUBLIC
        MINDWEAVE::network
        MINDWEAVE::operations
        MINDWEAVE::persistence
        MINDWEAVE::runtime
        MINDWEAVE::sentinel
        MINDWEAVE::treasury
        MINDWEAVE::understanding
)
