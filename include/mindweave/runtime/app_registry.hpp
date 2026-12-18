#pragma once

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/integration.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mindweave::runtime {

enum class FieldType {
    Text,
    Integer,
    Decimal,
    Boolean,
    DateIso,
    Select
};

struct AppFieldDefinition {
    std::string field_key;
    std::string label;
    FieldType type{FieldType::Text};
    bool required{false};
    std::vector<std::string> allowed_options;
};

struct AppScreenDefinition {
    std::string screen_id;
    std::string title;
    std::string layout_kind{"form"}; // "form", "table", "dashboard"
    std::vector<AppFieldDefinition> fields;
    core::Permission required_permission{core::Permission::WorkspaceAccess};
};

enum class AppLifecycleStatus {
    Proposed,
    ValidatedPendingApproval,
    Active,
    Rejected,
    Suspended
};

struct DeclarativeAppManifest {
    std::string app_id;
    core::OrganisationId organisation_id;
    std::string name;
    std::string description;
    std::string capability_key;
    std::uint64_t version{1};
    org_model::InformationOrigin origin{org_model::InformationOrigin::AiSuggested};
    AppLifecycleStatus status{AppLifecycleStatus::Proposed};
    std::optional<core::AccountId> approved_by;
    std::vector<AppScreenDefinition> screens;
};

struct AppRecord {
    std::string record_id;
    std::string app_id;
    core::OrganisationId organisation_id;
    std::map<std::string, std::string> field_values;
    core::AccountId created_by;
    core::Timestamp created_at{};
};

// Safe Declarative Custom Application Generator & Registry (Phase 8).
// Never executes arbitrary AI-generated code. Enforces deterministic schema validation,
// script/injection blocking, tenant scoping, and mandatory human approval before activation.
class AppRegistry final : public org_model::IApplicationGenerationConsumer {
public:
    explicit AppRegistry(core::UniversalCore& core);

    AppRegistry(const AppRegistry&) = delete;
    AppRegistry& operator=(const AppRegistry&) = delete;

    // IApplicationGenerationConsumer: derives safe declarative app drafts for confirmed capabilities.
    core::VoidResult plan_custom_applications(
        const org_model::OrganisationalModel& approved_model
    ) override;

    // Deterministically validates an app manifest (rejects script/command injection, bad schemas).
    [[nodiscard]] static core::VoidResult validate_manifest(const DeclarativeAppManifest& manifest);

    // Submits a declarative app manifest for validation and human review.
    core::VoidResult register_app_proposal(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        DeclarativeAppManifest manifest
    );

    // Human-only approval required before any custom application becomes Active.
    core::VoidResult approve_app(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& app_id
    );

    core::VoidResult suspend_app(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& app_id
    );

    // Executes a declarative app screen submission against an Active app's schema.
    core::Result<AppRecord> submit_record(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& app_id,
        const std::string& screen_id,
        std::string record_id,
        std::map<std::string, std::string> field_values
    );

    [[nodiscard]] core::Result<std::vector<AppRecord>> query_records(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& app_id
    ) const;

    [[nodiscard]] core::Result<DeclarativeAppManifest> get_app(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& app_id
    ) const;

    [[nodiscard]] std::vector<DeclarativeAppManifest> list_apps(
        const core::OrganisationId& organisation_id
    ) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::map<std::string, std::map<std::string, DeclarativeAppManifest>> apps_;
    std::map<std::string, std::map<std::string, std::vector<AppRecord>>> records_;
};

} // namespace mindweave::runtime
