# MINDWEAVE Architecture & Engineering Decisions (Foundation Stage)

This document records the foundational engineering decisions made during the initial setup of the MINDWEAVE repository (`v0.1.0`).

## 1. Strict C++20 Baseline Without Compiler Extensions
- **Decision:** Enforce `CMAKE_CXX_STANDARD 20`, `CMAKE_CXX_STANDARD_REQUIRED ON`, and `CMAKE_CXX_EXTENSIONS OFF` globally, paired with explicit `cxx_std_20` interface requirements on `MINDWEAVE::compiler_options`.
- **Rationale:** Ensures identical ISO C++20 semantics across GCC, Clang, and MSVC (`/permissive-`, `/Zc:__cplusplus`) and prevents accidental reliance on GNU or MSVC language extensions.

## 2. Out-of-Source Builds and Standardized Output Layout
- **Decision:** Reject in-source CMake builds in the root `CMakeLists.txt` and route all runtime, library, and archive outputs to `${CMAKE_BINARY_DIR}/bin` and `${CMAKE_BINARY_DIR}/lib`.
- **Rationale:** Keeps the Git working tree clean and mirrors how multi-config Windows generators (Visual Studio) and single-config Linux generators (Ninja/Make) locate executables and DLLs during testing.

## 3. Gated Qt 6 + QML Desktop Integration
- **Decision:** Guard `src/desktop` with `MINDWEAVE_BUILD_DESKTOP` (default `ON`) and `MINDWEAVE_REQUIRE_QT` (default `OFF`). When Qt 6 (`Core`, `Gui`, `Qml`, `Quick`) is installed, `mindweave_desktop` is built; otherwise, CMake logs a clear status message and still builds `mindweave_foundation` and all unit tests.
- **Rationale:** Allows headless CI runners and core C++20 developers without a full Qt 6 SDK installation to compile and test core modules while enabling strict enforcement via `-DMINDWEAVE_REQUIRE_QT=ON` for desktop release pipelines.

## 4. CMake-Generated Build Metadata with Standalone Header Fallback
- **Decision:** Generate `mindweave/foundation/build_config.hpp` via `configure_file` in `cmake/ProjectMetadata.cmake`, and include it conditionally in `src/foundation/project_metadata.cpp` using `__has_include`.
- **Rationale:** Provides accurate CMake-injected compiler, build type, and version metadata during CMake builds while keeping `mindweave_foundation` self-contained and compilable in standalone compiler verification checks.

## 5. Zero-Dependency CTest Unit Test Harness
- **Decision:** Implement a minimal, zero-dependency C++20 test runner (`tests/test_runner.hpp`) registered through `CTest` (`add_test`).
- **Rationale:** Avoids introducing external test framework dependencies or network fetches (`FetchContent`) at the foundation stage, while preserving standard `ctest` workflows. Larger test suites can adopt GoogleTest or Catch2 later without altering the CTest entry points.

## 6. Preservation of Existing Workspace Files
- **Decision:** Preserve pre-existing AI Studio workspace files (`package.json`, `vite.config.ts`, `tsconfig.json`, `src/App.tsx`, `src/main.tsx`, `src/index.css`) while extending `.gitignore` and updating `metadata.json`/`index.html` metadata.
- **Rationale:** Complies with rule 7 ("Preserve existing files unless a change is necessary") and ensures the C++20/CMake/Qt 6 repository structure can be cleanly transferred into the official MINDWEAVE Git repository without breaking the current workspace tooling.

## 7. Universal Core Organisational Isolation & Strongly-Typed Identifiers
- **Decision:** Scope accounts, devices, roles, configuration entries, and audit records explicitly by `OrganisationId` using strong identifier wrappers (`StrongId<Tag>`) in `mindweave::core`.
- **Rationale:** Enforces hard tenant isolation between organisations at both compile time (preventing ID mix-ups) and runtime (`AccessDecision::DeniedCrossOrganisation`).

## 8. Deterministic Human-Authority Invariants in Conventional Core Code
- **Decision:** Enforce consequential authority boundaries (`Permission::FinancialApprove`, `Permission::AuthorityGrant`) inside `AccessController` (`src/core/permissions.cpp`) rather than relying on AI prompts or UI guards. Identity verification (`IdentityVerificationStatus`) is kept strictly separate from authority assignment, and `ActorKind::AiEngine` / `ActorKind::AutomatedService` actors are blocked from receiving or exercising human-only permissions.
- **Rationale:** Implements Section 6, 7, and 9 of the Master Brief: human leadership retains consequential authority, identity verification never automatically grants financial authority, and conventional C++20 software enforces permissions and safety rules.

