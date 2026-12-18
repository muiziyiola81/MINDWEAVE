#pragma once

#include "mindweave/core/identity.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"

#include <cstddef>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mindweave::core {

enum class Permission {
    OrganisationConfigure,
    EmployeeProvision,
    RoleManage,
    AuthorityGrant,
    WorkspaceAccess,
    WorkflowExecute,
    RecordsRead,
    RecordsWrite,
    FinancialPropose,
    FinancialApprove,
    SecurityManage,
    AuditRead
};

// Permissions reserved strictly for verified human accounts. Non-human actors
// (AI engines and automated services) may neither hold nor exercise these.
[[nodiscard]] constexpr bool requires_human_authority(Permission permission) noexcept {
    switch (permission) {
        case Permission::OrganisationConfigure:
        case Permission::EmployeeProvision:
        case Permission::RoleManage:
        case Permission::AuthorityGrant:
        case Permission::FinancialApprove:
        case Permission::SecurityManage:
            return true;
        case Permission::WorkspaceAccess:
        case Permission::WorkflowExecute:
        case Permission::RecordsRead:
        case Permission::RecordsWrite:
        case Permission::FinancialPropose:
        case Permission::AuditRead:
            return false;
    }
    return true;
}

[[nodiscard]] constexpr std::string_view to_string(Permission permission) noexcept {
    switch (permission) {
        case Permission::OrganisationConfigure:
            return "OrganisationConfigure";
        case Permission::EmployeeProvision:
            return "EmployeeProvision";
        case Permission::RoleManage:
            return "RoleManage";
        case Permission::AuthorityGrant:
            return "AuthorityGrant";
        case Permission::WorkspaceAccess:
            return "WorkspaceAccess";
        case Permission::WorkflowExecute:
            return "WorkflowExecute";
        case Permission::RecordsRead:
            return "RecordsRead";
        case Permission::RecordsWrite:
            return "RecordsWrite";
        case Permission::FinancialPropose:
            return "FinancialPropose";
        case Permission::FinancialApprove:
            return "FinancialApprove";
        case Permission::SecurityManage:
            return "SecurityManage";
        case Permission::AuditRead:
            return "AuditRead";
    }
    return "Unknown";
}

enum class AccessDecision {
    Allowed,
    DeniedNoPermission,
    DeniedInactiveAccount,
    DeniedUnverifiedAccount,
    DeniedCrossOrganisation,
    DeniedUnknownOrganisation,
    DeniedInactiveOrganisation,
    DeniedHumanAuthorityRequired,
    DeniedUnknownAccount
};

[[nodiscard]] constexpr ErrorCode access_decision_to_error_code(AccessDecision decision) noexcept {
    switch (decision) {
        case AccessDecision::Allowed:
            return ErrorCode::None;
        case AccessDecision::DeniedNoPermission:
            return ErrorCode::PermissionDenied;
        case AccessDecision::DeniedInactiveAccount:
            return ErrorCode::InactiveAccount;
        case AccessDecision::DeniedUnverifiedAccount:
            return ErrorCode::UnverifiedAccount;
        case AccessDecision::DeniedCrossOrganisation:
            return ErrorCode::CrossOrganisationDenied;
        case AccessDecision::DeniedUnknownOrganisation:
            return ErrorCode::NotFound;
        case AccessDecision::DeniedInactiveOrganisation:
            return ErrorCode::InactiveAccount;
        case AccessDecision::DeniedHumanAuthorityRequired:
            return ErrorCode::HumanAuthorityRequired;
        case AccessDecision::DeniedUnknownAccount:
            return ErrorCode::NotFound;
    }
    return ErrorCode::PermissionDenied;
}

