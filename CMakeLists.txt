cmake_minimum_required(VERSION 3.21)

project(MINDWEAVE
    VERSION 0.2.0
    DESCRIPTION "Universal intelligent organisational computing ecosystem"
    LANGUAGES CXX
)

# Prevent accidental in-source builds that clutter the Git repository
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "In-source builds are not supported for MINDWEAVE. "
        "Please configure out-of-source, e.g.: cmake -S . -B build"
    )
endif()

# Enforce strict C++20 without compiler-specific extensions across all targets
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Build options
option(MINDWEAVE_BUILD_TESTS "Build MINDWEAVE unit and foundation test targets" ON)
option(MINDWEAVE_BUILD_APP "Build the headless MINDWEAVE Universal Core host executable" ON)
option(MINDWEAVE_BUILD_DESKTOP "Build the Qt 6 QML desktop shell when Qt 6 is available" ON)
option(MINDWEAVE_REQUIRE_QT "Fail configuration if Qt 6 is required but not found" OFF)
option(MINDWEAVE_WARNINGS_AS_ERRORS "Treat C++ compiler warnings as errors" OFF)

include(CompilerOptions)
include(PlatformConfig)
include(ProjectMetadata)

# Core C++20 foundation library (metadata, platform abstraction, build info)
add_subdirectory(src/foundation)

# MINDWEAVE Universal Core (identity, permissions, configuration, service coordination, bus, audit)
add_subdirectory(src/core)

# MINDWEAVE Universal Organisational Model (data-driven organisational representation and validation)
add_subdirectory(src/org_model)

# MINDWEAVE Sentinel (FIPS SHA-256, HMAC, envelope crypto, threat scanning, lockdown, backups)
add_subdirectory(src/sentinel)

# MINDWEAVE Durable Persistence (atomic checksummed local disk store alongside future SQLite/PostgreSQL)
add_subdirectory(src/persistence)

# MINDWEAVE Organisation Understanding Engine (deterministic proposal analysis & clarification)
add_subdirectory(src/understanding)

# MINDWEAVE Runtime (dynamic environment generation, safe declarative apps, workflow engine)
add_subdirectory(src/runtime)

# MINDWEAVE Treasury (double-entry ledger, human payment auth, dual control, authority transfer)
add_subdirectory(src/treasury)

# MINDWEAVE Operations (multi-branch sync, comms, documents & records, BI analytics)
add_subdirectory(src/operations)

# MINDWEAVE Secure Networking & Multi-Branch Authenticated Transport
add_subdirectory(src/network)

# MINDWEAVE Integrated Ecosystem Host (unified ServiceCoordinator + ServiceBus orchestration)
add_subdirectory(src/ecosystem)

# Headless Universal Core & Ecosystem host executable (runs without Qt 6)
if(MINDWEAVE_BUILD_APP)
    add_subdirectory(src/app)
endif()

# Optional/gated Qt 6 + QML desktop Managed Environment shell
if(MINDWEAVE_BUILD_DESKTOP)
    if(MINDWEAVE_REQUIRE_QT)
        find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Qml Quick)
    else()
        find_package(Qt6 6.2 QUIET COMPONENTS Core Gui Qml Quick)
    endif()

    if(Qt6_FOUND)
        message(STATUS "MINDWEAVE: Qt ${Qt6_VERSION} found - enabling desktop shell target")
        add_subdirectory(src/desktop)
    else()
        message(STATUS "MINDWEAVE: Qt 6 not found - skipping desktop shell target (set MINDWEAVE_REQUIRE_QT=ON to enforce)")
    endif()
endif()

# Testing infrastructure via CTest
if(MINDWEAVE_BUILD_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
endif()

# Installation and CPack packaging rules
if(MINDWEAVE_BUILD_APP)
    install(TARGETS mindweave_core_host
        RUNTIME DESTINATION bin
    )
endif()
if(UNIX AND NOT APPLE)
    install(FILES packaging/linux/mindweave.service
        DESTINATION lib/systemd/system
    )
    install(FILES packaging/linux/mindweave.desktop
        DESTINATION share/applications
    )
    install(PROGRAMS packaging/linux/upgrade.sh packaging/linux/uninstall.sh
        DESTINATION share/mindweave/scripts
    )
elseif(WIN32)
    install(FILES packaging/windows/mindweave.conf
        DESTINATION etc/mindweave
    )
endif()

set(CPACK_PACKAGE_NAME "MINDWEAVE")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_CONTACT "mindweave-engineering@localhost")
if(WIN32)
    set(CPACK_GENERATOR "ZIP;NSIS")
else()
    set(CPACK_GENERATOR "TGZ;DEB")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "MINDWEAVE Engineering")
endif()
include(CPack)