## 9. Non-AI Baseline Resilience in Service Coordination
- **Decision:** `ServiceCoordinator` rejects registering any `essential_for_baseline = true` service that declares `AiDependency::Required`, validates the full dependency graph against missing/cyclic edges and transitive `AiDependency::Required` dependencies, and cascades failures/stops to dependent services.
- **Rationale:** Guarantees MINDWEAVE continues operating core identity, permission, configuration, and audit functions when AI models are unavailable (Section 9).

## 10. Read-Only Subsystem Views & Non-Escalating Audited Commands
- **Decision:** Remove mutable subsystem accessors from `UniversalCore` (`const` views only), delete copy/move operations, require verified identity before account activation/authorization, expand human-only authority checks to cover governance/provisioning/role/security administration, require `RoleManage` (+ `AuthorityGrant` and permission coverage) on `provision_employee` / `assign_role` / `define_role`, and execute multi-step mutations atomically with snapshot rollback.
- **Rationale:** Closes the Critical and High findings from the independent Universal Core technical review so authorization, audit logging, and human-authority invariants cannot be bypassed through the core facade.

## 11. Persistence-Agnostic Core Contracts & Thread Safety
- **Decision:** Introduce `IConfigurationStore`, `IIdentityStore`, `IRoleStore`, `IAuditSink`, and `IUnitOfWork` interfaces plus `RecordMetadata` (`version`, `updated_at`) across core records, and protect all concrete in-memory stores with `std::shared_mutex`.
- **Rationale:** Prepares `mindweave_core` for future PostgreSQL (central) and SQLite (local/offline) storage backends and safe concurrent access across Qt 6 UI threads and background service workers.

## 12. Deterministic Configuration Precedence & Local Snapshot Serialization
- **Decision:** Resolve effective config in strict order (`Locked System` → `Organisation` → `LocalNode` → `Unlocked System`), emit change callbacks outside locks, and provide a dependency-free `MWCFG1` escaped text snapshot format that rejects overwriting existing locked entries.
- **Rationale:** Enables predictable governance overrides and local config persistence without adding third-party JSON dependencies.

## 13. Reliable In-Process Internal Service Bus
- **Decision:** Add `ServiceBus` integrated with `ServiceCoordinator` and `IAuditSink`, enforcing valid sender/org/topic fields, reachability checks, exception-isolated handlers, correlation IDs, bounded event queues (`QueueFull`), and explicit dead-letter tracking with audit recording.
- **Rationale:** Establishes reliable, observable internal service communication while ensuring failed or unavailable services never silently drop messages or crash the core host.

## 14. Template-Free, Data-Driven Universal Organisational Model
- **Decision:** Represent all 14 organisational domains (profile, units, positions, employee assignments, activities, capabilities, requirements/clarifications, policies, authority bindings, financial operating models, relationships, resources, data ownership, and version history) using generic typed entities plus extensible `AttributeMap` (`std::variant<std::string, std::int64_t, double, bool>`) and `Custom` enum discriminators — with zero hardcoded industry categories or templates.
- **Rationale:** Allows radically different organisations (for example, a free public hospital excluding patient billing versus a private hospital requiring billing and insurance) to be described accurately without code changes or rigid assumptions.

## 15. Six-State Capability Classification & AI Proposal Downgrading
- **Decision:** Classify capabilities and requirement confirmations using `RequiredConfirmed`, `RequiredUnconfirmed`, `ExplicitlyExcluded`, `SupportedNotImplemented`, `Optional`, and `Undetermined`, paired with `InformationOrigin`. `OrganisationalModelService::submit_ai_proposal` always stamps `AiSuggested` and downgrades `RequiredConfirmed` to `RequiredUnconfirmed`; direct `AiSuggested + RequiredConfirmed` mutations are rejected with `ErrorCode::HumanAuthorityRequired`, and only verified human actors may confirm capability status or approve a model.
- **Rationale:** Preserves uncertainty explicitly, prevents AI-generated suggestions from masquerading as organisation-declared facts, and enforces deterministic human governance over organisational configuration.

## 16. Optimistic-Concurrency Versioned Store Contract & Approval Invalidation
- **Decision:** Define `IOrganisationalModelStore` with mandatory `expected_version` checks (`0` for insert, exact version match for update), immutable per-version snapshots, and JSON export (`export_model_json`). Structural mutations after `ApprovalStatus::Approved` reset the model to `ApprovalStatus::PendingHumanReview` and clear prior approval metadata.
- **Rationale:** Prepares the model layer for future PostgreSQL (central) and SQLite (local/offline) persistence backends, prevents lost updates, and ensures unreviewed post-approval changes cannot remain marked approved.

