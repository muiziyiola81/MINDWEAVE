add_library(mindweave_treasury STATIC
    treasury_engine.cpp
)
add_library(MINDWEAVE::treasury ALIAS mindweave_treasury)

target_include_directories(mindweave_treasury
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_treasury
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
        MINDWEAVE::sentinel
)
