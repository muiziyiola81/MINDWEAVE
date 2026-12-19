#!/usr/bin/env bash
set -euo pipefail

# Cross-environment verification script for MINDWEAVE.
# Uses CMake + CTest when available, otherwise falls back to direct strict g++ C++20 builds.

if command -v cmake >/dev/null 2>&1 && command -v ctest >/dev/null 2>&1; then
    echo "MINDWEAVE: Using CMake + CTest"
    cmake -S . -B build/verify -DMINDWEAVE_WARNINGS_AS_ERRORS=ON -DMINDWEAVE_BUILD_TESTS=ON
    cmake --build build/verify
    ctest --test-dir build/verify --output-on-failure
    ./build/verify/bin/mindweave-core-host
    exit 0
fi

echo "MINDWEAVE: CMake/CTest not found - running strict C++20 g++ fallback verification"
OUT_DIR="$(mktemp -d)"
trap 'rm -rf "${OUT_DIR}"' EXIT

CXX_FLAGS=(
    -std=c++20
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
    -Wshadow -Wnon-virtual-dtor -Wold-style-cast -Woverloaded-virtual
    -Werror
    -pthread
    -DMINDWEAVE_PLATFORM_LINUX=1
    -Iinclude
)

g++ "${CXX_FLAGS[@]}" -c src/foundation/project_metadata.cpp -o "${OUT_DIR}/project_metadata.o"
for src in audit configuration identity permissions service_bus service_registry universal_core; do
    g++ "${CXX_FLAGS[@]}" -c "src/core/${src}.cpp" -o "${OUT_DIR}/${src}.o"
done

CORE_OBJS=(
    "${OUT_DIR}/project_metadata.o"
    "${OUT_DIR}/audit.o"
    "${OUT_DIR}/configuration.o"
    "${OUT_DIR}/identity.o"
    "${OUT_DIR}/permissions.o"
    "${OUT_DIR}/service_bus.o"
    "${OUT_DIR}/service_registry.o"
    "${OUT_DIR}/universal_core.o"
)

for src in in_memory_store integration model_service validation; do
    g++ "${CXX_FLAGS[@]}" -c "src/org_model/${src}.cpp" -o "${OUT_DIR}/org_${src}.o"
done

ORG_MODEL_OBJS=(
    "${CORE_OBJS[@]}"
    "${OUT_DIR}/org_in_memory_store.o"
    "${OUT_DIR}/org_integration.o"
    "${OUT_DIR}/org_model_service.o"
    "${OUT_DIR}/org_validation.o"
)

g++ "${CXX_FLAGS[@]}" -c src/sentinel/crypto.cpp -o "${OUT_DIR}/sentinel_crypto.o"
g++ "${CXX_FLAGS[@]}" -c src/sentinel/security_primitives.cpp -o "${OUT_DIR}/sentinel_security_primitives.o"
g++ "${CXX_FLAGS[@]}" -c src/sentinel/sentinel_service.cpp -o "${OUT_DIR}/sentinel_service.o"
g++ "${CXX_FLAGS[@]}" -c src/persistence/file_model_store.cpp -o "${OUT_DIR}/persistence_file_model_store.o"
g++ "${CXX_FLAGS[@]}" -c src/persistence/database.cpp -o "${OUT_DIR}/persistence_database.o"
g++ "${CXX_FLAGS[@]}" -c src/understanding/discovery_engine.cpp -o "${OUT_DIR}/discovery_engine.o"
g++ "${CXX_FLAGS[@]}" -c src/understanding/understanding_engine.cpp -o "${OUT_DIR}/understanding_engine.o"
g++ "${CXX_FLAGS[@]}" -c src/runtime/environment_generator.cpp -o "${OUT_DIR}/runtime_env_gen.o"
g++ "${CXX_FLAGS[@]}" -c src/runtime/app_registry.cpp -o "${OUT_DIR}/runtime_app_reg.o"
g++ "${CXX_FLAGS[@]}" -c src/runtime/workflow_engine.cpp -o "${OUT_DIR}/runtime_workflow.o"
g++ "${CXX_FLAGS[@]}" -c src/treasury/treasury_engine.cpp -o "${OUT_DIR}/treasury_engine.o"
g++ "${CXX_FLAGS[@]}" -c src/operations/coordination_service.cpp -o "${OUT_DIR}/ops_coord.o"
g++ "${CXX_FLAGS[@]}" -c src/operations/communication_service.cpp -o "${OUT_DIR}/ops_comms.o"
g++ "${CXX_FLAGS[@]}" -c src/operations/document_store.cpp -o "${OUT_DIR}/ops_docs.o"
g++ "${CXX_FLAGS[@]}" -c src/operations/analytics_engine.cpp -o "${OUT_DIR}/ops_analytics.o"
g++ "${CXX_FLAGS[@]}" -c src/network/secure_transport.cpp -o "${OUT_DIR}/network_secure_transport.o"
g++ "${CXX_FLAGS[@]}" -c src/ecosystem/enterprise_ops.cpp -o "${OUT_DIR}/enterprise_ops.o"
g++ "${CXX_FLAGS[@]}" -c src/ecosystem/ecosystem_host.cpp -o "${OUT_DIR}/ecosystem_host.o"

