#include "mindweave/org_model/model_service.hpp"

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/service_bus.hpp"

#include <utility>

namespace mindweave::org_model {

OrganisationalModelService::OrganisationalModelService(
    core::UniversalCore& core,
    IOrganisationalModelStore& store
)
    : core_(core)
    , store_(store) {}

core::VoidResult OrganisationalModelService::require_auth(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    core::Permission permission,
    std::string_view target
) const {
    const auto decision = core_.authorize(organisation_id, actor_account_id, permission, target);
    if (decision == core::AccessDecision::Allowed) {
        return core::VoidResult::ok(core::Unit{});
    }
    return core::VoidResult::err(
        core::access_decision_to_error_code(decision),
        "Access denied (" + std::string{core::to_string(decision)} + ") for " +
            std::string{core::to_string(permission)}
    );
}

core::VoidResult OrganisationalModelService::create_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    ModelId model_id,
    OrganisationProfile profile
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, model_id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(model_id.value) || profile.display_name.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument,
            "Model ID and profile display_name are required"
        );
    }

    profile.organisation_id = organisation_id;
    profile.metadata = core::RecordMetadata{.version = 1, .updated_at = core::now_utc()};

    std::lock_guard lock(service_mutex_);
    OrganisationalModel model;
    model.model_id = std::move(model_id);
    model.organisation_id = organisation_id;
    model.version = 1;
    model.approval_status = ApprovalStatus::Draft;
    model.profile = std::move(profile);
    model.history.push_back(ModelChangeRecord{
        .version = 1,
        .timestamp = core::now_utc(),
        .actor_account_id = actor_account_id,
        .change_type = "model.created",
        .entity_id = model.model_id.value,
        .summary = "Created initial organisational model",
        .origin = model.profile.origin,
    });

    return store_.save_model(model, 0U);
}

core::Result<OrganisationalModel> OrganisationalModelService::get_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::RecordsRead, organisation_id.value
        ); !auth) {
        return core::Result<OrganisationalModel>::err(auth.error());
    }
    std::lock_guard lock(service_mutex_);
    return store_.load_model(organisation_id);
}

core::Result<ValidationReport> OrganisationalModelService::validate_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    auto loaded = get_model(organisation_id, actor_account_id);
    if (!loaded) {
        return core::Result<ValidationReport>::err(loaded.error());
    }
    return core::Result<ValidationReport>::ok(validate_organisational_model(loaded.value()));
}

core::Result<CapabilityReadinessSummary> OrganisationalModelService::readiness_summary(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    auto loaded = get_model(organisation_id, actor_account_id);
    if (!loaded) {
        return core::Result<CapabilityReadinessSummary>::err(loaded.error());
    }
    return core::Result<CapabilityReadinessSummary>::ok(summarize_capability_readiness(loaded.value()));
}

core::Result<std::vector<ModelVersionNumber>> OrganisationalModelService::list_versions(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::RecordsRead, organisation_id.value
        ); !auth) {
        return core::Result<std::vector<ModelVersionNumber>>::err(auth.error());
    }
    std::lock_guard lock(service_mutex_);
    return core::Result<std::vector<ModelVersionNumber>>::ok(store_.list_versions(organisation_id));
}

core::Result<OrganisationalModel> OrganisationalModelService::get_version(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    ModelVersionNumber version
) const {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::RecordsRead, std::to_string(version)
        ); !auth) {
        return core::Result<OrganisationalModel>::err(auth.error());
    }
    std::lock_guard lock(service_mutex_);
    return store_.load_version(organisation_id, version);
}

core::Result<std::string> OrganisationalModelService::export_json(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    auto loaded = get_model(organisation_id, actor_account_id);
    if (!loaded) {
        return core::Result<std::string>::err(loaded.error());
    }
    return core::Result<std::string>::ok(export_model_json(loaded.value()));
}