## 17. Reuse of Universal Core Without Duplicating Security Subsystems
- **Decision:** `mindweave_org_model` links `PUBLIC MINDWEAVE::core` and delegates all identity lookup, RBAC authorization, human-authority checks, audit logging, and approval events (`org_model.approved`) exclusively to `core::UniversalCore`, exposing clean consumer interfaces in `integration.hpp` without implementing downstream engines prematurely.
- **Rationale:** Keeps security and audit boundaries single-sourced across the ecosystem while establishing clear architectural seams for future Organisation Understanding, Environment Generation, Application Generation, Workflow, Employee, Treasury, Sentinel, and Multi-Branch subsystems.

## 18. Zero-Dependency Sentinel Cryptographic Baseline
- **Decision:** Implement FIPS 180-4 SHA-256, RFC 2104 HMAC-SHA256, constant-time byte comparison, salted iterated HMAC-SHA256 verifier (`MWKDF1`), and Encrypt-then-MAC authenticated envelope (`MWENV1`) in `mindweave_sentinel` with explicit upgrade notes for OpenSSL/libsodium (`AES-256-GCM`, `Argon2id`) when linked.
- **Rationale:** Provides real cryptographic integrity checks, tamper detection, and backup confidentiality immediately in standalone C++20 builds while clearly identifying production cipher upgrades.

## 19. Atomic Checksummed Local Disk Store (`FileOrganisationalModelStore`)
- **Decision:** Persist `OrganisationalModel` aggregates using a deterministic escaped `MWMODEL1` format with a SHA-256 body checksum header, atomic temp-file write + rename, and immutable per-version files (`v<n>.mwmdl` + `latest.mwmdl`).
- **Rationale:** Ensures real durable offline persistence and tamper detection with zero external database dependencies while preserving `IOrganisationalModelStore` compatibility for future SQLite and PostgreSQL backends.

## 20. Deterministic Organisation Understanding Before Optional LLM Providers
- **Decision:** Build `OrganisationUnderstandingEngine` as a deterministic local analyzer implementing `IUnderstandingProvider` that checks explicit exclusions (e.g., `"no patient billing"`) before positive terms, emits `ClarificationRequest`s on ambiguity, and submits every proposal strictly as `InformationOrigin::AiSuggested`.
- **Rationale:** Guarantees baseline understanding works offline without AI models and prevents external LLMs from overriding explicit organisational exclusions or self-confirming requirements.

## 21. Safe Declarative Custom Application Generation
- **Decision:** Restrict generated applications in `runtime::AppRegistry` to declarative `DeclarativeAppManifest` definitions (`form`/`table`/`dashboard`), reject forbidden script/command patterns deterministically, and require verified human `OrganisationConfigure` approval before transitioning to `AppLifecycleStatus::Active`.
- **Rationale:** Satisfies the requirement to never execute unrestricted AI-generated code while enabling organisation-specific interfaces.

## 22. Integer Minor-Unit Treasury With Compliance Disclaimers & Step-Up Auth
- **Decision:** Represent all currency amounts as integer minor units (`std::int64_t`) with balanced double-entry SHA-256 hash-chained ledger entries, enforce `FinancialOperatingModel::billing_required`, gate consequential approvals on `FinancialApprove` + verified human + Sentinel non-lockdown + step-up credential + optional face attestation + dual control, and explicitly label approved entries `ExternalSettlementRequired`.
- **Rationale:** Prevents floating-point rounding defects, enforces human financial authority, supports safe authority transfer with immediate outgoing revocation, and avoids misrepresenting internal ledger records as real bank settlement.

## 23. Honest Ecosystem Status & Continuation Tracking
- **Decision:** Maintain `docs/ROADMAP_STATUS.md` clearly separating implemented/tested C++20 subsystems from partially implemented, interface-only, unimplemented, and unverified (missing SDK/OS) items.
- **Rationale:** Preserves engineering honesty and enables seamless continuation across sessions and CI environments.

## 24. Unified `EcosystemHost` Facade & Reactive `org_model.approved` Wiring
- **Decision:** Introduce `mindweave::ecosystem::EcosystemHost` (`src/ecosystem/`) registering all 11 ecosystem services on top of the 6 built-in `UniversalCore` services (`core.intelligence_adapter` remains stopped when no external AI is present, yielding 17 registered / 16 running). Subscribe `svc.env_gen` reactively to `"org_model.approved"` on `ServiceBus` so human approval automatically synchronizes environment generation, apps, workflows, Sentinel policies, Treasury model, and branch topology.
- **Rationale:** Eliminates manual caller-side orchestration while preserving strict service DAG validation, clean shutdown order, and non-AI baseline resilience.

