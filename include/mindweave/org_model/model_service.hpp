#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/entities.hpp"
#include "mindweave/org_model/integration.hpp"
#include "mindweave/org_model/storage.hpp"
#include "mindweave/org_model/validation.hpp"

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace mindweave::org_model {

// Application service coordinating OrganisationalModel mutations, deterministic validation,
// versioning, optimistic concurrency, storage persistence, and Universal Core RBAC/Audit.
// Does NOT duplicate identity, permission, configuration, or audit systems.
class OrganisationalModelService final : public IOrganisationUnderstandingConsumer {
public:
    OrganisationalModelService(
        core::UniversalCore& core,
        IOrganisationalModelStore& store
    );

    OrganisationalModelService(const OrganisationalModelService&) = delete;
    OrganisationalModelService& operator=(const OrganisationalModelService&) = delete;
    OrganisationalModelService(OrganisationalModelService&&) = delete;
    OrganisationalModelService& operator=(OrganisationalModelService&&) = delete;

    core::VoidResult create_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        ModelId model_id,
        OrganisationProfile profile
    );

    core::Result<OrganisationalModel> get_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

    core::Result<ValidationReport> validate_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

    core::Result<CapabilityReadinessSummary> readiness_summary(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

    core::Result<std::vector<ModelVersionNumber>> list_versions(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

    core::Result<OrganisationalModel> get_version(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        ModelVersionNumber version
    ) const;

    core::Result<std::string> export_json(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

    // Entity mutations (all require OrganisationConfigure and verify tenant boundary).
    core::VoidResult set_organisation_attribute(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string key,
        AttributeValue value
    );

    core::VoidResult upsert_unit(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        OrganisationalUnit unit
    );

    core::VoidResult upsert_position(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        PositionDefinition position
    );

    core::VoidResult assign_employee_position(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        EmployeeAssignment assignment
    );

    core::VoidResult upsert_activity(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        ActivityDefinition activity
    );

    core::VoidResult upsert_capability(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        CapabilityEntry capability
    );

    core::VoidResult upsert_requirement(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        RequirementEntry requirement
    );

    core::VoidResult add_clarification(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        ClarificationRequest clarification
    );

    core::VoidResult resolve_clarification(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const ClarificationId& clarification_id,
        std::string answer
    );

    // Human-only confirmation of unconfirmed capabilities / requirements.
    core::VoidResult confirm_capability_status(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const CapabilityId& capability_id,
        CapabilityStatus new_status,
        std::string rationale
    );

    core::VoidResult upsert_policy(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        PolicyRule policy
    );

    core::VoidResult upsert_authority_binding(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        AuthorityBinding binding
    );

    core::VoidResult set_financial_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        FinancialOperatingModel financial_model
    );

    core::VoidResult upsert_relationship(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        EntityRelationship relationship
    );

    core::VoidResult upsert_resource(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        ResourceAsset resource
    );

    core::VoidResult upsert_data_asset(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        DataAssetOwnership data_asset
    );

    // Submits AI-generated suggestions explicitly marked AiSuggested and unconfirmed.
    // Cannot confirm requirements or approve the model.
    core::VoidResult submit_ai_proposal(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const ModelProposal& proposal
    );

    // IOrganisationUnderstandingConsumer (records via explicit actor-checked submit_ai_proposal).
    core::VoidResult apply_proposal(const ModelProposal& proposal) override;

    // Human-only activation approval (requires AuthorityGrant + clean validation report).
    core::VoidResult approve_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    );

private:
    core::VoidResult require_auth(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        core::Permission permission,
        std::string_view target
    ) const;

    core::VoidResult mutate_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& change_type,
        const std::string& entity_id,
        const std::string& summary,
        InformationOrigin origin,
        const std::function<core::VoidResult(OrganisationalModel&)>& mutator
    );

    core::UniversalCore& core_;
    IOrganisationalModelStore& store_;
    mutable std::mutex service_mutex_;
};

} // namespace mindweave::org_model
