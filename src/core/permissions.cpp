#include "mindweave/core/permissions.hpp"

#include <mutex>
#include <shared_mutex>
#include <utility>

namespace mindweave::core {

VoidResult AccessController::define_role(
    RoleId role_id,
    OrganisationId organisation_id,
    std::string display_name,
    std::set<Permission> permissions
) {
    if (!is_valid_key_part(role_id.value) || !is_valid_key_part(organisation_id.value) ||
        display_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Role ID, organisation ID, and display name are required"
        );
    }

    std::unique_lock lock(mutex_);
    const std::string key = make_scoped_key(organisation_id, role_id.value);
    if (roles_.contains(key)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Role '" + role_id.value + "' already exists in organisation"
        );
    }

    roles_.emplace(
        key,
        RoleDefinition{
            .id = std::move(role_id),
            .organisation_id = std::move(organisation_id),
            .display_name = std::move(display_name),
            .permissions = std::move(permissions),
            .metadata = RecordMetadata{.version = 1, .updated_at = now_utc()},
        }
    );
    return VoidResult::ok(Unit{});
}

VoidResult AccessController::assign_role(
    const IIdentityStore& registry,
    const OrganisationId& organisation_id,
    const AccountId& account_id,
    const RoleId& role_id
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value) ||
        !is_valid_key_part(role_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID, account ID, and role ID must be valid non-empty identifiers"
        );
    }

    const auto account = registry.find_account(organisation_id, account_id);
    if (!account.has_value()) {
        if (registry.account_exists_in_other_organisation(organisation_id, account_id)) {
            return VoidResult::err(
                ErrorCode::CrossOrganisationDenied,
                "Cannot assign role across organisation boundary"
            );
        }
        return VoidResult::err(ErrorCode::NotFound, "Account not found in organisation");
    }
    if (account->status == AccountStatus::Revoked) {
        return VoidResult::err(
            ErrorCode::InactiveAccount,
            "Cannot assign roles to a revoked account"
        );
    }

    std::unique_lock lock(mutex_);
    const auto role_it = roles_.find(make_scoped_key(organisation_id, role_id.value));
    if (role_it == roles_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Role not found in organisation");
    }

    if (account->actor_kind != ActorKind::Human) {
        for (const Permission perm : role_it->second.permissions) {
            if (requires_human_authority(perm)) {
                return VoidResult::err(
                    ErrorCode::HumanAuthorityRequired,
                    "Non-human actors cannot be granted human authority or governance permissions"
                );
            }
        }
    }

    account_roles_[make_scoped_key(organisation_id, account_id.value)].insert(role_id);
    return VoidResult::ok(Unit{});
}

VoidResult AccessController::revoke_role(
    const OrganisationId& organisation_id,
    const AccountId& account_id,
    const RoleId& role_id
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value) ||
        !is_valid_key_part(role_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID, account ID, and role ID must be valid non-empty identifiers"
        );
    }

    std::unique_lock lock(mutex_);
    const auto it = account_roles_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == account_roles_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Account does not hold requested role");
    }
    if (it->second.erase(role_id) == 0U) {
        return VoidResult::err(ErrorCode::NotFound, "Account does not hold requested role");
    }
    if (it->second.empty()) {
        account_roles_.erase(it);
    }
    return VoidResult::ok(Unit{});
}

VoidResult AccessController::revoke_all_roles(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and account ID must be valid non-empty identifiers"
        );
    }

    std::unique_lock lock(mutex_);
    account_roles_.erase(make_scoped_key(organisation_id, account_id.value));
    return VoidResult::ok(Unit{});
}