## 25. OS CSPRNG, `KeyManager`, `NonceReplayGuard`, and Signed Expiring Tokens
- **Decision:** Implement `mindweave/sentinel/security_primitives.hpp` using OS-backed CSPRNG (`/dev/urandom` on Linux, `BCryptGenRandom` on Windows — failing loudly rather than falling back to weak PRNGs), `KeyManager` with key rotation (`Active` -> `Retired` -> `Revoked`) and `[REDACTED]` metadata views, bounded `NonceReplayGuard`, and HMAC-SHA256 expiring tenant-/device-bound tokens (`MWTOK1`). Explicitly document that built-in SHA-256 matches the FIPS 180-4 *specification* and is **not** a FIPS 140-2/140-3 validated module.
- **Rationale:** Hardens authentication, replay protection, and key lifecycle hygiene while keeping cryptographic claims strictly truthful until OpenSSL is linked.

## 26. SQL Database Abstraction & Transactional `V1`–`V4` Schema Migrations
- **Decision:** Define `IDatabaseConnection`, parameterized `SqlParam`/`SqlRow` bindings, `canonical_migrations()` (`V1`–`V4` DDL for SQLite and PostgreSQL), `validate_database_config()` (rejecting `sslmode=disable` when `require_tls=true`), and `apply_pending_migrations()` with per-migration commit/rollback semantics, plus honest runtime probes `has_sqlite_driver()` and `has_postgres_driver()`.
- **Rationale:** Prepares persistent SQL deployments with zero false claims about missing native drivers while verifying migration transaction semantics via test harness.

## 27. Authenticated Multi-Branch Framing & Tenant-Isolated Routing
- **Decision:** Add `mindweave_network` (`secure_transport.hpp`) enforcing TLS configuration policy (`require_tls=true`, `verify_peer_certificate=true`, required cert/key/CA paths), CSPRNG-nonced HMAC-authenticated envelopes, replay rejection, idempotent duplicate suppression (for retransmissions carrying fresh nonces), device trust/revocation checks, tenant isolation, and offline branch queueing/flushing.
- **Rationale:** Hardens multi-branch message semantics deterministically in-process while clearly probing `has_tls_library()` until OpenSSL sockets are installed.

## 28. Managed Environment Qt 6 Bridge & Cross-Platform Packaging
- **Decision:** Upgrade `src/desktop/` to bind `Main.qml` (9 Managed Environment views) directly to `EcosystemBridge` (`EcosystemHost`), and add `install()` + `CPack` rules plus `packaging/linux/mindweave.service`, `packaging/linux/mindweave.desktop`, and `packaging/windows/mindweave.conf`.
- **Rationale:** Removes placeholder desktop scaffolding and establishes real Linux/Windows deployment artifacts ready for environments with Qt 6, CMake, and NSIS/DEB toolchains.

## 29. OpenSSL 3.0.22 Authenticated Encryption, PBKDF2, and Key Zeroization (`0.2.0`)
- **Decision:** Link `OpenSSL::Crypto` (`MINDWEAVE_HAS_OPENSSL=1`) in `mindweave_sentinel` to implement `seal_aead_aes256_gcm()` / `open_aead_aes256_gcm()` (with explicit AAD binding), `derive_secret_verifier_pbkdf2()` / `verify_secret_verifier_pbkdf2()` (`PBKDF2-HMAC-SHA256`, `100000` iterations), `RAND_bytes` OS CSPRNG, and `OPENSSL_cleanse` memory zeroization on key revocation.
- **Rationale:** Replaces software-only baseline primitives with audited OpenSSL 3 implementations when available while continuing to state truthfully that MINDWEAVE is not a FIPS 140-2/140-3 validated module.

## 30. Native SQLite 3.40.1 & PostgreSQL 15.20 (`libpq`) Drivers and Tenant-Isolated Repositories (`0.2.0`)
- **Decision:** Implement `SqliteConnection` (WAL mode, parameterized bindings, `V1`–`V4` transactional migrations, `sqlite3_backup_*` online backup & recovery) and `PostgresConnection` (`libpq`, TLS enforcement, parameterized `PQexecParams`, transaction rollback), plus `SqlModelRepository`, `SqlDocumentRepository` (legal-hold enforcement), `SqlLedgerRepository` (hash-chain tamper detection), and `SqlAuditRepository` behind the existing `IDatabaseConnection` contract, preserving `FileOrganisationalModelStore` for zero-dependency offline operation.
- **Rationale:** Delivers real ACID relational storage, tenant isolation, and live backup/recovery without discarding existing file-based storage or weakening repository abstractions.

