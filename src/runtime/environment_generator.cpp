#include "mindweave/runtime/environment_generator.hpp"

#include <utility>

namespace mindweave::runtime {

namespace {

[[nodiscard]] core::Permission permission_for_capability(std::string_view key) noexcept {
    if (key.find("billing") != std::string_view::npos ||
        key.find("finance") != std::string_view::npos ||
        key.find("payment") != std::string_view::npos ||
        key.find("insurance") != std::string_view::npos) {
        return core::Permission::FinancialPropose;
    }
    if (key.find("security") != std::string_view::npos) {
        return core::Permission::SecurityManage;
    }
    if (key.find("audit") != std::string_view::npos) {
        return core::Permission::AuditRead;
    }
    return core::Permission::WorkspaceAccess;
}

} // namespace

core::VoidResult EnvironmentGenerator::plan_environment(
    const org_model::OrganisationalModel& approved_model,
    const org_model::CapabilityReadinessSummary& readiness
) {
    if (approved_model.approval_status != org_model::ApprovalStatus::Approved) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Dynamic environment can only be generated from an Approved organisational model"
        );
    }

    const auto report = org_model::validate_organisational_model(approved_model);
    if (!report.valid) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Cannot generate environment from an invalid organisational model"
        );
    }

    GeneratedEnvironment env;
    env.organisation_id = approved_model.organisation_id;
    env.source_model_version = approved_model.version;
    env.generated_at = core::now_utc();

    // Always include baseline core workspace navigation
    env.navigation_items.push_back(NavigationItem{
        .route = "/workspace/overview",
        .label = "Overview",
        .module_key = "core.overview",
        .required_permission = core::Permission::WorkspaceAccess,
    });
    env.navigation_items.push_back(NavigationItem{
        .route = "/workspace/documents",
        .label = "Documents & Records",
        .module_key = "core.documents",
        .required_permission = core::Permission::RecordsRead,
    });
    env.navigation_items.push_back(NavigationItem{
        .route = "/workspace/communications",
        .label = "Communications",
        .module_key = "core.communications",
        .required_permission = core::Permission::WorkspaceAccess,
    });

    bool billing_explicitly_excluded = false;
    bool grants_confirmed = false;

    for (const auto& [id, cap] : approved_model.capabilities) {
        (void)id;
        switch (cap.status) {
            case org_model::CapabilityStatus::RequiredConfirmed: {
                // Defense-in-depth: never activate an AI-suggested capability even if marked confirmed.
                if (cap.origin == org_model::InformationOrigin::AiSuggested) {
                    env.pending_review_capabilities.push_back(cap.key);
                    break;
                }
                if (cap.key == "finance.grants") {
                    grants_confirmed = true;
                }
                const auto perm = permission_for_capability(cap.key);
                WorkspaceModule mod;
                mod.module_key = cap.key;
                mod.display_name = cap.name;
                mod.enabled = cap.implementation_available;
                mod.implementation_available = cap.implementation_available;
                mod.status_reason = cap.implementation_available
                                        ? "Active (RequiredConfirmed)"
                                        : "Confirmed but implementation unavailable";
                mod.required_permission = perm;
                env.enabled_modules.push_back(mod);
                if (cap.implementation_available) {
                    env.navigation_items.push_back(NavigationItem{
                        .route = "/modules/" + cap.key,
                        .label = cap.name,
                        .module_key = cap.key,
                        .required_permission = perm,
                    });
                } else {
                    env.unimplemented_capabilities.push_back(cap.key);
                }
                break;
            }
            case org_model::CapabilityStatus::ExplicitlyExcluded:
                // Only treat as finalized exclusion when declared/confirmed by a human.
                if (cap.origin == org_model::InformationOrigin::AiSuggested) {
                    env.unconfirmed_exclusions.push_back(cap.key);
                    env.pending_review_capabilities.push_back(cap.key);
                } else {
                    env.excluded_modules.push_back(cap.key);
                    if (cap.key.find("billing") != std::string::npos) {
                        billing_explicitly_excluded = true;
                    }
                }
                break;
            case org_model::CapabilityStatus::RequiredUnconfirmed:
            case org_model::CapabilityStatus::Undetermined:
                env.pending_review_capabilities.push_back(cap.key);
                break;
            case org_model::CapabilityStatus::SupportedNotImplemented:
                env.unimplemented_capabilities.push_back(cap.key);
                break;
            case org_model::CapabilityStatus::Optional:
                env.optional_capabilities.push_back(cap.key);
                break;
        }
    }

    (void)readiness;

    for (const auto& [uid, unit] : approved_model.units) {
        UnitWorkspace ws;
        ws.unit_id = unit.id;
        ws.unit_name = unit.name;
        ws.kind = unit.kind;
        for (const auto& [aid, act] : approved_model.activities) {
            (void)aid;
            if (act.owning_unit_id.value == uid) {
                ws.assigned_activities.push_back(act.name);
            }
        }
        for (const auto& [did, ds] : approved_model.data_assets) {
            (void)did;
            if (ds.owner_unit_id.value == uid) {
                ws.owned_datasets.push_back(ds.name);
            }
        }
        env.unit_workspaces.push_back(std::move(ws));
    }

    for (const auto& [pid, pol] : approved_model.policies) {
        if (pol.enforcement == org_model::PolicyEnforcement::Mandatory ||
            pol.enforcement == org_model::PolicyEnforcement::Prohibited) {
            env.active_policy_ids.push_back(pid);
        }
    }

    if (approved_model.financial_model.has_value()) {
        const auto& fm = *approved_model.financial_model;
        if (fm.billing_required && !billing_explicitly_excluded) {
            env.navigation_items.push_back(NavigationItem{
                .route = "/treasury",
                .label = "Treasury & Billing",
                .module_key = "treasury.core",
                .required_permission = core::Permission::FinancialPropose,
            });
        } else {
            // Free / non-billing organisations never get billing/payment modules,
            // while retaining budgets/grants/accounting when applicable.
            env.navigation_items.push_back(NavigationItem{
                .route = "/treasury/budgets",
                .label = (fm.accepts_grants_or_donations || grants_confirmed)
                             ? "Budgets, Grants & Accounting"
                             : "Budgets & Accounting",
                .module_key = "treasury.budgets",
                .required_permission = core::Permission::FinancialPropose,
            });
        }
    }

    env.navigation_items.push_back(NavigationItem{
        .route = "/sentinel",
        .label = "Sentinel Security",
        .module_key = "sentinel.core",
        .required_permission = core::Permission::AuditRead,
    });

    std::lock_guard lock(mutex_);
    environments_.insert_or_assign(approved_model.organisation_id.value, std::move(env));
    return core::VoidResult::ok(core::Unit{});
}