AccessDecision AccessController::evaluate(
    const IIdentityStore& registry,
    const OrganisationId& target_organisation_id,
    const AccountId& actor_account_id,
    Permission requested_permission
) const {
    const auto org = registry.find_organisation(target_organisation_id);
    if (!org.has_value()) {
        return AccessDecision::DeniedUnknownOrganisation;
    }
    if (!org->active) {
        return AccessDecision::DeniedInactiveOrganisation;
    }

    const auto account = registry.find_account(target_organisation_id, actor_account_id);
    if (!account.has_value()) {
        if (registry.account_exists_in_other_organisation(target_organisation_id, actor_account_id)) {
            return AccessDecision::DeniedCrossOrganisation;
        }
        return AccessDecision::DeniedUnknownAccount;
    }

    if (account->organisation_id != target_organisation_id) {
        return AccessDecision::DeniedCrossOrganisation;
    }

    if (!account->is_active()) {
        return AccessDecision::DeniedInactiveAccount;
    }

    if (!account->is_verified()) {
        return AccessDecision::DeniedUnverifiedAccount;
    }

    if (account->actor_kind != ActorKind::Human &&
        requires_human_authority(requested_permission)) {
        return AccessDecision::DeniedHumanAuthorityRequired;
    }

    std::shared_lock lock(mutex_);
    const auto roles_it =
        account_roles_.find(make_scoped_key(target_organisation_id, actor_account_id.value));
    if (roles_it == account_roles_.end()) {
        return AccessDecision::DeniedNoPermission;
    }

    for (const auto& role_id : roles_it->second) {
        const auto def_it = roles_.find(make_scoped_key(target_organisation_id, role_id.value));
        if (def_it != roles_.end() && def_it->second.permissions.contains(requested_permission)) {
            return AccessDecision::Allowed;
        }
    }

    return AccessDecision::DeniedNoPermission;
}

std::optional<RoleDefinition> AccessController::find_role(
    const OrganisationId& organisation_id,
    const RoleId& role_id
) const {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(role_id.value)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it = roles_.find(make_scoped_key(organisation_id, role_id.value));
    if (it == roles_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<RoleId> AccessController::roles_for_account(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) const {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return {};
    }
    std::shared_lock lock(mutex_);
    const auto it = account_roles_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == account_roles_.end()) {
        return {};
    }
    return std::vector<RoleId>(it->second.begin(), it->second.end());
}

std::set<Permission> AccessController::effective_permissions(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) const {
    std::set<Permission> perms;
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return perms;
    }
    std::shared_lock lock(mutex_);
    const auto it = account_roles_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == account_roles_.end()) {
        return perms;
    }
    for (const auto& role_id : it->second) {
        const auto def_it = roles_.find(make_scoped_key(organisation_id, role_id.value));
        if (def_it != roles_.end()) {
            perms.insert(def_it->second.permissions.begin(), def_it->second.permissions.end());
        }
    }
    return perms;
}

bool AccessController::role_requires_human_authority(
    const OrganisationId& organisation_id,
    const RoleId& role_id
) const {
    const auto role = find_role(organisation_id, role_id);
    if (!role.has_value()) {
        return false;
    }
    for (const Permission p : role->permissions) {
        if (requires_human_authority(p)) {
            return true;
        }
    }
    return false;
}

std::size_t AccessController::count_active_holders_with_permission(
    const IIdentityStore& registry,
    const OrganisationId& organisation_id,
    Permission permission
) const {
    const auto accounts = registry.list_accounts(organisation_id);
    std::size_t count = 0;
    for (const auto& account : accounts) {
        if (evaluate(registry, organisation_id, account.id, permission) ==
            AccessDecision::Allowed) {
            ++count;
        }
    }
    return count;
}

AccessController::Snapshot AccessController::snapshot() const {
    std::shared_lock lock(mutex_);
    return Snapshot{
        .roles = roles_,
        .account_roles = account_roles_,
    };
}

void AccessController::restore(Snapshot snapshot) {
    std::unique_lock lock(mutex_);
    roles_ = std::move(snapshot.roles);
    account_roles_ = std::move(snapshot.account_roles);
}

} // namespace mindweave::core