core::VoidResult OrganisationalModelService::mutate_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& change_type,
    const std::string& entity_id,
    const std::string& summary,
    InformationOrigin origin,
    const std::function<core::VoidResult(OrganisationalModel&)>& mutator
) {
    std::lock_guard lock(service_mutex_);
    auto loaded = store_.load_model(organisation_id);
    if (!loaded) {
        return core::VoidResult::err(loaded.error());
    }

    OrganisationalModel model = std::move(loaded).value();
    const ModelVersionNumber expected_version = model.version;

    if (auto mres = mutator(model); !mres) {
        return mres;
    }

    ++model.version;
    // Structural mutations invalidate prior approval so changes require fresh human review.
    if (change_type != "model.approved") {
        if (model.approval_status == ApprovalStatus::Approved) {
            model.approval_status = ApprovalStatus::PendingHumanReview;
            model.approved_by = std::nullopt;
            model.approved_at = std::nullopt;
        }
    }

    model.history.push_back(ModelChangeRecord{
        .version = model.version,
        .timestamp = core::now_utc(),
        .actor_account_id = actor_account_id,
        .change_type = change_type,
        .entity_id = entity_id,
        .summary = summary,
        .origin = origin,
    });

    return store_.save_model(model, expected_version);
}

core::VoidResult OrganisationalModelService::set_organisation_attribute(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string key,
    AttributeValue value
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, key
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(key)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Invalid attribute key");
    }
    return mutate_model(
        organisation_id, actor_account_id, "profile.attribute_set", key,
        "Updated organisation attribute '" + key + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            m.profile.attributes.insert_or_assign(key, value);
            ++m.profile.metadata.version;
            m.profile.metadata.updated_at = core::now_utc();
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_unit(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    OrganisationalUnit unit
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, unit.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(unit.id.value) || unit.name.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Unit ID and name required");
    }
    if (unit.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Unit tenant mismatch");
    }
    const std::string id_str = unit.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "unit.upserted", id_str,
        "Upserted unit '" + unit.name + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            if (unit.parent_unit_id.has_value() && unit.parent_unit_id->value == id_str) {
                return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Unit cannot parent itself");
            }
            if (unit.parent_unit_id.has_value() && !m.units.contains(unit.parent_unit_id->value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Parent unit does not exist");
            }
            unit.metadata.updated_at = core::now_utc();
            if (const auto it = m.units.find(id_str); it != m.units.end()) {
                unit.metadata.version = it->second.metadata.version + 1U;
            }
            m.units.insert_or_assign(id_str, unit);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_position(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    PositionDefinition position
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, position.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(position.id.value) || position.title.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Position ID and title required");
    }
    if (position.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Position tenant mismatch");
    }
    const std::string id_str = position.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "position.upserted", id_str,
        "Upserted position '" + position.title + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            if (!m.units.contains(position.unit_id.value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Position unit does not exist");
            }
            position.metadata.updated_at = core::now_utc();
            if (const auto it = m.positions.find(id_str); it != m.positions.end()) {
                position.metadata.version = it->second.metadata.version + 1U;
            }
            m.positions.insert_or_assign(id_str, position);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::assign_employee_position(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    EmployeeAssignment assignment
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            assignment.account_id.value
        ); !auth) {
        return auth;
    }
    if (assignment.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Assignment tenant mismatch");
    }
    // Verify employee exists in Universal Core IdentityRegistry (no duplicate identity store).
    if (!core_.identities().find_account(organisation_id, assignment.account_id).has_value()) {
        return core::VoidResult::err(
            core::ErrorCode::NotFound,
            "Employee account not found in Universal Core IdentityRegistry"
        );
    }
    const std::string key = assignment.account_id.value + ":" + assignment.position_id.value;
    return mutate_model(
        organisation_id, actor_account_id, "employee.assigned", key,
        "Assigned employee to position '" + assignment.position_id.value + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            if (!m.positions.contains(assignment.position_id.value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Position does not exist");
            }
            if (!m.units.contains(assignment.unit_id.value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Unit does not exist");
            }
            assignment.metadata.updated_at = core::now_utc();
            if (const auto it = m.employee_assignments.find(key); it != m.employee_assignments.end()) {
                assignment.metadata.version = it->second.metadata.version + 1U;
            }
            m.employee_assignments.insert_or_assign(key, assignment);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_activity(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    ActivityDefinition activity
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, activity.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(activity.id.value) || activity.name.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Activity ID and name required");
    }
    if (activity.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Activity tenant mismatch");
    }
    const std::string id_str = activity.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "activity.upserted", id_str,
        "Upserted activity '" + activity.name + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            if (!m.units.contains(activity.owning_unit_id.value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Activity owning unit not found");
            }
            activity.metadata.updated_at = core::now_utc();
            if (const auto it = m.activities.find(id_str); it != m.activities.end()) {
                activity.metadata.version = it->second.metadata.version + 1U;
            }
            m.activities.insert_or_assign(id_str, activity);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_capability(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    CapabilityEntry capability
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, capability.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(capability.id.value) || capability.key.empty() ||
        capability.name.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Capability ID, key, and name required"
        );
    }
    if (capability.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Capability tenant mismatch");
    }
    if (capability.origin == InformationOrigin::AiSuggested &&
        capability.status == CapabilityStatus::RequiredConfirmed) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "AI-suggested capabilities cannot be directly set to RequiredConfirmed"
        );
    }
    const std::string id_str = capability.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "capability.upserted", id_str,
        "Upserted capability '" + capability.key + "' as " + std::string{to_string(capability.status)},
        capability.origin,
        [&](OrganisationalModel& m) -> core::VoidResult {
            capability.metadata.updated_at = core::now_utc();
            if (const auto it = m.capabilities.find(id_str); it != m.capabilities.end()) {
                capability.metadata.version = it->second.metadata.version + 1U;
            }
            m.capabilities.insert_or_assign(id_str, capability);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_requirement(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    RequirementEntry requirement
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, requirement.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(requirement.id.value) || requirement.title.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Requirement ID and title required");
    }
    if (requirement.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Requirement tenant mismatch");
    }
    if (requirement.origin == InformationOrigin::AiSuggested &&
        requirement.confirmation_status == CapabilityStatus::RequiredConfirmed) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "AI-suggested requirements cannot be directly set to RequiredConfirmed"
        );
    }
    const std::string id_str = requirement.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "requirement.upserted", id_str,
        "Upserted requirement '" + requirement.title + "'",
        requirement.origin,
        [&](OrganisationalModel& m) -> core::VoidResult {
            requirement.metadata.updated_at = core::now_utc();
            if (const auto it = m.requirements.find(id_str); it != m.requirements.end()) {
                requirement.metadata.version = it->second.metadata.version + 1U;
            }
            m.requirements.insert_or_assign(id_str, requirement);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::add_clarification(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    ClarificationRequest clarification
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            clarification.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(clarification.id.value) || clarification.question.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Clarification ID and question required"
        );
    }
    if (clarification.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Clarification tenant mismatch"
        );
    }
    const std::string id_str = clarification.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "clarification.added", id_str,
        "Added clarification request",
        clarification.asked_by_origin,
        [&](OrganisationalModel& m) -> core::VoidResult {
            clarification.metadata.updated_at = core::now_utc();
            m.clarifications.insert_or_assign(id_str, clarification);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::resolve_clarification(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const ClarificationId& clarification_id,
    std::string answer
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            clarification_id.value
        ); !auth) {
        return auth;
    }
    if (answer.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Clarification answer required");
    }
    return mutate_model(
        organisation_id, actor_account_id, "clarification.resolved", clarification_id.value,
        "Resolved clarification request",
        InformationOrigin::HumanConfirmed,
        [&](OrganisationalModel& m) -> core::VoidResult {
            const auto it = m.clarifications.find(clarification_id.value);
            if (it == m.clarifications.end()) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Clarification not found");
            }
            it->second.resolved = true;
            it->second.answer = answer;
            it->second.resolved_by = actor_account_id;
            it->second.resolved_at = core::now_utc();
            ++it->second.metadata.version;
            it->second.metadata.updated_at = core::now_utc();
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::confirm_capability_status(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const CapabilityId& capability_id,
    CapabilityStatus new_status,
    std::string rationale
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            capability_id.value
        ); !auth) {
        return auth;
    }
    const auto account = core_.identities().find_account(organisation_id, actor_account_id);
    if (!account.has_value() || account->actor_kind != core::ActorKind::Human) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only verified human actors may confirm capability status"
        );
    }
    return mutate_model(
        organisation_id, actor_account_id, "capability.confirmed", capability_id.value,
        "Human confirmed capability status as " + std::string{to_string(new_status)},
        InformationOrigin::HumanConfirmed,
        [&](OrganisationalModel& m) -> core::VoidResult {
            const auto it = m.capabilities.find(capability_id.value);
            if (it == m.capabilities.end()) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Capability not found");
            }
            it->second.status = new_status;
            it->second.origin = InformationOrigin::HumanConfirmed;
            it->second.rationale = rationale;
            ++it->second.metadata.version;
            it->second.metadata.updated_at = core::now_utc();
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_policy(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    PolicyRule policy
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure, policy.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(policy.id.value) || policy.name.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Policy ID and name required");
    }
    if (policy.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Policy tenant mismatch");
    }
    const std::string id_str = policy.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "policy.upserted", id_str,
        "Upserted policy '" + policy.name + "'",
        policy.origin,
        [&](OrganisationalModel& m) -> core::VoidResult {
            policy.metadata.updated_at = core::now_utc();
            if (const auto it = m.policies.find(id_str); it != m.policies.end()) {
                policy.metadata.version = it->second.metadata.version + 1U;
            }
            m.policies.insert_or_assign(id_str, policy);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_authority_binding(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    AuthorityBinding binding
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::AuthorityGrant, binding.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(binding.id.value) || !core::is_valid_key_part(binding.role_id.value)) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Authority binding ID and role ID required"
        );
    }
    if (binding.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Authority binding tenant mismatch"
        );
    }
    if (!core_.access().find_role(organisation_id, binding.role_id).has_value()) {
        return core::VoidResult::err(
            core::ErrorCode::NotFound, "Referenced role not found in Universal Core AccessController"
        );
    }
    for (const core::Permission p : binding.governed_permissions) {
        if (core::requires_human_authority(p) && !binding.requires_human_holder) {
            return core::VoidResult::err(
                core::ErrorCode::HumanAuthorityRequired,
                "Human-authority permission cannot be bound with requires_human_holder=false"
            );
        }
    }
    const std::string id_str = binding.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "authority.bound", id_str,
        "Bound role '" + binding.role_id.value + "'",
        InformationOrigin::HumanConfirmed,
        [&](OrganisationalModel& m) -> core::VoidResult {
            binding.metadata.updated_at = core::now_utc();
            if (const auto it = m.authority_bindings.find(id_str); it != m.authority_bindings.end()) {
                binding.metadata.version = it->second.metadata.version + 1U;
            }
            m.authority_bindings.insert_or_assign(id_str, binding);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::set_financial_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    FinancialOperatingModel financial_model
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            financial_model.id.value
        ); !auth) {
        return auth;
    }
    if (financial_model.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Financial model tenant mismatch"
        );
    }
    if (!financial_model.human_approval_required_for_payments) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "human_approval_required_for_payments must be true"
        );
    }
    const std::string id_str = financial_model.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "financial_model.set", id_str,
        "Set financial operating model (" + std::string{to_string(financial_model.mode)} + ")",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            financial_model.metadata.updated_at = core::now_utc();
            if (m.financial_model.has_value()) {
                financial_model.metadata.version = m.financial_model->metadata.version + 1U;
            }
            m.financial_model = financial_model;
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_relationship(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    EntityRelationship relationship
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            relationship.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(relationship.id.value)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Relationship ID required");
    }
    if (relationship.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Relationship tenant mismatch"
        );
    }
    const std::string id_str = relationship.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "relationship.upserted", id_str,
        "Upserted relationship (" + std::string{to_string(relationship.kind)} + ")",
        relationship.origin,
        [&](OrganisationalModel& m) -> core::VoidResult {
            relationship.metadata.updated_at = core::now_utc();
            if (const auto it = m.relationships.find(id_str); it != m.relationships.end()) {
                relationship.metadata.version = it->second.metadata.version + 1U;
            }
            m.relationships.insert_or_assign(id_str, relationship);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_resource(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    ResourceAsset resource
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            resource.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(resource.id.value) || resource.name.empty() ||
        resource.quantity < 0) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Valid resource ID, name, and non-negative quantity required"
        );
    }
    if (resource.organisation_id != organisation_id) {
        return core::VoidResult::err(core::ErrorCode::CrossOrganisationDenied, "Resource tenant mismatch");
    }
    const std::string id_str = resource.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "resource.upserted", id_str,
        "Upserted resource '" + resource.name + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            resource.metadata.updated_at = core::now_utc();
            if (const auto it = m.resources.find(id_str); it != m.resources.end()) {
                resource.metadata.version = it->second.metadata.version + 1U;
            }
            m.resources.insert_or_assign(id_str, resource);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::upsert_data_asset(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    DataAssetOwnership data_asset
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            data_asset.id.value
        ); !auth) {
        return auth;
    }
    if (!core::is_valid_key_part(data_asset.id.value) || data_asset.name.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Data asset ID and name required"
        );
    }
    if (data_asset.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Data asset tenant mismatch"
        );
    }
    const std::string id_str = data_asset.id.value;
    return mutate_model(
        organisation_id, actor_account_id, "data_asset.upserted", id_str,
        "Upserted data asset '" + data_asset.name + "'",
        InformationOrigin::OrganisationDeclared,
        [&](OrganisationalModel& m) -> core::VoidResult {
            if (!m.units.contains(data_asset.owner_unit_id.value)) {
                return core::VoidResult::err(core::ErrorCode::NotFound, "Owner unit not found");
            }
            data_asset.metadata.updated_at = core::now_utc();
            if (const auto it = m.data_assets.find(id_str); it != m.data_assets.end()) {
                data_asset.metadata.version = it->second.metadata.version + 1U;
            }
            m.data_assets.insert_or_assign(id_str, data_asset);
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::submit_ai_proposal(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const ModelProposal& proposal
) {
    if (auto auth = require_auth(
            organisation_id, actor_account_id, core::Permission::RecordsWrite, organisation_id.value
        ); !auth) {
        return auth;
    }
    if (proposal.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "AI proposal tenant mismatch"
        );
    }
    return mutate_model(
        organisation_id, actor_account_id, "ai.proposal_submitted", organisation_id.value,
        "Recorded AI-suggested proposal for human review",
        InformationOrigin::AiSuggested,
        [&](OrganisationalModel& m) -> core::VoidResult {
            for (auto cap : proposal.suggested_capabilities) {
                cap.organisation_id = organisation_id;
                cap.origin = InformationOrigin::AiSuggested;
                // Preserve uncertainty: AI cannot directly confirm capabilities.
                if (cap.status == CapabilityStatus::RequiredConfirmed) {
                    cap.status = CapabilityStatus::RequiredUnconfirmed;
                }
                if (const auto existing = m.capabilities.find(cap.id.value);
                    existing != m.capabilities.end() &&
                    (existing->second.origin == InformationOrigin::HumanConfirmed ||
                     existing->second.origin == InformationOrigin::OrganisationDeclared)) {
                    // Never allow an AI suggestion to silently overwrite human-confirmed decisions.
                    continue;
                }
                cap.metadata.updated_at = core::now_utc();
                m.capabilities.insert_or_assign(cap.id.value, std::move(cap));
            }
            for (auto req : proposal.suggested_requirements) {
                req.organisation_id = organisation_id;
                req.origin = InformationOrigin::AiSuggested;
                if (req.confirmation_status == CapabilityStatus::RequiredConfirmed) {
                    req.confirmation_status = CapabilityStatus::RequiredUnconfirmed;
                }
                if (const auto existing = m.requirements.find(req.id.value);
                    existing != m.requirements.end() &&
                    (existing->second.origin == InformationOrigin::HumanConfirmed ||
                     existing->second.origin == InformationOrigin::OrganisationDeclared)) {
                    continue;
                }
                req.metadata.updated_at = core::now_utc();
                m.requirements.insert_or_assign(req.id.value, std::move(req));
            }
            for (auto clar : proposal.clarification_requests) {
                clar.organisation_id = organisation_id;
                clar.asked_by_origin = InformationOrigin::AiSuggested;
                if (const auto existing = m.clarifications.find(clar.id.value);
                    existing != m.clarifications.end() && existing->second.resolved) {
                    // Preserve already resolved human answers instead of resetting them on re-submission.
                    continue;
                }
                clar.resolved = false;
                clar.metadata.updated_at = core::now_utc();
                m.clarifications.insert_or_assign(clar.id.value, std::move(clar));
            }
            if (m.approval_status == ApprovalStatus::Draft) {
                m.approval_status = ApprovalStatus::PendingHumanReview;
            }
            return core::VoidResult::ok(core::Unit{});
        }
    );
}

core::VoidResult OrganisationalModelService::apply_proposal(const ModelProposal& proposal) {
    return submit_ai_proposal(proposal.organisation_id, proposal.proposing_actor_id, proposal);
}

core::VoidResult OrganisationalModelService::approve_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) {
    if (auto cfg_auth = require_auth(
            organisation_id, actor_account_id, core::Permission::OrganisationConfigure,
            organisation_id.value
        ); !cfg_auth) {
        return cfg_auth;
    }
    if (auto ag_auth = require_auth(
            organisation_id, actor_account_id, core::Permission::AuthorityGrant,
            organisation_id.value
        ); !ag_auth) {
        return ag_auth;
    }
    const auto account = core_.identities().find_account(organisation_id, actor_account_id);
    if (!account.has_value() || account->actor_kind != core::ActorKind::Human) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only verified human actors may approve an organisational model"
        );
    }

    auto res = mutate_model(
        organisation_id, actor_account_id, "model.approved", organisation_id.value,
        "Authorised human approved organisational model for activation",
        InformationOrigin::HumanConfirmed,
        [&](OrganisationalModel& m) -> core::VoidResult {
            const auto report = validate_organisational_model(m);
            if (!report.valid) {
                return core::VoidResult::err(
                    core::ErrorCode::InvalidStateTransition,
                    "Model failed validation with " + std::to_string(report.error_count) + " error(s)"
                );
            }
            m.approval_status = ApprovalStatus::Approved;
            m.approved_by = actor_account_id;
            m.approved_at = core::now_utc();
            return core::VoidResult::ok(core::Unit{});
        }
    );

    if (res) {
        (void)core_.enqueue_service_event(core::ServiceMessage{
            .id = {},
            .correlation_id = {},
            .source_service = core::ServiceId{"core.identity"},
            .target_service = {},
            .organisation_id = organisation_id,
            .actor_account_id = actor_account_id,
            .topic = "org_model.approved",
            .payload = organisation_id.value,
            .timestamp = {},
        });
    }
    return res;
}

} // namespace mindweave::org_model
