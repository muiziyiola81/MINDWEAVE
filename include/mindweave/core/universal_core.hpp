#pragma once

#include "mindweave/core/audit.hpp"
#include "mindweave/core/configuration.hpp"
#include "mindweave/core/identity.hpp"
#include "mindweave/core/permissions.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/service_bus.hpp"
#include "mindweave/core/service_registry.hpp"
#include "mindweave/core/storage.hpp"
#include "mindweave/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>

namespace mindweave::core {

struct BootstrapOrganisationRequest {
    OrganisationId organisation_id;
    std::string organisation_name;
    AccountId leader_account_id;
    std::string leader_display_name;
    std::string leader_email;
    DeviceId leader_device_id;
    std::string leader_device_name;
    foundation::TargetPlatform leader_platform{foundation::detect_platform()};
};

class UniversalCore {
public:
    UniversalCore();
    UniversalCore(const UniversalCore&) = delete;
    UniversalCore& operator=(const UniversalCore&) = delete;
    UniversalCore(UniversalCore&&) = delete;
    UniversalCore& operator=(UniversalCore&&) = delete;

    // Initialises a new organisation with a verified, active human leader and optional device.
    // Executes atomically (rolls back all state changes on any failure).
    VoidResult bootstrap_organisation(const BootstrapOrganisationRequest& request);

    // Role governance (requires RoleManage + AuthorityGrant for human-authority permissions;
    // actor cannot grant permissions they do not hold).
    VoidResult define_role(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        RoleId role_id,
        std::string display_name,
        std::set<Permission> permissions
    );

    VoidResult assign_role(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id,
        const RoleId& role_id
    );

    VoidResult revoke_role(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id,
        const RoleId& role_id
    );

    // Employee & identity lifecycle (all authorized and audited).
    VoidResult provision_employee(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        AccountId employee_id,
        std::string display_name,
        std::string email,
        const RoleId& initial_role_id,
        ActorKind actor_kind = ActorKind::Human
    );

    VoidResult verify_employee_identity(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id,
        IdentityVerificationStatus method
    );

    VoidResult activate_employee_account(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id
    );

    VoidResult suspend_employee_account(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id
    );

    VoidResult revoke_employee_access(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const AccountId& target_account_id,
        std::string reason
    );

    // Device lifecycle (authorized and audited).
    VoidResult register_device(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        DeviceId device_id,
        AccountId owner_account_id,
        std::string device_name,
        foundation::TargetPlatform platform
    );

    VoidResult revoke_device(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const DeviceId& device_id
    );

    // Scoped configuration governance (authorized and audited).
    VoidResult set_organisation_config(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        std::string key,
        ConfigValue value,
        bool locked = false
    );

    VoidResult set_local_node_config(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        std::string key,
        ConfigValue value,
        bool locked = false
    );

    // Authorisation check (always records outcome in AuditLog for valid organisations).
    [[nodiscard]] AccessDecision authorize(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        Permission permission,
        std::string_view action_target = {}
    );

    // Controlled service lifecycle & internal service communication entry points.
    VoidResult register_service(ServiceDescriptor descriptor);
    VoidResult start_service(const ServiceId& id);
    VoidResult mark_service_degraded(const ServiceId& id, std::string detail);
    VoidResult mark_service_failed(const ServiceId& id, std::string detail);
    VoidResult stop_service(const ServiceId& id);

    VoidResult register_service_handler(
        const ServiceId& service_id,
        std::string topic,
        ServiceRequestHandler handler
    );
    Result<ServiceResponse> send_service_request(ServiceMessage message);
    Result<std::uint64_t> subscribe_service_event(
        ServiceId subscriber_service,
        std::string topic,
        ServiceEventHandler handler
    );
    void unsubscribe_service_event(std::uint64_t subscription_id);
    VoidResult enqueue_service_event(ServiceMessage message);
    Result<std::size_t> flush_service_events();

    // Read-only views (mutable subsystem accessors intentionally omitted to enforce
    // authorisation and audit invariants across the Universal Core boundary).
    [[nodiscard]] const ConfigurationStore& configuration() const noexcept { return configuration_; }
    [[nodiscard]] const IdentityRegistry& identities() const noexcept { return identities_; }
    [[nodiscard]] const AccessController& access() const noexcept { return access_; }
    [[nodiscard]] const ServiceCoordinator& services() const noexcept { return services_; }
    [[nodiscard]] const ServiceBus& service_bus() const noexcept { return service_bus_; }
    [[nodiscard]] const AuditLog& audit_log() const noexcept { return audit_log_; }

private:
    [[nodiscard]] VoidResult require_permission(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        Permission permission,
        std::string_view action_target
    );

    [[nodiscard]] VoidResult ensure_actor_covers_permissions(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        const std::set<Permission>& required_permissions
    );

    void record_failure(
        const OrganisationId& organisation_id,
        const AccountId& actor_account_id,
        std::string category,
        std::string action,
        std::string target,
        std::string detail
    );

    ConfigurationStore configuration_;
    IdentityRegistry identities_;
    AccessController access_;
    ServiceCoordinator services_;
    AuditLog audit_log_;
    ServiceBus service_bus_;
};

} // namespace mindweave::core
