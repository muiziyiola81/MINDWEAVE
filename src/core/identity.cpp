#include "mindweave/core/identity.hpp"

#include <mutex>
#include <shared_mutex>
#include <utility>

namespace mindweave::core {

VoidResult IdentityRegistry::create_organisation(OrganisationId id, std::string display_name) {
    if (!is_valid_key_part(id.value) || display_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and display name must be valid non-empty values"
        );
    }

    std::unique_lock lock(mutex_);
    if (organisations_.contains(id.value)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Organisation '" + id.value + "' already exists"
        );
    }

    const Timestamp now = now_utc();
    const std::string map_key = id.value;
    organisations_.emplace(
        map_key,
        OrganisationRecord{
            .id = std::move(id),
            .display_name = std::move(display_name),
            .active = true,
            .created_at = now,
            .metadata = RecordMetadata{.version = 1, .updated_at = now},
        }
    );
    return VoidResult::ok(Unit{});
}

std::optional<OrganisationRecord> IdentityRegistry::find_organisation(
    const OrganisationId& id
) const {
    if (!is_valid_key_part(id.value)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it = organisations_.find(id.value);
    if (it == organisations_.end()) {
        return std::nullopt;
    }
    return it->second;
}

VoidResult IdentityRegistry::invite_account(
    AccountId id,
    OrganisationId organisation_id,
    std::string display_name,
    std::string email,
    ActorKind actor_kind
) {
    if (!is_valid_key_part(id.value) || !is_valid_key_part(organisation_id.value) ||
        display_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Account ID, organisation ID, and display name are required"
        );
    }

    std::unique_lock lock(mutex_);
    const auto org_it = organisations_.find(organisation_id.value);
    if (org_it == organisations_.end()) {
        return VoidResult::err(
            ErrorCode::NotFound,
            "Organisation '" + organisation_id.value + "' does not exist"
        );
    }
    if (!org_it->second.active) {
        return VoidResult::err(
            ErrorCode::InactiveAccount,
            "Cannot invite accounts to an inactive organisation"
        );
    }

    const std::string key = make_scoped_key(organisation_id, id.value);
    if (accounts_.contains(key)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Account '" + id.value + "' already exists in organisation"
        );
    }

    const Timestamp now = now_utc();
    accounts_.emplace(
        key,
        AccountRecord{
            .id = std::move(id),
            .organisation_id = std::move(organisation_id),
            .display_name = std::move(display_name),
            .email = std::move(email),
            .actor_kind = actor_kind,
            .status = AccountStatus::Invited,
            .verification_status = IdentityVerificationStatus::Unverified,
            .created_at = now,
            .revoked_at = std::nullopt,
            .revocation_reason = {},
            .metadata = RecordMetadata{.version = 1, .updated_at = now},
        }
    );
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::verify_account_identity(
    const OrganisationId& organisation_id,
    const AccountId& account_id,
    IdentityVerificationStatus method
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and account ID must be valid non-empty identifiers"
        );
    }
    if (method == IdentityVerificationStatus::Unverified) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Verification method must be VerifiedWithConsent or VerifiedViaRecoveryMethod"
        );
    }

    std::unique_lock lock(mutex_);
    const auto it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == accounts_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Account not found in organisation");
    }
    if (it->second.status == AccountStatus::Revoked) {
        return VoidResult::err(
            ErrorCode::InactiveAccount,
            "Cannot verify identity of a revoked account"
        );
    }

    it->second.verification_status = method;
    ++it->second.metadata.version;
    it->second.metadata.updated_at = now_utc();
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::activate_account(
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
    const auto it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == accounts_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Account not found in organisation");
    }
    if (it->second.status == AccountStatus::Revoked) {
        return VoidResult::err(
            ErrorCode::InvalidStateTransition,
            "Revoked accounts cannot be reactivated; create a new invitation instead"
        );
    }
    if (!it->second.is_verified()) {
        return VoidResult::err(
            ErrorCode::UnverifiedAccount,
            "Account identity must be verified before activation"
        );
    }

    it->second.status = AccountStatus::Active;
    ++it->second.metadata.version;
    it->second.metadata.updated_at = now_utc();
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::suspend_account(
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
    const auto it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == accounts_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Account not found in organisation");
    }
    if (it->second.status == AccountStatus::Revoked) {
        return VoidResult::err(
            ErrorCode::InvalidStateTransition,
            "Revoked account cannot transition to Suspended"
        );
    }

    it->second.status = AccountStatus::Suspended;
    ++it->second.metadata.version;
    it->second.metadata.updated_at = now_utc();
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::revoke_account(
    const OrganisationId& organisation_id,
    const AccountId& account_id,
    std::string reason
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and account ID must be valid non-empty identifiers"
        );
    }

    std::unique_lock lock(mutex_);
    const auto it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == accounts_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Account not found in organisation");
    }
    if (it->second.status == AccountStatus::Revoked) {
        return VoidResult::err(
            ErrorCode::InvalidStateTransition,
            "Account is already revoked; historical revocation record is immutable"
        );
    }

    const Timestamp now = now_utc();
    it->second.status = AccountStatus::Revoked;
    it->second.revoked_at = now;
    it->second.revocation_reason = std::move(reason);
    ++it->second.metadata.version;
    it->second.metadata.updated_at = now;

    // Disable active devices for the revoked account while keeping previously revoked devices intact.
    for (auto& [unused_key, device] : devices_) {
        (void)unused_key;
        if (device.organisation_id == organisation_id && device.account_id == account_id &&
            device.active) {
            device.active = false;
            device.revoked_at = now;
            ++device.metadata.version;
            device.metadata.updated_at = now;
        }
    }
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::register_device(
    DeviceId id,
    OrganisationId organisation_id,
    AccountId account_id,
    std::string device_name,
    foundation::TargetPlatform platform
) {
    if (!is_valid_key_part(id.value) || !is_valid_key_part(organisation_id.value) ||
        !is_valid_key_part(account_id.value) || device_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Device ID, organisation ID, account ID, and device name are required"
        );
    }

    std::unique_lock lock(mutex_);
    const auto account_it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (account_it == accounts_.end()) {
        return VoidResult::err(
            ErrorCode::NotFound,
            "Target account not found in organisation"
        );
    }
    if (!account_it->second.is_active()) {
        return VoidResult::err(
            ErrorCode::InactiveAccount,
            "Devices can only be registered for active accounts"
        );
    }
    if (!account_it->second.is_verified()) {
        return VoidResult::err(
            ErrorCode::UnverifiedAccount,
            "Devices can only be registered for verified accounts"
        );
    }

    const std::string key = make_scoped_key(organisation_id, id.value);
    if (devices_.contains(key)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Device '" + id.value + "' is already registered in organisation"
        );
    }

    const Timestamp now = now_utc();
    devices_.emplace(
        key,
        DeviceRecord{
            .id = std::move(id),
            .organisation_id = std::move(organisation_id),
            .account_id = std::move(account_id),
            .device_name = std::move(device_name),
            .platform = platform,
            .active = true,
            .registered_at = now,
            .revoked_at = std::nullopt,
            .metadata = RecordMetadata{.version = 1, .updated_at = now},
        }
    );
    return VoidResult::ok(Unit{});
}

