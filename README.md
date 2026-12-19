# MINDWEAVE

**Version:** `0.2.0`  
**Primary Language:** C++20  
**Build System:** CMake (3.21+) / Ninja / CTest / CPack  
**Initial Target Platforms:** Linux (verified on GCC 12.3.0 & Clang 14.0.6) and Windows (MSVC presets provided; not yet executed in this environment)  
**Desktop Framework:** Qt 6 and QML (verified with Qt 6.4.2)  

MINDWEAVE is a universal intelligent organisational computing ecosystem.  
This repository contains the **C++20 / CMake / Qt 6 platform (`0.2.0`)**: **Foundation** (`mindweave_foundation`), **Universal Core** (`mindweave_core`), **Universal Organisational Model** (`mindweave_org_model`), **MINDWEAVE Sentinel** (`mindweave_sentinel`: OpenSSL 3 AES-256-GCM w/ AAD, PBKDF2-HMAC-SHA256, `RAND_bytes`, `OPENSSL_cleanse` key zeroization, `KeyManager`, `NonceReplayGuard`, expiring tokens, lockdown, encrypted backups), **Durable Persistence** (`mindweave_persistence`: atomic SHA-256 disk store + native **SQLite 3.40.1** w/ online backup & **PostgreSQL 15.20 (`libpq`)** drivers, `V1`–`V4` migrations, and tenant-isolated SQL repositories), **Secure Networking** (`mindweave_network`: OpenSSL 3 TLS 1.2/1.3 mTLS socket transport, `MWNET1$` framing, `AuthenticatedBranchRouter`), **Organisation Understanding Engine** (`mindweave_understanding`), **Runtime** (`mindweave_runtime`: dynamic environment generator, declarative apps, conditional DAG workflows), **MINDWEAVE Treasury** (`mindweave_treasury`: minor-unit double-entry ledger, statements, reconciliation, human step-up auth, dual control, authority transfer), **Operations** (`mindweave_operations`: multi-branch offline sync, conflict resolution, comms, versioned documents, executive BI analytics), **Integrated Ecosystem Host & Enterprise Readiness** (`mindweave_ecosystem`: `EcosystemHost` + Phase 24 `EnterpriseManager`), a headless host (`mindweave-core-host`), a Managed Environment **Qt 6 QML** desktop shell (`src/desktop/`), Linux/Windows packaging artifacts (`packaging/` including `upgrade.sh` & `uninstall.sh`), and **36 passing C++20 tests across 7 CTest suites** (verified under both GCC 12.3.0 and Clang 14.0.6 with `-Werror`, including live PostgreSQL 15.20, SQLite 3.40.1, OpenSSL 3 mTLS, and Qt 6.4.2 offscreen smoke check). See [`docs/ROADMAP_STATUS.md`](docs/ROADMAP_STATUS.md) for the honest 24-phase status matrix.

## Repository Layout

```text
.gitattributes                   Cross-platform LF/CRLF rules for Windows & Linux
CMakeLists.txt                   Root CMake build & CPack configuration (VERSION 0.2.0)
CMakePresets.json                Cross-platform Windows/Linux build & test presets
scripts/build_and_test.sh        CMake/CTest runner with strict g++ C++20 fallback
cmake/
  CompilerOptions.cmake          Strict C++20 compiler flags (MSVC, GCC, Clang)
  PlatformConfig.cmake           Windows and Linux platform definitions & output dirs
  ProjectMetadata.cmake          Generates build_config.hpp from CMake metadata
  templates/build_config.hpp.in  Template for generated build metadata
include/mindweave/foundation/
  platform.hpp                   Compile-time platform, compiler, architecture helpers
  project_metadata.hpp           SemanticVersion and MINDWEAVE project metadata API
include/mindweave/core/
  audit.hpp                      IAuditSink & thread-safe integrity-chained AuditLog
  configuration.hpp              IConfigurationStore & scoped ConfigurationStore
  identity.hpp                   IIdentityStore & thread-safe IdentityRegistry
  permissions.hpp                IRoleStore & hardened AccessController
  result.hpp                     [[nodiscard]] Result<T> and ErrorCode
  service_bus.hpp                Thread-safe internal ServiceBus (req/res, bounded events, DLQ)
  service_registry.hpp           Hardened ServiceCoordinator (cycles, AI check, cascades)
  storage.hpp                    Aggregate storage interfaces & IUnitOfWork contract
  types.hpp                      StrongId types, RecordMetadata, key validation helpers
  universal_core.hpp             Non-copyable audited UniversalCore facade (const views only)
include/mindweave/org_model/
  entities.hpp                     14 organisational model entity structs & aggregate
  integration.hpp                  Readiness summary, ModelProposal & 8 consumer interfaces
  model_service.hpp                Authorized, audited OrganisationalModelService
  storage.hpp                      IOrganisationalModelStore, InMemory store & JSON export
  types.hpp                        Strong IDs, AttributeMap, 6-state CapabilityStatus
  validation.hpp                   Deterministic ValidationReport & validator API
src/foundation/
  CMakeLists.txt                 mindweave_foundation static library target
  project_metadata.cpp           Foundation metadata implementation
src/core/
  CMakeLists.txt                 mindweave_core static library target (links Threads)
  *.cpp                          Universal Core & ServiceBus implementations
src/org_model/
  CMakeLists.txt                 mindweave_org_model static library target (links core)
  *.cpp                          Validator, versioned store, readiness & model service
src/sentinel/                    OpenSSL 3 AES-256-GCM/PBKDF2/zeroization, SHA-256/HMAC, KeyManager, tokens, SentinelService
src/persistence/                 FileOrganisationalModelStore, native sqlite_store, postgres_store (libpq), sql_repositories
src/network/                     TLS policy validator, authenticated framing, OpenSSL mTLS tls_transport, AuthenticatedBranchRouter
src/understanding/               AdaptiveDiscoveryEngine (onboarding, gap evaluators, conditional clarifications, completeness) + legacy OrganisationUnderstandingEngine
src/runtime/                     EnvironmentGenerator, AppRegistry (execution), conditional WorkflowEngine
src/treasury/                    TreasuryEngine (double-entry, statements, reconciliation, transfers)
src/operations/                  Coordination (conflict resolution), Comms, Documents, AnalyticsEngine
src/ecosystem/                   Unified EcosystemHost facade (incl. discovery()) & Phase 24 EnterpriseManager (enterprise_ops)
src/app/
  CMakeLists.txt                 mindweave_core_host headless executable target
  main.cpp                       Headless EcosystemHost startup (--data-dir, --version)
src/desktop/
  CMakeLists.txt                 Qt 6 + QML desktop shell target (NO_CACHEGEN, links MINDWEAVE::ecosystem)
  main.cpp                       Interactive EcosystemBridge QObject (--smoke-test supported)
  qml/Main.qml                   Managed Environment Mode 9-view QML shell
packaging/
  linux/mindweave.service        systemd unit for mindweave-core-host
  linux/mindweave.desktop        XDG desktop entry for mindweave
  linux/upgrade.sh               Linux upgrade script (installed to share/mindweave/scripts/)
  linux/uninstall.sh             Linux safe-uninstall script (installed to share/mindweave/scripts/)
  windows/mindweave.conf         Default cross-platform host configuration template
tests/
  CMakeLists.txt                 CTest registration and 8 test targets
  test_runner.hpp                Zero-dependency C++20 unit test harness
  foundation/                    Foundation unit tests (3)
  core/                          Universal Core & ServiceBus unit tests (8 + 2)
  org_model/                     Organisational Model tests incl. 5 demo orgs (9)
  ecosystem/                     E2E (4), validation/perf (5), enterprise integration (5), & adaptive discovery (16)
docs/
  ARCHITECTURE_DECISIONS.md      Recorded engineering decisions (ADRs 1–34)
  ROADMAP_STATUS.md              Honest 24-phase status & verification record
```

