#pragma once

#include "mindweave/core/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>

namespace mindweave::org_model {

struct ModelTag {};
struct UnitTag {};
struct PositionTag {};
struct ActivityTag {};
struct CapabilityTag {};
struct RequirementTag {};
struct ClarificationTag {};
struct PolicyTag {};
struct ResourceTag {};
struct DatasetTag {};
struct RelationshipTag {};
struct FinancialModelTag {};
struct AuthorityBindingTag {};

using ModelId = core::StrongId<ModelTag>;
using UnitId = core::StrongId<UnitTag>;
using PositionId = core::StrongId<PositionTag>;
using ActivityId = core::StrongId<ActivityTag>;
using CapabilityId = core::StrongId<CapabilityTag>;
using RequirementId = core::StrongId<RequirementTag>;
using ClarificationId = core::StrongId<ClarificationTag>;
using PolicyId = core::StrongId<PolicyTag>;
using ResourceId = core::StrongId<ResourceTag>;
using DatasetId = core::StrongId<DatasetTag>;
using RelationshipId = core::StrongId<RelationshipTag>;
using FinancialModelId = core::StrongId<FinancialModelTag>;
using AuthorityBindingId = core::StrongId<AuthorityBindingTag>;

using ModelVersionNumber = std::uint64_t;

// Extensible typed attribute bag usable on organisations and every model entity.
using AttributeValue = std::variant<std::string, std::int64_t, double, bool>;
using AttributeMap = std::unordered_map<std::string, AttributeValue>;

// Tracks provenance so actual organisational facts and AI suggestions are never conflated.
enum class InformationOrigin {
    OrganisationDeclared,
    HumanConfirmed,
    AiSuggested,
    SystemDerived,
    Unconfirmed
};

enum class ApprovalStatus {
    Draft,
    PendingHumanReview,
    Approved,
    Rejected
};

enum class UnitKind {
    Division,
    Department,
    Faculty,
    Branch,
    Campus,
    Laboratory,
    Facility,
    Team,
    Custom
};

// Required 6-state capability classification preserving uncertainty explicitly.
enum class CapabilityStatus {
    RequiredConfirmed,
    RequiredUnconfirmed,
    ExplicitlyExcluded,
    SupportedNotImplemented,
    Optional,
    Undetermined
};

enum class FinancialMode {
    NonProfitFreeService,
    FeeForService,
    Subscription,
    GrantAndDonation,
    Mixed,
    InternalBudgetOnly,
    Custom
};

enum class PolicyEnforcement {
    Mandatory,
    Advisory,
    Prohibited
};

enum class EntityKind {
    Organisation,
    Unit,
    Position,
    EmployeeAssignment,
    Activity,
    Capability,
    Requirement,
    Clarification,
    Policy,
    AuthorityBinding,
    FinancialModel,
    Resource,
    DataAsset
};

enum class RelationshipKind {
    ReportsTo,
    LocatedAt,
    PartOf,
    DependsOn,
    OwnsData,
    SharesDataWith,
    OperatesResource,
    ExecutesActivity,
    RequiresCapability,
    FulfillsRequirement,
    GovernedBy,
    Custom
};

struct EntityRef {
    EntityKind kind{EntityKind::Organisation};
    std::string id;

