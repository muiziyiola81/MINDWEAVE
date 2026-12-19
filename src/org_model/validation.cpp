#include "mindweave/org_model/validation.hpp"

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/types.hpp"

#include <unordered_map>

namespace mindweave::org_model {

namespace {

enum class VisitState {
    Unvisited,
    Visiting,
    Visited
};

void add_issue(
    ValidationReport& report,
    ValidationSeverity severity,
    std::string code,
    EntityRef ref,
    std::string message
) {
    if (severity == ValidationSeverity::Error) {
        report.valid = false;
        ++report.error_count;
    } else {
        ++report.warning_count;
    }
    report.issues.push_back(ValidationIssue{
        .severity = severity,
        .code = std::move(code),
        .entity = std::move(ref),
        .message = std::move(message),
    });
}

[[nodiscard]] bool entity_exists(const OrganisationalModel& model, const EntityRef& ref) {
    switch (ref.kind) {
        case EntityKind::Organisation:
            return ref.id == model.organisation_id.value;
        case EntityKind::Unit:
            return model.units.contains(ref.id);
        case EntityKind::Position:
            return model.positions.contains(ref.id);
        case EntityKind::EmployeeAssignment:
            return model.employee_assignments.contains(ref.id);
        case EntityKind::Activity:
            return model.activities.contains(ref.id);
        case EntityKind::Capability:
            return model.capabilities.contains(ref.id);
        case EntityKind::Requirement:
            return model.requirements.contains(ref.id);
        case EntityKind::Clarification:
            return model.clarifications.contains(ref.id);
        case EntityKind::Policy:
            return model.policies.contains(ref.id);
        case EntityKind::AuthorityBinding:
            return model.authority_bindings.contains(ref.id);
        case EntityKind::FinancialModel:
            return model.financial_model.has_value() && model.financial_model->id.value == ref.id;
        case EntityKind::Resource:
            return model.resources.contains(ref.id);
        case EntityKind::DataAsset:
            return model.data_assets.contains(ref.id);
    }
    return false;
}

[[nodiscard]] bool is_billing_capability_key(std::string_view key) noexcept {
    return key.find("billing") != std::string_view::npos;
}

} // namespace

ValidationReport validate_organisational_model(const OrganisationalModel& model) {
    ValidationReport report;

    // 1. Model & profile identity validation
    if (!core::is_valid_key_part(model.model_id.value) ||
        !core::is_valid_key_part(model.organisation_id.value)) {
        add_issue(
            report,
            ValidationSeverity::Error,
            "MODEL_INVALID_ID",
            EntityRef{EntityKind::Organisation, model.organisation_id.value},
            "Model ID and organisation ID must be valid non-empty identifiers"
        );
    }
    if (model.profile.organisation_id != model.organisation_id) {
        add_issue(
            report,
            ValidationSeverity::Error,
            "TENANT_MISMATCH",
            EntityRef{EntityKind::Organisation, model.profile.organisation_id.value},
            "OrganisationProfile organisation_id does not match OrganisationalModel organisation_id"
        );
    }
    if (model.profile.display_name.empty()) {
        add_issue(
            report,
            ValidationSeverity::Error,
            "PROFILE_EMPTY_NAME",
            EntityRef{EntityKind::Organisation, model.organisation_id.value},
            "OrganisationProfile display_name cannot be empty"
        );
    }

    // 2. Organisational units: tenant isolation, custom_kind, dangling parents, cycles
    for (const auto& [key, unit] : model.units) {
        if (unit.organisation_id != model.organisation_id) {
            add_issue(
                report,
                ValidationSeverity::Error,
                "TENANT_MISMATCH",
                EntityRef{EntityKind::Unit, key},
                "Unit belongs to a different organisation"
            );
        }
        if (unit.name.empty()) {
            add_issue(
                report,
                ValidationSeverity::Error,
                "UNIT_EMPTY_NAME",
                EntityRef{EntityKind::Unit, key},
                "Organisational unit name cannot be empty"
            );
        }
        if (unit.kind == UnitKind::Custom && unit.custom_kind.empty()) {
            add_issue(
                report,
                ValidationSeverity::Error,
                "UNIT_MISSING_CUSTOM_KIND",
                EntityRef{EntityKind::Unit, key},
                "Unit with UnitKind::Custom must provide custom_kind"
            );
        }
        if (unit.parent_unit_id.has_value()) {
            if (*unit.parent_unit_id == unit.id) {
                add_issue(
                    report,
                    ValidationSeverity::Error,
                    "UNIT_SELF_PARENT",
                    EntityRef{EntityKind::Unit, key},
                    "Unit cannot be its own parent"
                );
            } else if (!model.units.contains(unit.parent_unit_id->value)) {
                add_issue(
                    report,
                    ValidationSeverity::Error,
                    "UNIT_DANGLING_PARENT",
                    EntityRef{EntityKind::Unit, key},
                    "Unit parent_unit_id '" + unit.parent_unit_id->value + "' does not exist"
                );
            }
        }
        if (unit.branch_unit_id.has_value() && !model.units.contains(unit.branch_unit_id->value)) {
            add_issue(
                report,
                ValidationSeverity::Error,
                "UNIT_DANGLING_BRANCH",
                EntityRef{EntityKind::Unit, key},
                "Unit branch_unit_id '" + unit.branch_unit_id->value + "' does not exist"
            );
        }
    }

    // Detect cycles in unit hierarchy
    {
        std::unordered_map<std::string, VisitState> state;
        for (const auto& [id, unused_unit] : model.units) {
            (void)unused_unit;
            std::string cur = id;
            std::vector<std::string> path;
            while (!cur.empty()) {
                const auto it = model.units.find(cur);
                if (it == model.units.end()) {
                    break;
                }
                const auto st = state[cur];
                if (st == VisitState::Visiting) {
                    add_issue(
                        report,
                        ValidationSeverity::Error,
                        "UNIT_HIERARCHY_CYCLE",
                        EntityRef{EntityKind::Unit, cur},
                        "Cycle detected in organisational unit hierarchy"
                    );
                    break;
                }
                if (st == VisitState::Visited) {
                    break;
                }
                state[cur] = VisitState::Visiting;
                path.push_back(cur);
                cur = it->second.parent_unit_id.has_value() ? it->second.parent_unit_id->value : "";
            }
            for (const auto& p : path) {
                state[p] = VisitState::Visited;
            }
        }
    }

    // 3. Positions & employee assignments
    for (const auto& [key, pos] : model.positions) {
        if (pos.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Position, key}, "Position tenant mismatch");
        }
        if (!model.units.contains(pos.unit_id.value)) {
            add_issue(report, ValidationSeverity::Error, "POSITION_DANGLING_UNIT",
                      EntityRef{EntityKind::Position, key},
                      "Position references unknown unit '" + pos.unit_id.value + "'");
        }
        if (pos.reports_to_position_id.has_value() &&
            !model.positions.contains(pos.reports_to_position_id->value)) {
            add_issue(report, ValidationSeverity::Error, "POSITION_DANGLING_MANAGER",
                      EntityRef{EntityKind::Position, key},
                      "Position reports_to_position_id does not exist");
        }
    }

    for (const auto& [key, asn] : model.employee_assignments) {
        if (asn.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::EmployeeAssignment, key},
                      "Employee assignment tenant mismatch");
        }
        if (!model.positions.contains(asn.position_id.value)) {
            add_issue(report, ValidationSeverity::Error, "ASSIGNMENT_DANGLING_POSITION",
                      EntityRef{EntityKind::EmployeeAssignment, key},
                      "Assignment references unknown position '" + asn.position_id.value + "'");
        }
        if (!model.units.contains(asn.unit_id.value)) {
            add_issue(report, ValidationSeverity::Error, "ASSIGNMENT_DANGLING_UNIT",
                      EntityRef{EntityKind::EmployeeAssignment, key},
                      "Assignment references unknown unit '" + asn.unit_id.value + "'");
        }
    }

    // 4. Capabilities: classification, provenance, dependencies, cycles
    for (const auto& [key, cap] : model.capabilities) {
        if (cap.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Capability, key}, "Capability tenant mismatch");
        }
        if (cap.key.empty() || cap.name.empty()) {
            add_issue(report, ValidationSeverity::Error, "CAPABILITY_EMPTY_FIELD",
                      EntityRef{EntityKind::Capability, key},
                      "Capability key and name must be non-empty");
        }

        // Prevent AI-suggested capabilities from masquerading as confirmed requirements.
        if (cap.origin == InformationOrigin::AiSuggested &&
            cap.status == CapabilityStatus::RequiredConfirmed) {
            add_issue(report, ValidationSeverity::Error, "CAPABILITY_UNAPPROVED_AI_CONFIRMATION",
                      EntityRef{EntityKind::Capability, key},
                      "AI-suggested capability cannot be marked RequiredConfirmed without human confirmation");
        }
        // AI-suggested exclusions must remain visibly unconfirmed until an authorised human confirms them.
        if (cap.origin == InformationOrigin::AiSuggested &&
            cap.status == CapabilityStatus::ExplicitlyExcluded) {
            ++report.unconfirmed_capability_count;
            add_issue(report, ValidationSeverity::Warning, "CAPABILITY_EXCLUSION_UNCONFIRMED",
                      EntityRef{EntityKind::Capability, key},
                      "AI-suggested exclusion of '" + cap.key +
                          "' awaits authorised human confirmation");
        }

        if (cap.status == CapabilityStatus::RequiredUnconfirmed) {
            ++report.unconfirmed_capability_count;
            add_issue(report, ValidationSeverity::Warning, "CAPABILITY_UNCONFIRMED",
                      EntityRef{EntityKind::Capability, key},
                      "Capability '" + cap.key + "' is required but unconfirmed");
        } else if (cap.status == CapabilityStatus::Undetermined) {
            ++report.undetermined_capability_count;
            add_issue(report, ValidationSeverity::Warning, "CAPABILITY_UNDETERMINED",
                      EntityRef{EntityKind::Capability, key},
                      "Capability '" + cap.key + "' remains undetermined");
        } else if (cap.status == CapabilityStatus::SupportedNotImplemented) {
            ++report.unimplemented_required_count;
            add_issue(report, ValidationSeverity::Warning, "CAPABILITY_NOT_IMPLEMENTED",
                      EntityRef{EntityKind::Capability, key},
                      "Capability '" + cap.key + "' is not yet implemented");
        } else if (cap.status == CapabilityStatus::RequiredConfirmed && !cap.implementation_available) {
            ++report.unimplemented_required_count;
            add_issue(report, ValidationSeverity::Warning, "CAPABILITY_IMPLEMENTATION_GAP",
                      EntityRef{EntityKind::Capability, key},
                      "RequiredConfirmed capability '" + cap.key + "' has implementation_available=false");
        }

        for (const auto& dep_id : cap.depends_on) {
            if (dep_id == cap.id) {
                add_issue(report, ValidationSeverity::Error, "CAPABILITY_SELF_DEP",
                          EntityRef{EntityKind::Capability, key},
                          "Capability cannot depend on itself");
                continue;
            }
            const auto dep_it = model.capabilities.find(dep_id.value);
            if (dep_it == model.capabilities.end()) {
                add_issue(report, ValidationSeverity::Error, "CAPABILITY_DANGLING_DEP",
                          EntityRef{EntityKind::Capability, key},
                          "Capability depends on unknown capability '" + dep_id.value + "'");
                continue;
            }
            if (cap.status == CapabilityStatus::RequiredConfirmed &&
                dep_it->second.status == CapabilityStatus::ExplicitlyExcluded) {
                add_issue(report, ValidationSeverity::Error, "CAPABILITY_EXCLUDED_DEP",
                          EntityRef{EntityKind::Capability, key},
                          "RequiredConfirmed capability '" + cap.key +
                              "' cannot depend on ExplicitlyExcluded capability '" +
                              dep_it->second.key + "'");
            }
        }
    }

    // Detect cycles in capability dependencies
    {
        std::unordered_map<std::string, VisitState> visit;
        const auto dfs = [&](const auto& self, const std::string& cap_id) -> void {
            const auto it = model.capabilities.find(cap_id);
            if (it == model.capabilities.end()) {
                return;
            }
            const auto st = visit[cap_id];
            if (st == VisitState::Visiting) {
                add_issue(report, ValidationSeverity::Error, "CAPABILITY_DEP_CYCLE",
                          EntityRef{EntityKind::Capability, cap_id},
                          "Cycle detected in capability dependencies");
                return;
            }
            if (st == VisitState::Visited) {
                return;
            }
            visit[cap_id] = VisitState::Visiting;
            for (const auto& dep : it->second.depends_on) {
                self(self, dep.value);
            }
            visit[cap_id] = VisitState::Visited;
        };
        for (const auto& [id, unused_cap] : model.capabilities) {
            (void)unused_cap;
            if (visit[id] == VisitState::Unvisited) {
                dfs(dfs, id);
            }
        }
    }

    // 5. Activities
    for (const auto& [key, act] : model.activities) {
        if (act.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Activity, key}, "Activity tenant mismatch");
        }
        if (!model.units.contains(act.owning_unit_id.value)) {
            add_issue(report, ValidationSeverity::Error, "ACTIVITY_DANGLING_UNIT",
                      EntityRef{EntityKind::Activity, key},
                      "Activity references unknown owning unit '" + act.owning_unit_id.value + "'");
        }
        for (const auto& cap_id : act.required_capabilities) {
            const auto cap_it = model.capabilities.find(cap_id.value);
            if (cap_it == model.capabilities.end()) {
                add_issue(report, ValidationSeverity::Error, "ACTIVITY_DANGLING_CAPABILITY",
                          EntityRef{EntityKind::Activity, key},
                          "Activity references unknown capability '" + cap_id.value + "'");
            } else if (act.is_core_operation &&
                       cap_it->second.status == CapabilityStatus::ExplicitlyExcluded) {
                add_issue(report, ValidationSeverity::Error, "ACTIVITY_USES_EXCLUDED_CAPABILITY",
                          EntityRef{EntityKind::Activity, key},
                          "Core activity depends on ExplicitlyExcluded capability '" +
                              cap_it->second.key + "'");
            }
        }
    }

    // 6. Requirements & clarifications
    for (const auto& [key, req] : model.requirements) {
        if (req.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Requirement, key}, "Requirement tenant mismatch");
        }
        if (req.origin == InformationOrigin::AiSuggested &&
            req.confirmation_status == CapabilityStatus::RequiredConfirmed) {
            add_issue(report, ValidationSeverity::Error, "REQUIREMENT_UNAPPROVED_AI_CONFIRMATION",
                      EntityRef{EntityKind::Requirement, key},
                      "AI-suggested requirement cannot be RequiredConfirmed without human confirmation");
        }
        if (req.mapped_capability_id.has_value() &&
            !model.capabilities.contains(req.mapped_capability_id->value)) {
            add_issue(report, ValidationSeverity::Error, "REQUIREMENT_DANGLING_CAPABILITY",
                      EntityRef{EntityKind::Requirement, key},
                      "Requirement maps to unknown capability");
        }
    }

    for (const auto& [key, clar] : model.clarifications) {
        if (clar.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Clarification, key}, "Clarification tenant mismatch");
        }
        if (!clar.resolved) {
            ++report.open_clarification_count;
            add_issue(report, ValidationSeverity::Warning, "CLARIFICATION_OPEN",
                      EntityRef{EntityKind::Clarification, key},
                      "Unresolved clarification question: " + clar.question);
        }
        if (clar.related_requirement_id.has_value() &&
            !model.requirements.contains(clar.related_requirement_id->value)) {
            add_issue(report, ValidationSeverity::Error, "CLARIFICATION_DANGLING_REQ",
                      EntityRef{EntityKind::Clarification, key},
                      "Clarification references unknown requirement");
        }
        if (clar.related_capability_id.has_value() &&
            !model.capabilities.contains(clar.related_capability_id->value)) {
            add_issue(report, ValidationSeverity::Error, "CLARIFICATION_DANGLING_CAP",
                      EntityRef{EntityKind::Clarification, key},
                      "Clarification references unknown capability");
        }
    }

    // 7. Authority bindings
    for (const auto& [key, binding] : model.authority_bindings) {
        if (binding.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::AuthorityBinding, key},
                      "Authority binding tenant mismatch");
        }
        if (binding.position_id.has_value() &&
            !model.positions.contains(binding.position_id->value)) {
            add_issue(report, ValidationSeverity::Error, "AUTHORITY_DANGLING_POSITION",
                      EntityRef{EntityKind::AuthorityBinding, key},
                      "Authority binding references unknown position");
        }
        if (binding.unit_id.has_value() && !model.units.contains(binding.unit_id->value)) {
            add_issue(report, ValidationSeverity::Error, "AUTHORITY_DANGLING_UNIT",
                      EntityRef{EntityKind::AuthorityBinding, key},
                      "Authority binding references unknown unit");
        }
        for (const core::Permission p : binding.governed_permissions) {
            if (core::requires_human_authority(p) && !binding.requires_human_holder) {
                add_issue(report, ValidationSeverity::Error, "AUTHORITY_NON_HUMAN_FORBIDDEN",
                          EntityRef{EntityKind::AuthorityBinding, key},
                          "Human-authority permission '" + std::string{core::to_string(p)} +
                              "' requires requires_human_holder=true");
            }
        }
    }

    // 8. Financial operating model consistency
    if (model.financial_model.has_value()) {
        const auto& fm = *model.financial_model;
        if (fm.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::FinancialModel, fm.id.value},
                      "Financial model tenant mismatch");
        }
        if (!fm.human_approval_required_for_payments) {
            add_issue(report, ValidationSeverity::Error, "FINANCE_HUMAN_APPROVAL_REQUIRED",
                      EntityRef{EntityKind::FinancialModel, fm.id.value},
                      "human_approval_required_for_payments must remain true");
        }
        for (const auto& [cap_key, cap] : model.capabilities) {
            if (!is_billing_capability_key(cap.key)) {
                continue;
            }
            if (fm.billing_required && cap.status == CapabilityStatus::ExplicitlyExcluded) {
                add_issue(report, ValidationSeverity::Error, "FINANCE_BILLING_CONFLICT",
                          EntityRef{EntityKind::Capability, cap_key},
                          "Billing is required by financial model but billing capability '" +
                              cap.key + "' is ExplicitlyExcluded");
            }
            if (!fm.billing_required && cap.status == CapabilityStatus::RequiredConfirmed) {
                add_issue(report, ValidationSeverity::Warning, "FINANCE_BILLING_MISMATCH",
                          EntityRef{EntityKind::Capability, cap_key},
                          "Financial model indicates billing_required=false while capability '" +
                              cap.key + "' is RequiredConfirmed");
            }
        }
    }

    // 9. Policies, resources, data assets, and cross-entity relationships
    for (const auto& [key, policy] : model.policies) {
        if (policy.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Policy, key}, "Policy tenant mismatch");
        }
    }

    for (const auto& [key, res] : model.resources) {
        if (res.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Resource, key}, "Resource tenant mismatch");
        }
        if (res.quantity < 0) {
            add_issue(report, ValidationSeverity::Error, "RESOURCE_NEGATIVE_QTY",
                      EntityRef{EntityKind::Resource, key}, "Resource quantity cannot be negative");
        }
        if (res.custodian_unit_id.has_value() &&
            !model.units.contains(res.custodian_unit_id->value)) {
            add_issue(report, ValidationSeverity::Error, "RESOURCE_DANGLING_UNIT",
                      EntityRef{EntityKind::Resource, key},
                      "Resource references unknown custodian unit");
        }
    }

    for (const auto& [key, asset] : model.data_assets) {
        if (asset.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::DataAsset, key}, "Data asset tenant mismatch");
        }
        if (!model.units.contains(asset.owner_unit_id.value)) {
            add_issue(report, ValidationSeverity::Error, "DATA_ASSET_DANGLING_OWNER",
                      EntityRef{EntityKind::DataAsset, key},
                      "Data asset references unknown owner unit");
        }
        for (const auto& consumer : asset.consumer_unit_ids) {
            if (!model.units.contains(consumer.value)) {
                add_issue(report, ValidationSeverity::Error, "DATA_ASSET_DANGLING_CONSUMER",
                          EntityRef{EntityKind::DataAsset, key},
                          "Data asset references unknown consumer unit '" + consumer.value + "'");
            }
        }
    }

    for (const auto& [key, rel] : model.relationships) {
        if (rel.organisation_id != model.organisation_id) {
            add_issue(report, ValidationSeverity::Error, "TENANT_MISMATCH",
                      EntityRef{EntityKind::Organisation, key}, "Relationship tenant mismatch");
        }
        if (!entity_exists(model, rel.source)) {
            add_issue(report, ValidationSeverity::Error, "REL_DANGLING_SOURCE",
                      rel.source,
                      "Relationship '" + key + "' source entity does not exist");
        }
        if (!entity_exists(model, rel.target)) {
            add_issue(report, ValidationSeverity::Error, "REL_DANGLING_TARGET",
                      rel.target,
                      "Relationship '" + key + "' target entity does not exist");
        }
    }

    return report;
}

} // namespace mindweave::org_model