core::Result<GeneratedEnvironment> EnvironmentGenerator::latest_environment(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    const auto it = environments_.find(organisation_id.value);
    if (it == environments_.end()) {
        return core::Result<GeneratedEnvironment>::err(
            core::ErrorCode::NotFound, "No generated environment for organisation"
        );
    }
    return core::Result<GeneratedEnvironment>::ok(it->second);
}

std::vector<NavigationItem> EnvironmentGenerator::navigation_for_permissions(
    const core::OrganisationId& organisation_id,
    const std::set<core::Permission>& permissions
) const {
    std::vector<NavigationItem> allowed;
    std::lock_guard lock(mutex_);
    const auto it = environments_.find(organisation_id.value);
    if (it == environments_.end()) {
        return allowed;
    }
    for (const auto& item : it->second.navigation_items) {
        if (permissions.contains(item.required_permission)) {
            allowed.push_back(item);
        }
    }
    return allowed;
}

bool EnvironmentGenerator::is_module_enabled(
    const core::OrganisationId& organisation_id,
    std::string_view module_key
) const {
    std::lock_guard lock(mutex_);
    const auto it = environments_.find(organisation_id.value);
    if (it == environments_.end()) {
        return false;
    }
    for (const auto& mod : it->second.enabled_modules) {
        if (mod.module_key == module_key && mod.enabled) {
            return true;
        }
    }
    return false;
}

} // namespace mindweave::runtime