> **Note:** Existing AI Studio workspace template files (`package.json`, `index.html`, `vite.config.ts`, `tsconfig.json`, `src/App.tsx`, `src/main.tsx`, `src/index.css`) are preserved untouched unless required by the workspace environment.

## Prerequisites

- **C++20 Compiler:**
  - Linux: GCC 11+ (verified 12.3.0) or Clang 14+ (verified 14.0.6)
  - Windows: MSVC (Visual Studio 2022 17.0+)
- **CMake:** 3.21 or newer (verified 3.25.1)
- **Build tool:** Ninja (verified 1.11.1), Make, or MSBuild (Visual Studio)
- **Native Libraries (auto-detected by CMake):**
  - OpenSSL 3 (`libssl-dev`) — enables AES-256-GCM, PBKDF2-HMAC-SHA256, key zeroization, and TLS 1.2/1.3 mTLS sockets
  - SQLite 3 (`libsqlite3-dev`) — enables native SQLite driver & online backup API
  - PostgreSQL (`libpq-dev`) — enables native `libpq` PostgreSQL driver
- **Qt 6 (optional for headless/core builds, required for desktop shell):** Qt 6.2+ (verified 6.4.2) with `Core`, `Gui`, `Qml`, and `Quick`

## Building, Testing, and Packaging

### Linux (GCC or Clang + Qt 6 + CPack)

```bash
cmake -S . -B build -G Ninja \
  -DMINDWEAVE_WARNINGS_AS_ERRORS=ON \
  -DMINDWEAVE_REQUIRE_QT=ON \
  -DMINDWEAVE_BUILD_TESTS=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# Run all 7 CTest suites (pass MINDWEAVE_TEST_PG_DSN to include live PostgreSQL verification)
MINDWEAVE_TEST_PG_DSN="host=127.0.0.1 port=5432 user=postgres dbname=postgres" \
  ctest --test-dir build --output-on-failure

# Headless host & Qt 6 offscreen smoke check
./build/bin/mindweave-core-host --version
./build/bin/mindweave-core-host --data-dir /tmp/mw-data
QT_QPA_PLATFORM=offscreen ./build/bin/mindweave --smoke-test

# Generate Linux TGZ and DEB packages
cpack --config build/CPackConfig.cmake -B dist -G "TGZ;DEB"
```

### Windows (MSVC Presets)

```powershell
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

### CMake Options

| Option | Default | Description |
| --- | --- | --- |
| `MINDWEAVE_BUILD_TESTS` | `ON` | Build unit tests and register with CTest |
| `MINDWEAVE_BUILD_DESKTOP` | `ON` | Build the Qt 6 QML desktop target when Qt 6 is found |
| `MINDWEAVE_REQUIRE_QT` | `OFF` | Fail CMake configuration if Qt 6 is missing |
| `MINDWEAVE_WARNINGS_AS_ERRORS` | `OFF` | Promote compiler warnings to errors (`/WX` or `-Werror`) |