[[nodiscard]] constexpr std::string_view to_string(AccessDecision decision) noexcept {
    switch (decision) {
        case AccessDecision::Allowed:
            return "Allowed";
        case AccessDecision::DeniedNoPermission:
            return "DeniedNoPermission";
        case AccessDecision::DeniedInactiveAccount:
            return "DeniedInactiveAccount";
        case AccessDecision::DeniedUnverifiedAccount:
            return "DeniedUnverifiedAccount";
        case AccessDecision::DeniedCrossOrganisation:
            return "DeniedCrossOrganisation";
        case AccessDecision::DeniedUnknownOrganisation:
            return "DeniedUnknownOrganisation";
        case AccessDecision::DeniedInactiveOrganisation:
            return "DeniedInactiveOrganisation";
        case AccessDecision::DeniedHumanAuthorityRequired:
            return "DeniedHumanAuthorityRequired";
        case AccessDecision::DeniedUnknownAccount:
            return "DeniedUnknownAccount";
    }
    return "Unknown";
}

struct RoleDefinition {
    RoleId id;
    OrganisationId organisation_id;
    std::string display_name;
    std::set<Permission> permissions;
    RecordMetadata metadata;
};

class IRoleStore {
public:
    virtual ~IRoleStore() = default;

    virtual VoidResult define_role(
        RoleId role_id,
        OrganisationId organisation_id,
        std::string display_name,
        std::set<Permission> permissions
    ) = 0;

    virtual VoidResult assign_role(
        const IIdentityStore& registry,
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        const RoleId& role_id
    ) = 0;

    virtual VoidResult revoke_role(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        const RoleId& role_id
    ) = 0;

    virtual VoidResult revoke_all_roles(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) = 0;

    [[nodiscard]] virtual AccessDecision evaluate(
        const IIdentityStore& registry,
        const OrganisationId& target_organisation_id,
        const AccountId& actor_account_id,
        Permission requested_permission
    ) const = 0;

    [[nodiscard]] virtual std::optional<RoleDefinition> find_role(
        const OrganisationId& organisation_id,
        const RoleId& role_id
    ) const = 0;

    [[nodiscard]] virtual std::vector<RoleId> roles_for_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const = 0;
};

class AccessController final : public IRoleStore {
public:
    struct Snapshot {
        std::unordered_map<std::string, RoleDefinition> roles;
        std::unordered_map<std::string, std::set<RoleId>> account_roles;
    };

    AccessController() = default;
    AccessController(const AccessController&) = delete;
    AccessController& operator=(const AccessController&) = delete;
    AccessController(AccessController&&) = delete;
    AccessController& operator=(AccessController&&) = delete;

    VoidResult define_role(
        RoleId role_id,
        OrganisationId organisation_id,
        std::string display_name,
        std::set<Permission> permissions
    ) override;

    VoidResult assign_role(
        const IIdentityStore& registry,
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        const RoleId& role_id
    ) override;

    VoidResult revoke_role(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        const RoleId& role_id
    ) override;

    VoidResult revoke_all_roles(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) override;

    [[nodiscard]] AccessDecision evaluate(
        const IIdentityStore& registry,
        const OrganisationId& target_organisation_id,
        const AccountId& actor_account_id,
        Permission requested_permission
    ) const override;

    [[nodiscard]] std::optional<RoleDefinition> find_role(
        const OrganisationId& organisation_id,
        const RoleId& role_id
    ) const override;

    [[nodiscard]] std::vector<RoleId> roles_for_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const override;

    [[nodiscard]] std::set<Permission> effective_permissions(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const;

    [[nodiscard]] bool role_requires_human_authority(
        const OrganisationId& organisation_id,
        const RoleId& role_id
    ) const;

    [[nodiscard]] std::size_t count_active_holders_with_permission(
        const IIdentityStore& registry,
        const OrganisationId& organisation_id,
        Permission permission
    ) const;

    [[nodiscard]] Snapshot snapshot() const;
    void restore(Snapshot snapshot);

private:
    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, RoleDefinition> roles_;
    std::unordered_map<std::string, std::set<RoleId>> account_roles_;
};

} // namespace mindweave::core
