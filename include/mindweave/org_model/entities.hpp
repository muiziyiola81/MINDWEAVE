#pragma once

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mindweave::org_model {

// 1. Organisation identity and foundational information
struct OrganisationProfile {
    core::OrganisationId organisation_id;
    std::string legal_name;
    std::string display_name;
    std::string purpose;
    std::string operating_model_summary;
    std::string primary_jurisdiction;
    InformationOrigin origin{InformationOrigin::OrganisationDeclared};
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 2 & 3. Generic organisational structure (departments, divisions, faculties, branches, campuses, labs)
struct OrganisationalUnit {
    UnitId id;
    core::OrganisationId organisation_id;
    std::optional<UnitId> parent_unit_id;
    std::optional<UnitId> branch_unit_id;
    UnitKind kind{UnitKind::Department};
    std::string custom_kind;
    std::string name;
    std::string description;
    std::string location;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 4. Positions, responsibilities and assignments linked to existing core::AccountId (no duplicate identity system)
struct PositionDefinition {
    PositionId id;
    core::OrganisationId organisation_id;
    UnitId unit_id;
    std::string title;
    std::vector<std::string> responsibilities;
    std::optional<PositionId> reports_to_position_id;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

struct EmployeeAssignment {
    core::AccountId account_id;
    core::OrganisationId organisation_id;
    PositionId position_id;
    UnitId unit_id;
    bool primary{true};
    bool active{true};
    std::vector<std::string> specific_responsibilities;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 5. Activities, operations and services
struct ActivityDefinition {
    ActivityId id;
    core::OrganisationId organisation_id;
    UnitId owning_unit_id;
    std::string name;
    std::string description;
    bool is_core_operation{true};
    std::vector<CapabilityId> required_capabilities;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 6. Organisational capabilities (6-state classification + provenance)
struct CapabilityEntry {
    CapabilityId id;
    core::OrganisationId organisation_id;
    std::string key;
    std::string name;
    std::string description;
    CapabilityStatus status{CapabilityStatus::Undetermined};
    InformationOrigin origin{InformationOrigin::Unconfirmed};
    bool implementation_available{false};
    std::vector<CapabilityId> depends_on;
    std::string rationale;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 7. Requirements, operational needs, and clarification requests
struct RequirementEntry {
    RequirementId id;
    core::OrganisationId organisation_id;
    std::string title;
    std::string description;
    CapabilityStatus confirmation_status{CapabilityStatus::RequiredUnconfirmed};
    InformationOrigin origin{InformationOrigin::OrganisationDeclared};
    bool mandatory{false};
    std::optional<CapabilityId> mapped_capability_id;
    std::string evidence_or_source;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

struct ClarificationRequest {
    ClarificationId id;
    core::OrganisationId organisation_id;
    std::string question;
    std::string context;
    std::optional<RequirementId> related_requirement_id;
    std::optional<CapabilityId> related_capability_id;
    InformationOrigin asked_by_origin{InformationOrigin::SystemDerived};
    bool resolved{false};
    std::string answer;
    std::optional<core::AccountId> resolved_by;
    std::optional<core::Timestamp> resolved_at;
    core::RecordMetadata metadata;
};

// 8. Policies, rules and constraints
struct PolicyRule {
    PolicyId id;
    core::OrganisationId organisation_id;
    std::string name;
    std::string description;
    PolicyEnforcement enforcement{PolicyEnforcement::Mandatory};
    std::string scope_summary;
    std::string constraint_expression;
    InformationOrigin origin{InformationOrigin::OrganisationDeclared};
    ApprovalStatus approval_status{ApprovalStatus::Draft};
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 9. Authority bindings referencing existing core::RoleId and core::Permission (no duplicate RBAC)
struct AuthorityBinding {
    AuthorityBindingId id;
    core::OrganisationId organisation_id;
    core::RoleId role_id;
    std::optional<PositionId> position_id;
    std::optional<UnitId> unit_id;
    std::set<core::Permission> governed_permissions;
    bool requires_human_holder{true};
    std::string delegation_limit;
    std::string notes;
    core::RecordMetadata metadata;
};

// 10. Financial operating model (data-driven, never assumes billing is universally required)
struct FinancialOperatingModel {
    FinancialModelId id;
    core::OrganisationId organisation_id;
    FinancialMode mode{FinancialMode::Mixed};
    std::string custom_mode_label;
    std::string currency_code;
    bool billing_required{false};
    bool payment_processing_required{false};
    bool insurance_claims_required{false};
    bool accepts_grants_or_donations{false};
    bool departmental_budgets_required{false};
    bool payroll_required{false};
    // Consequential payments always require authorised human approval per MINDWEAVE rules.
    bool human_approval_required_for_payments{true};
    std::vector<std::string> funding_sources;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 11. Typed cross-entity relationships and dependencies
struct EntityRelationship {
    RelationshipId id;
    core::OrganisationId organisation_id;
    EntityRef source;
    EntityRef target;
    RelationshipKind kind{RelationshipKind::DependsOn};
    std::string custom_label;
    std::string description;
    InformationOrigin origin{InformationOrigin::OrganisationDeclared};
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 12. Organisational resources and assets
struct ResourceAsset {
    ResourceId id;
    core::OrganisationId organisation_id;
    std::string name;
    std::string category;
    std::optional<UnitId> custodian_unit_id;
    std::optional<core::AccountId> custodian_account_id;
    std::int64_t quantity{1};
    std::string status{"available"};
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 13. Data ownership and information relationships
struct DataAssetOwnership {
    DatasetId id;
    core::OrganisationId organisation_id;
    std::string name;
    std::string classification;
    UnitId owner_unit_id;
    std::optional<core::AccountId> steward_account_id;
    std::vector<UnitId> consumer_unit_ids;
    bool contains_sensitive_data{false};
    std::string retention_policy;
    AttributeMap attributes;
    core::RecordMetadata metadata;
};

// 14. Change history and model versioning
struct ModelChangeRecord {
    ModelVersionNumber version{0};
    core::Timestamp timestamp{};
    std::optional<core::AccountId> actor_account_id;
    std::string change_type;
    std::string entity_id;
    std::string summary;
    InformationOrigin origin{InformationOrigin::OrganisationDeclared};
};

// Complete versioned aggregate for a single organisation/tenant.
struct OrganisationalModel {
    ModelId model_id;
    core::OrganisationId organisation_id;
    ModelVersionNumber version{1};
    ApprovalStatus approval_status{ApprovalStatus::Draft};
    std::optional<core::AccountId> approved_by;
    std::optional<core::Timestamp> approved_at;

    OrganisationProfile profile;
    std::map<std::string, OrganisationalUnit> units;
    std::map<std::string, PositionDefinition> positions;
    std::map<std::string, EmployeeAssignment> employee_assignments;
    std::map<std::string, ActivityDefinition> activities;
    std::map<std::string, CapabilityEntry> capabilities;
    std::map<std::string, RequirementEntry> requirements;
    std::map<std::string, ClarificationRequest> clarifications;
    std::map<std::string, PolicyRule> policies;
    std::map<std::string, AuthorityBinding> authority_bindings;
    std::optional<FinancialOperatingModel> financial_model;
    std::map<std::string, EntityRelationship> relationships;
    std::map<std::string, ResourceAsset> resources;
    std::map<std::string, DataAssetOwnership> data_assets;

    std::vector<ModelChangeRecord> history;
};

} // namespace mindweave::org_model