## 31. Live OpenSSL TLS 1.2/1.3 Mutual-TLS Branch Transport (`0.2.0`)
- **Decision:** Link `OpenSSL::SSL` and `OpenSSL::Crypto` in `mindweave_network` to implement `TlsBranchServer`, `tls_send_frame()`, and `MWNET1$` authenticated envelope serialization supporting mutual TLS (`SSL_VERIFY_PEER`), CA verification, replay protection, and immediate rejection of untrusted peer certificates.
- **Rationale:** Moves multi-branch communications from in-process framing policy tests to verified real network socket encryption while keeping `AuthenticatedBranchRouter` tenant and device-revocation checks mandatory.

## 32. Multi-Branch Conflict Resolution & Phase 24 `EnterpriseManager` (`0.2.0`)
- **Decision:** Extend `CoordinationService` with `ConflictResolutionStrategy` and explicit human-governed `resolve_conflict()` (including `MergeManual`), and add `EnterpriseManager` (`src/ecosystem/enterprise_ops.cpp`) exposed via `EcosystemHost` for AES-256-GCM encrypted backup policies with retention pruning, schema/version upgrade compatibility checks, legal-hold-guarded safe decommissioning, and `OperationalMetrics` JSON reporting (`"version": "0.2.0"`).
- **Rationale:** Operationalizes enterprise lifecycle administration, multi-branch offline conflict recovery, and safe decommissioning without permitting destructive operations under active legal holds.

## 33. Qt 6.4.2 Desktop Integration (`NO_CACHEGEN`) & Linux Lifecycle Scripts (`0.2.0`)
- **Decision:** Configure `qt_add_qml_module` in `src/desktop/CMakeLists.txt` with `NO_CACHEGEN` (`VERSION 0.2`) to prevent Qt 6.4.2's `qmlcachegen` generated lambda `-Werror=shadow` defect while keeping strict `-Wshadow -Werror` on all MINDWEAVE C++20 source files; add `--smoke-test` headless verification mode to `mindweave`; and install `packaging/linux/{upgrade.sh,uninstall.sh}` via CMake/CPack into `share/mindweave/scripts/`.
- **Rationale:** Preserves strict compiler hygiene across GCC 12.3 and Clang 14.0.6, enables automated CI smoke checks of QML loading, and packages reproducible Linux upgrade and safe-uninstall scripts inside `.tar.gz` and `.deb` artifacts.

## 34. Adaptive Organisational Discovery Engine (`mindweave_understanding`)
- **Decision:** Evolve `mindweave_understanding` from a single-pass keyword extractor into an extensible, iterative **Adaptive Organisational Discovery Engine** (`discovery_types.hpp`, `discovery_engine.{hpp,cpp}`) while preserving `OrganisationUnderstandingEngine` for backward compatibility. Introduces a 15-field optional `OrganisationOnboardingProfile`, typed epistemic `KnowledgeItem` records (`Fact`, `DeclaredRequirement`, `PotentialRequirement`, `ExplicitExclusion`, `Unknown`, `Ambiguity`, `Contradiction`, `UnverifiedAssumption`), capability dependency links, pluggable `IKnowledgeGapEvaluator` evaluators (7 built-in evaluators plus `register_evaluator()` extension point), validated typed `ClarificationQuestion`s (`YesNo`, `SingleChoice`, `MultiChoice`, `Text`, `Structured`) with conditional follow-up chaining and revision history, automatic superseding of obsolete questions when earlier answers change, and a multi-dimensional `DiscoveryCompletenessReport` (explicit blockers and sufficiency conditions rather than a bare percentage).
- **Security & Integration Decisions:** Hardened `OrganisationalModelService::submit_ai_proposal()` so AI proposals never overwrite `HumanConfirmed`/`OrganisationDeclared` entries or re-open resolved human clarifications; added `CAPABILITY_EXCLUSION_UNCONFIRMED` warning in `validate_organisational_model()`; updated `EnvironmentGenerator` to separate `unconfirmed_exclusions` and `optional_capabilities`, block `AiSuggested` capabilities even if tampered to `RequiredConfirmed`, and keep free/non-billing organisations on `treasury.budgets` (grants/budgets/accounting) without billing modules; and exposed `EcosystemHost::discovery()`.
- **Rationale:** Ensures organisations MINDWEAVE has never encountered drive their own discovery iteratively from real circumstances without rigid templates, silent AI assumptions, or weakened human authority invariants.