    [[nodiscard]] bool operator==(const EntityRef&) const noexcept = default;
};

[[nodiscard]] constexpr std::string_view to_string(InformationOrigin origin) noexcept {
    switch (origin) {
        case InformationOrigin::OrganisationDeclared:
            return "OrganisationDeclared";
        case InformationOrigin::HumanConfirmed:
            return "HumanConfirmed";
        case InformationOrigin::AiSuggested:
            return "AiSuggested";
        case InformationOrigin::SystemDerived:
            return "SystemDerived";
        case InformationOrigin::Unconfirmed:
            return "Unconfirmed";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(ApprovalStatus status) noexcept {
    switch (status) {
        case ApprovalStatus::Draft:
            return "Draft";
        case ApprovalStatus::PendingHumanReview:
            return "PendingHumanReview";
        case ApprovalStatus::Approved:
            return "Approved";
        case ApprovalStatus::Rejected:
            return "Rejected";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(UnitKind kind) noexcept {
    switch (kind) {
        case UnitKind::Division:
            return "Division";
        case UnitKind::Department:
            return "Department";
        case UnitKind::Faculty:
            return "Faculty";
        case UnitKind::Branch:
            return "Branch";
        case UnitKind::Campus:
            return "Campus";
        case UnitKind::Laboratory:
            return "Laboratory";
        case UnitKind::Facility:
            return "Facility";
        case UnitKind::Team:
            return "Team";
        case UnitKind::Custom:
            return "Custom";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(CapabilityStatus status) noexcept {
    switch (status) {
        case CapabilityStatus::RequiredConfirmed:
            return "RequiredConfirmed";
        case CapabilityStatus::RequiredUnconfirmed:
            return "RequiredUnconfirmed";
        case CapabilityStatus::ExplicitlyExcluded:
            return "ExplicitlyExcluded";
        case CapabilityStatus::SupportedNotImplemented:
            return "SupportedNotImplemented";
        case CapabilityStatus::Optional:
            return "Optional";
        case CapabilityStatus::Undetermined:
            return "Undetermined";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(FinancialMode mode) noexcept {
    switch (mode) {
        case FinancialMode::NonProfitFreeService:
            return "NonProfitFreeService";
        case FinancialMode::FeeForService:
            return "FeeForService";
        case FinancialMode::Subscription:
            return "Subscription";
        case FinancialMode::GrantAndDonation:
            return "GrantAndDonation";
        case FinancialMode::Mixed:
            return "Mixed";
        case FinancialMode::InternalBudgetOnly:
            return "InternalBudgetOnly";
        case FinancialMode::Custom:
            return "Custom";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(PolicyEnforcement enforcement) noexcept {
    switch (enforcement) {
        case PolicyEnforcement::Mandatory:
            return "Mandatory";
        case PolicyEnforcement::Advisory:
            return "Advisory";
        case PolicyEnforcement::Prohibited:
            return "Prohibited";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(EntityKind kind) noexcept {
    switch (kind) {
        case EntityKind::Organisation:
            return "Organisation";
        case EntityKind::Unit:
            return "Unit";
        case EntityKind::Position:
            return "Position";
        case EntityKind::EmployeeAssignment:
            return "EmployeeAssignment";
        case EntityKind::Activity:
            return "Activity";
        case EntityKind::Capability:
            return "Capability";
        case EntityKind::Requirement:
            return "Requirement";
        case EntityKind::Clarification:
            return "Clarification";
        case EntityKind::Policy:
            return "Policy";
        case EntityKind::AuthorityBinding:
            return "AuthorityBinding";
        case EntityKind::FinancialModel:
            return "FinancialModel";
        case EntityKind::Resource:
            return "Resource";
        case EntityKind::DataAsset:
            return "DataAsset";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(RelationshipKind kind) noexcept {
    switch (kind) {
        case RelationshipKind::ReportsTo:
            return "ReportsTo";
        case RelationshipKind::LocatedAt:
            return "LocatedAt";
        case RelationshipKind::PartOf:
            return "PartOf";
        case RelationshipKind::DependsOn:
            return "DependsOn";
        case RelationshipKind::OwnsData:
            return "OwnsData";
        case RelationshipKind::SharesDataWith:
            return "SharesDataWith";
        case RelationshipKind::OperatesResource:
            return "OperatesResource";
        case RelationshipKind::ExecutesActivity:
            return "ExecutesActivity";
        case RelationshipKind::RequiresCapability:
            return "RequiresCapability";
        case RelationshipKind::FulfillsRequirement:
            return "FulfillsRequirement";
        case RelationshipKind::GovernedBy:
            return "GovernedBy";
        case RelationshipKind::Custom:
            return "Custom";
    }
    return "Unknown";
}

} // namespace mindweave::org_model