VoidResult IdentityRegistry::revoke_device(
    const OrganisationId& organisation_id,
    const DeviceId& device_id
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(device_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and device ID must be valid non-empty identifiers"
        );
    }

    std::unique_lock lock(mutex_);
    const auto it = devices_.find(make_scoped_key(organisation_id, device_id.value));
    if (it == devices_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Device not found in organisation");
    }
    if (!it->second.active) {
        return VoidResult::err(
            ErrorCode::InvalidStateTransition,
            "Device is already revoked; historical revocation timestamp is immutable"
        );
    }

    const Timestamp now = now_utc();
    it->second.active = false;
    it->second.revoked_at = now;
    ++it->second.metadata.version;
    it->second.metadata.updated_at = now;
    return VoidResult::ok(Unit{});
}

std::optional<AccountRecord> IdentityRegistry::find_account(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) const {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(account_id.value)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it = accounts_.find(make_scoped_key(organisation_id, account_id.value));
    if (it == accounts_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool IdentityRegistry::account_exists_in_other_organisation(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) const {
    std::shared_lock lock(mutex_);
    for (const auto& [unused_key, account] : accounts_) {
        (void)unused_key;
        if (account.id == account_id && account.organisation_id != organisation_id) {
            return true;
        }
    }
    return false;
}

std::vector<AccountRecord> IdentityRegistry::list_accounts(
    const OrganisationId& organisation_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<AccountRecord> result;
    for (const auto& [unused_key, account] : accounts_) {
        (void)unused_key;
        if (account.organisation_id == organisation_id) {
            result.push_back(account);
        }
    }
    return result;
}

std::optional<DeviceRecord> IdentityRegistry::find_device(
    const OrganisationId& organisation_id,
    const DeviceId& device_id
) const {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(device_id.value)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it = devices_.find(make_scoped_key(organisation_id, device_id.value));
    if (it == devices_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<DeviceRecord> IdentityRegistry::list_devices_for_account(
    const OrganisationId& organisation_id,
    const AccountId& account_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<DeviceRecord> result;
    for (const auto& [unused_key, device] : devices_) {
        (void)unused_key;
        if (device.organisation_id == organisation_id && device.account_id == account_id) {
            result.push_back(device);
        }
    }
    return result;
}

IdentityRegistry::Snapshot IdentityRegistry::snapshot() const {
    std::shared_lock lock(mutex_);
    return Snapshot{
        .organisations = organisations_,
        .accounts = accounts_,
        .devices = devices_,
    };
}

void IdentityRegistry::restore(Snapshot snapshot) {
    std::unique_lock lock(mutex_);
    organisations_ = std::move(snapshot.organisations);
    accounts_ = std::move(snapshot.accounts);
    devices_ = std::move(snapshot.devices);
}

} // namespace mindweave::core
