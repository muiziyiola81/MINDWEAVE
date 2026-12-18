#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/foundation/platform.hpp"

#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mindweave::core {

enum class ActorKind {
    Human,
    AiEngine,
    AutomatedService
};

enum class AccountStatus {
    Invited,
    Active,
    Suspended,
    Revoked
};

enum class IdentityVerificationStatus {
    Unverified,
    VerifiedWithConsent,
    VerifiedViaRecoveryMethod
};

struct OrganisationRecord {
    OrganisationId id;
    std::string display_name;
    bool active{true};
    Timestamp created_at{};
    RecordMetadata metadata;
};

struct AccountRecord {
    AccountId id;
    OrganisationId organisation_id;
    std::string display_name;
    std::string email;
    ActorKind actor_kind{ActorKind::Human};
    AccountStatus status{AccountStatus::Invited};
    IdentityVerificationStatus verification_status{IdentityVerificationStatus::Unverified};
    Timestamp created_at{};
    std::optional<Timestamp> revoked_at;
    std::string revocation_reason;
    RecordMetadata metadata;

    [[nodiscard]] bool is_active() const noexcept {
        return status == AccountStatus::Active;
    }

    [[nodiscard]] bool is_verified() const noexcept {
        return verification_status != IdentityVerificationStatus::Unverified;
    }
};

struct DeviceRecord {
    DeviceId id;
    OrganisationId organisation_id;
    AccountId account_id;
    std::string device_name;
    foundation::TargetPlatform platform{foundation::TargetPlatform::Unknown};
    bool active{true};
    Timestamp registered_at{};
    std::optional<Timestamp> revoked_at;
    RecordMetadata metadata;
};

class IIdentityStore {
public:
    virtual ~IIdentityStore() = default;

    virtual VoidResult create_organisation(OrganisationId id, std::string display_name) = 0;
    [[nodiscard]] virtual std::optional<OrganisationRecord> find_organisation(
        const OrganisationId& id
    ) const = 0;

    virtual VoidResult invite_account(
        AccountId id,
        OrganisationId organisation_id,
        std::string display_name,
        std::string email,
        ActorKind actor_kind = ActorKind::Human
    ) = 0;

    virtual VoidResult verify_account_identity(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        IdentityVerificationStatus method
    ) = 0;

    virtual VoidResult activate_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) = 0;

    virtual VoidResult suspend_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) = 0;

    virtual VoidResult revoke_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        std::string reason
    ) = 0;

    virtual VoidResult register_device(
        DeviceId id,
        OrganisationId organisation_id,
        AccountId account_id,
        std::string device_name,
        foundation::TargetPlatform platform
    ) = 0;

    virtual VoidResult revoke_device(
        const OrganisationId& organisation_id,
        const DeviceId& device_id
    ) = 0;

    [[nodiscard]] virtual std::optional<AccountRecord> find_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const = 0;

    [[nodiscard]] virtual bool account_exists_in_other_organisation(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const = 0;

    [[nodiscard]] virtual std::vector<AccountRecord> list_accounts(
        const OrganisationId& organisation_id
    ) const = 0;

    [[nodiscard]] virtual std::optional<DeviceRecord> find_device(
        const OrganisationId& organisation_id,
        const DeviceId& device_id
    ) const = 0;

    [[nodiscard]] virtual std::vector<DeviceRecord> list_devices_for_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const = 0;
};

class IdentityRegistry final : public IIdentityStore {
public:
    struct Snapshot {
        std::unordered_map<std::string, OrganisationRecord> organisations;
        std::unordered_map<std::string, AccountRecord> accounts;
        std::unordered_map<std::string, DeviceRecord> devices;
    };

    IdentityRegistry() = default;
    IdentityRegistry(const IdentityRegistry&) = delete;
    IdentityRegistry& operator=(const IdentityRegistry&) = delete;
    IdentityRegistry(IdentityRegistry&&) = delete;
    IdentityRegistry& operator=(IdentityRegistry&&) = delete;

    VoidResult create_organisation(OrganisationId id, std::string display_name) override;
    [[nodiscard]] std::optional<OrganisationRecord> find_organisation(
        const OrganisationId& id
    ) const override;

    VoidResult invite_account(
        AccountId id,
        OrganisationId organisation_id,
        std::string display_name,
        std::string email,
        ActorKind actor_kind = ActorKind::Human
    ) override;

    VoidResult verify_account_identity(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        IdentityVerificationStatus method
    ) override;

    VoidResult activate_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) override;

    VoidResult suspend_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) override;

    VoidResult revoke_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id,
        std::string reason
    ) override;

    VoidResult register_device(
        DeviceId id,
        OrganisationId organisation_id,
        AccountId account_id,
        std::string device_name,
        foundation::TargetPlatform platform
    ) override;

    VoidResult revoke_device(
        const OrganisationId& organisation_id,
        const DeviceId& device_id
    ) override;

    [[nodiscard]] std::optional<AccountRecord> find_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const override;

    [[nodiscard]] bool account_exists_in_other_organisation(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const override;

    [[nodiscard]] std::vector<AccountRecord> list_accounts(
        const OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] std::optional<DeviceRecord> find_device(
        const OrganisationId& organisation_id,
        const DeviceId& device_id
    ) const override;

    [[nodiscard]] std::vector<DeviceRecord> list_devices_for_account(
        const OrganisationId& organisation_id,
        const AccountId& account_id
    ) const override;

    [[nodiscard]] Snapshot snapshot() const;
    void restore(Snapshot snapshot);

private:
    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, OrganisationRecord> organisations_;
    std::unordered_map<std::string, AccountRecord> accounts_;
    std::unordered_map<std::string, DeviceRecord> devices_;
};

} // namespace mindweave::core
