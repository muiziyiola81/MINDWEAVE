find_package(Threads REQUIRED)

add_library(mindweave_core STATIC
    audit.cpp
    configuration.cpp
    identity.cpp
    permissions.cpp
    service_bus.cpp
    service_registry.cpp
    universal_core.cpp
)
add_library(MINDWEAVE::core ALIAS mindweave_core)

target_include_directories(mindweave_core
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_core
    PUBLIC
        MINDWEAVE::foundation
        Threads::Threads
)