ECOSYSTEM_OBJS=(
    "${ORG_MODEL_OBJS[@]}"
    "${OUT_DIR}/sentinel_crypto.o"
    "${OUT_DIR}/sentinel_security_primitives.o"
    "${OUT_DIR}/sentinel_service.o"
    "${OUT_DIR}/persistence_file_model_store.o"
    "${OUT_DIR}/persistence_database.o"
    "${OUT_DIR}/discovery_engine.o"
    "${OUT_DIR}/understanding_engine.o"
    "${OUT_DIR}/runtime_env_gen.o"
    "${OUT_DIR}/runtime_app_reg.o"
    "${OUT_DIR}/runtime_workflow.o"
    "${OUT_DIR}/treasury_engine.o"
    "${OUT_DIR}/ops_coord.o"
    "${OUT_DIR}/ops_comms.o"
    "${OUT_DIR}/ops_docs.o"
    "${OUT_DIR}/ops_analytics.o"
    "${OUT_DIR}/network_secure_transport.o"
    "${OUT_DIR}/enterprise_ops.o"
    "${OUT_DIR}/ecosystem_host.o"
)

g++ "${CXX_FLAGS[@]}" -Itests tests/foundation/project_metadata_test.cpp "${OUT_DIR}/project_metadata.o" -o "${OUT_DIR}/mindweave_foundation_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/core/universal_core_test.cpp "${CORE_OBJS[@]}" -o "${OUT_DIR}/mindweave_core_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/core/service_bus_test.cpp "${CORE_OBJS[@]}" -o "${OUT_DIR}/mindweave_service_bus_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/org_model/org_model_test.cpp "${ORG_MODEL_OBJS[@]}" -o "${OUT_DIR}/mindweave_org_model_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/ecosystem/ecosystem_e2e_test.cpp "${ECOSYSTEM_OBJS[@]}" -o "${OUT_DIR}/mindweave_ecosystem_e2e_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/ecosystem/ecosystem_validation_test.cpp "${ECOSYSTEM_OBJS[@]}" -o "${OUT_DIR}/mindweave_ecosystem_validation_tests"
g++ "${CXX_FLAGS[@]}" -Itests tests/ecosystem/adaptive_discovery_test.cpp "${ECOSYSTEM_OBJS[@]}" -o "${OUT_DIR}/mindweave_adaptive_discovery_tests"
g++ "${CXX_FLAGS[@]}" src/app/main.cpp "${ECOSYSTEM_OBJS[@]}" -o "${OUT_DIR}/mindweave-core-host"

echo "=== mindweave_foundation_tests ==="
"${OUT_DIR}/mindweave_foundation_tests"
echo "=== mindweave_core_tests ==="
"${OUT_DIR}/mindweave_core_tests"
echo "=== mindweave_service_bus_tests ==="
"${OUT_DIR}/mindweave_service_bus_tests"
echo "=== mindweave_org_model_tests ==="
"${OUT_DIR}/mindweave_org_model_tests"
echo "=== mindweave_ecosystem_e2e_tests ==="
"${OUT_DIR}/mindweave_ecosystem_e2e_tests"
echo "=== mindweave_ecosystem_validation_tests ==="
"${OUT_DIR}/mindweave_ecosystem_validation_tests"
echo "=== mindweave_adaptive_discovery_tests ==="
"${OUT_DIR}/mindweave_adaptive_discovery_tests"
echo "=== mindweave-core-host ==="
"${OUT_DIR}/mindweave-core-host" --data-dir "${OUT_DIR}/host_data"
