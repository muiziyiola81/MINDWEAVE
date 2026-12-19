add_executable(mindweave_foundation_tests
    foundation/project_metadata_test.cpp
)

target_include_directories(mindweave_foundation_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_foundation_tests
    PRIVATE
        MINDWEAVE::foundation
)

add_test(
    NAME mindweave.foundation.metadata
    COMMAND mindweave_foundation_tests
)

add_executable(mindweave_core_tests
    core/universal_core_test.cpp
)

target_include_directories(mindweave_core_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_core_tests
    PRIVATE
        MINDWEAVE::core
)

add_test(
    NAME mindweave.core.universal_core
    COMMAND mindweave_core_tests
)

add_executable(mindweave_service_bus_tests
    core/service_bus_test.cpp
)

target_include_directories(mindweave_service_bus_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_service_bus_tests
    PRIVATE
        MINDWEAVE::core
)

add_test(
    NAME mindweave.core.service_bus
    COMMAND mindweave_service_bus_tests
)

add_executable(mindweave_org_model_tests
    org_model/org_model_test.cpp
)

target_include_directories(mindweave_org_model_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_org_model_tests
    PRIVATE
        MINDWEAVE::org_model
)

add_test(
    NAME mindweave.org_model.universal_model
    COMMAND mindweave_org_model_tests
)

add_executable(mindweave_ecosystem_e2e_tests
    ecosystem/ecosystem_e2e_test.cpp
)

target_include_directories(mindweave_ecosystem_e2e_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_ecosystem_e2e_tests
    PRIVATE
        MINDWEAVE::operations
        MINDWEAVE::persistence
        MINDWEAVE::runtime
        MINDWEAVE::sentinel
        MINDWEAVE::treasury
        MINDWEAVE::understanding
)

add_test(
    NAME mindweave.ecosystem.end_to_end
    COMMAND mindweave_ecosystem_e2e_tests
)

add_executable(mindweave_ecosystem_validation_tests
    ecosystem/ecosystem_validation_test.cpp
)

target_include_directories(mindweave_ecosystem_validation_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_ecosystem_validation_tests
    PRIVATE
        MINDWEAVE::ecosystem
        MINDWEAVE::network
)

add_test(
    NAME mindweave.ecosystem.validation
    COMMAND mindweave_ecosystem_validation_tests
)

add_executable(mindweave_enterprise_integration_tests
    ecosystem/enterprise_integration_test.cpp
)

target_include_directories(mindweave_enterprise_integration_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_enterprise_integration_tests
    PRIVATE
        MINDWEAVE::ecosystem
        MINDWEAVE::network
        MINDWEAVE::persistence
        MINDWEAVE::sentinel
)

add_test(
    NAME mindweave.ecosystem.enterprise_integration
    COMMAND mindweave_enterprise_integration_tests
)

add_executable(mindweave_adaptive_discovery_tests
    ecosystem/adaptive_discovery_test.cpp
)

target_include_directories(mindweave_adaptive_discovery_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(mindweave_adaptive_discovery_tests
    PRIVATE
        MINDWEAVE::ecosystem
        MINDWEAVE::understanding
)

add_test(
    NAME mindweave.understanding.adaptive_discovery
    COMMAND mindweave_adaptive_discovery_tests
)
