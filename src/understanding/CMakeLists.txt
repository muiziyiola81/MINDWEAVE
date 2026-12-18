add_library(mindweave_understanding STATIC
    understanding_engine.cpp
)
add_library(MINDWEAVE::understanding ALIAS mindweave_understanding)

target_include_directories(mindweave_understanding
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_understanding
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
)
