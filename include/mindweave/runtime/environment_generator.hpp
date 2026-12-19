#pragma once

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/integration.hpp"

#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mindweave::runtime {

struct WorkspaceModule {
    std::string module_key;
    std::string display_name;
    bool enabled{false};
    bool implementation_available{false};
    std::string status_reason;
    core::Permission required_permission{core::Permission::WorkspaceAccess};
};

struct UnitWorkspace {
    org_model::UnitId unit_id;
    std::string unit_name;
    org_model::UnitKind kind{org_model::UnitKind::Department};
    std::vector<std::string> assigned_activities;
    std::vector<std::string> owned_datasets;
};

struct NavigationItem {
    std::string route;
    std::string label;
    std::string module_key;
    core::Permission required_permission{core::Permission::WorkspaceAccess};
};

struct GeneratedEnvironment {
    core::OrganisationId organisation_id;
    org_model::ModelVersionNumber source_model_version{0};
    core::Timestamp generated_at{};
    std::vector<WorkspaceModule> enabled_modules;
    std::vector<std::string> excluded_modules;
    std::vector<std::string> unconfirmed_exclusions;
    std::vector<std::string> optional_capabilities;
    std::vector<std::string> pending_review_capabilities;
    std::vector<std::string> unimplemented_capabilities;
    std::vector<UnitWorkspace> unit_workspaces;
    std::vector<NavigationItem> navigation_items;
    std::vector<std::string> active_policy_ids;
};

// Dynamic Environment Generator (Phase 7).
// Converts an APPROVED OrganisationalModel into an operational computing environment.
// Explicitly refuses unapproved models and never activates ExplicitlyExcluded capabilities.
class EnvironmentGenerator final : public org_model::IEnvironmentGenerationConsumer {
public:
    EnvironmentGenerator() = default;

    core::VoidResult plan_environment(
        const org_model::OrganisationalModel& approved_model,
        const org_model::CapabilityReadinessSummary& readiness
    ) override;

    [[nodiscard]] core::Result<GeneratedEnvironment> latest_environment(
        const core::OrganisationId& organisation_id
    ) const;

    // Returns navigation items filtered strictly by the caller's effective permissions.
    [[nodiscard]] std::vector<NavigationItem> navigation_for_permissions(
        const core::OrganisationId& organisation_id,
        const std::set<core::Permission>& permissions
    ) const;

    [[nodiscard]] bool is_module_enabled(
        const core::OrganisationId& organisation_id,
        std::string_view module_key
    ) const;

private:
    mutable std::mutex mutex_;
    std::map<std::string, GeneratedEnvironment> environments_;
};

} // namespace mindweave::runtime
