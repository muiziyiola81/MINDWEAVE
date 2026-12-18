#include "mindweave/core/universal_core.hpp"

#include "mindweave/foundation/project_metadata.hpp"

#include <utility>

namespace mindweave::core {

namespace {

constexpr std::string_view kLeaderRoleId = "org.leader";

} // namespace

UniversalCore::UniversalCore()
    : service_bus_(services_, &audit_log_) {
    const auto meta = foundation::project_metadata();
    (void)configuration_.set_system("core.project_name", std::string{meta.name}, true);
    (void)configuration_.set_system("core.version", meta.version.to_string(), true);
    (void)configuration_.set_system("core.human_authority_enforced", true, true);
    (void)configuration_.set_system("core.require_verified_activation", true, true);

    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.configuration"},
        .display_name = "Universal Core Configuration",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {},
    });
    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.audit"},
        .display_name = "Universal Core Audit Log",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {},
    });
    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.identity"},
        .display_name = "Universal Core Identity Registry",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"core.configuration"}, ServiceId{"core.audit"}},
    });
    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.access"},
        .display_name = "Universal Core Access Controller",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"core.identity"}},
    });
    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.service_bus"},
        .display_name = "Universal Core Internal Service Bus",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"core.audit"}},
    });
    (void)services_.register_service(ServiceDescriptor{
        .id = ServiceId{"core.intelligence_adapter"},
        .display_name = "Organisational Intelligence Adapter (Optional)",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::Required,
        .dependencies = {ServiceId{"core.configuration"}},
    });

    (void)services_.start_service(ServiceId{"core.configuration"});
    (void)services_.start_service(ServiceId{"core.audit"});
    (void)services_.start_service(ServiceId{"core.identity"});
    (void)services_.start_service(ServiceId{"core.access"});
    (void)services_.start_service(ServiceId{"core.service_bus"});

    // Built-in health endpoint on the internal service bus so diagnostics can verify routing.
    (void)service_bus_.register_handler(
        ServiceId{"core.service_bus"},
        "core.health",
        [this](const ServiceMessage& /*msg*/) -> Result<std::string> {
            const bool operational = services_.is_essential_core_operational();
            return Result<std::string>::ok(operational ? "operational" : "degraded");
        }
    );
}

VoidResult UniversalCore::bootstrap_organisation(const BootstrapOrganisationRequest& request) {
    // Upfront validation before mutating any state.
    if (!is_valid_key_part(request.organisation_id.value) || request.organisation_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and display name must be valid non-empty values"
        );
    }
    if (!is_valid_key_part(request.leader_account_id.value) ||
        request.leader_display_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Leader account ID and display name must be valid non-empty values"
        );
    }
    if (!request.leader_device_id.empty()) {
        if (!is_valid_key_part(request.leader_device_id.value) ||
            request.leader_device_name.empty()) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Leader device ID and device name must be valid when device ID is provided"
            );
        }
    }

    auto id_snap = identities_.snapshot();
    auto access_snap = access_.snapshot();
    auto cfg_snap = configuration_.snapshot();

    auto rollback = [&]() {
        identities_.restore(std::move(id_snap));
        access_.restore(std::move(access_snap));
        configuration_.restore(std::move(cfg_snap));
    };

    if (auto org_res = identities_.create_organisation(
            request.organisation_id,
            request.organisation_name
        ); !org_res) {
        rollback();
        return org_res;
    }

    if (auto role_res = access_.define_role(
            RoleId{std::string{kLeaderRoleId}},
            request.organisation_id,
            "Authorised Organisational Leader",
            {
                Permission::OrganisationConfigure,
                Permission::EmployeeProvision,
                Permission::RoleManage,
                Permission::AuthorityGrant,
                Permission::WorkspaceAccess,
                Permission::WorkflowExecute,
                Permission::RecordsRead,
                Permission::RecordsWrite,
                Permission::FinancialPropose,
                Permission::FinancialApprove,
                Permission::SecurityManage,
                Permission::AuditRead,
            }
        ); !role_res) {
        rollback();
        return role_res;
    }

    if (auto invite_res = identities_.invite_account(
            request.leader_account_id,
            request.organisation_id,
            request.leader_display_name,
            request.leader_email,
            ActorKind::Human
        ); !invite_res) {
        rollback();
        return invite_res;
    }

    if (auto verify_res = identities_.verify_account_identity(
            request.organisation_id,
            request.leader_account_id,
            IdentityVerificationStatus::VerifiedWithConsent
        ); !verify_res) {
        rollback();
        return verify_res;
    }

    if (auto activate_res = identities_.activate_account(
            request.organisation_id,
            request.leader_account_id
        ); !activate_res) {
        rollback();
        return activate_res;
    }

    if (auto assign_res = access_.assign_role(
            identities_,
            request.organisation_id,
            request.leader_account_id,
            RoleId{std::string{kLeaderRoleId}}
        ); !assign_res) {
        rollback();
        return assign_res;
    }

    if (!request.leader_device_id.empty()) {
        if (auto dev_res = identities_.register_device(
                request.leader_device_id,
                request.organisation_id,
                request.leader_account_id,
                request.leader_device_name,
                request.leader_platform
            ); !dev_res) {
            rollback();
            return dev_res;
        }
    }

    if (auto cfg_res = configuration_.set_organisation(
            request.organisation_id,
            "organisation.managed_environment_mode",
            true,
            false
        ); !cfg_res) {
        rollback();
        return cfg_res;
    }

    (void)audit_log_.record(
        request.organisation_id,
        request.leader_account_id,
        "organisation",
        "bootstrap",
        request.organisation_id.value,
        AuditOutcome::Succeeded,
        "Initialised organisation and authorised leader account"
    );

    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::define_role(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    RoleId role_id,
    std::string display_name,
    std::set<Permission> permissions
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::RoleManage,
            role_id.value
        ); !auth) {
        return auth;
    }

    for (const Permission p : permissions) {
        if (requires_human_authority(p)) {
            if (auto ag = require_permission(
                    organisation_id,
                    actor_account_id,
                    Permission::AuthorityGrant,
                    role_id.value
                ); !ag) {
                return ag;
            }
            break;
        }
    }

    if (auto cov = ensure_actor_covers_permissions(organisation_id, actor_account_id, permissions);
        !cov) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "define_role",
            role_id.value,
            cov.error().message
        );
        return cov;
    }

    const std::string role_id_label = role_id.value;
    auto res = access_.define_role(
        std::move(role_id),
        organisation_id,
        std::move(display_name),
        std::move(permissions)
    );
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "define_role",
            role_id_label,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "access",
        "define_role",
        role_id_label,
        AuditOutcome::Succeeded,
        "Defined role"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::assign_role(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id,
    const RoleId& role_id
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::RoleManage,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    const auto role = access_.find_role(organisation_id, role_id);
    if (!role.has_value()) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "assign_role",
            target_account_id.value,
            "Role not found in organisation"
        );
        return VoidResult::err(ErrorCode::NotFound, "Role not found in organisation");
    }

    if (access_.role_requires_human_authority(organisation_id, role_id)) {
        if (auto ag = require_permission(
                organisation_id,
                actor_account_id,
                Permission::AuthorityGrant,
                target_account_id.value
            ); !ag) {
            return ag;
        }
    }

    if (auto cov = ensure_actor_covers_permissions(
            organisation_id,
            actor_account_id,
            role->permissions
        ); !cov) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "assign_role",
            target_account_id.value,
            cov.error().message
        );
        return cov;
    }

    auto res = access_.assign_role(identities_, organisation_id, target_account_id, role_id);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "assign_role",
            target_account_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "access",
        "assign_role",
        target_account_id.value,
        AuditOutcome::Succeeded,
        "Assigned role '" + role_id.value + "'"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::revoke_role(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id,
    const RoleId& role_id
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::RoleManage,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    const auto role = access_.find_role(organisation_id, role_id);
    if (!role.has_value()) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "revoke_role",
            target_account_id.value,
            "Role not found in organisation"
        );
        return VoidResult::err(ErrorCode::NotFound, "Role not found in organisation");
    }

    if (access_.role_requires_human_authority(organisation_id, role_id)) {
        if (auto ag = require_permission(
                organisation_id,
                actor_account_id,
                Permission::AuthorityGrant,
                target_account_id.value
            ); !ag) {
            return ag;
        }
    }

    if (role->permissions.contains(Permission::AuthorityGrant) &&
        access_.evaluate(identities_, organisation_id, target_account_id, Permission::AuthorityGrant) ==
            AccessDecision::Allowed &&
        access_.count_active_holders_with_permission(
            identities_,
            organisation_id,
            Permission::AuthorityGrant
        ) <= 1U) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "revoke_role",
            target_account_id.value,
            "Cannot remove AuthorityGrant from the last active authority holder"
        );
        return VoidResult::err(
            ErrorCode::LastAuthorityHolder,
            "Cannot remove AuthorityGrant from the last active authority holder"
        );
    }

    auto res = access_.revoke_role(organisation_id, target_account_id, role_id);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "access",
            "revoke_role",
            target_account_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "access",
        "revoke_role",
        target_account_id.value,
        AuditOutcome::Succeeded,
        "Revoked role '" + role_id.value + "'"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::provision_employee(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    AccountId employee_id,
    std::string display_name,
    std::string email,
    const RoleId& initial_role_id,
    ActorKind actor_kind
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            employee_id.value
        ); !auth) {
        return auth;
    }

    if (auto role_auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::RoleManage,
            employee_id.value
        ); !role_auth) {
        return role_auth;
    }

    const auto role = access_.find_role(organisation_id, initial_role_id);
    if (!role.has_value()) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "provision_employee",
            employee_id.value,
            "Initial role not found in organisation"
        );
        return VoidResult::err(ErrorCode::NotFound, "Initial role not found in organisation");
    }

    if (access_.role_requires_human_authority(organisation_id, initial_role_id)) {
        if (auto ag = require_permission(
                organisation_id,
                actor_account_id,
                Permission::AuthorityGrant,
                employee_id.value
            ); !ag) {
            return ag;
        }
    }

    if (auto cov = ensure_actor_covers_permissions(
            organisation_id,
            actor_account_id,
            role->permissions
        ); !cov) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "provision_employee",
            employee_id.value,
            cov.error().message
        );
        return cov;
    }

    auto id_snap = identities_.snapshot();
    auto access_snap = access_.snapshot();
    auto rollback = [&]() {
        identities_.restore(std::move(id_snap));
        access_.restore(std::move(access_snap));
    };

    if (auto invite_res = identities_.invite_account(
            employee_id,
            organisation_id,
            std::move(display_name),
            std::move(email),
            actor_kind
        ); !invite_res) {
        rollback();
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "provision_employee",
            employee_id.value,
            invite_res.error().message
        );
        return invite_res;
    }

    if (auto assign_res = access_.assign_role(
            identities_,
            organisation_id,
            employee_id,
            initial_role_id
        ); !assign_res) {
        rollback();
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "provision_employee",
            employee_id.value,
            assign_res.error().message
        );
        return assign_res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "identity",
        "provision_employee",
        employee_id.value,
        AuditOutcome::Succeeded,
        "Invited account with role '" + initial_role_id.value + "'"
    );

    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::verify_employee_identity(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id,
    IdentityVerificationStatus method
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    auto res = identities_.verify_account_identity(organisation_id, target_account_id, method);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "verify_employee_identity",
            target_account_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "identity",
        "verify_employee_identity",
        target_account_id.value,
        AuditOutcome::Succeeded,
        "Identity verified"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::activate_employee_account(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    auto res = identities_.activate_account(organisation_id, target_account_id);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "activate_employee_account",
            target_account_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "identity",
        "activate_employee_account",
        target_account_id.value,
        AuditOutcome::Succeeded,
        "Account activated"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::suspend_employee_account(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    if (access_.evaluate(identities_, organisation_id, target_account_id, Permission::AuthorityGrant) ==
            AccessDecision::Allowed &&
        access_.count_active_holders_with_permission(
            identities_,
            organisation_id,
            Permission::AuthorityGrant
        ) <= 1U) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "suspend_employee_account",
            target_account_id.value,
            "Cannot suspend the last active AuthorityGrant holder"
        );
        return VoidResult::err(
            ErrorCode::LastAuthorityHolder,
            "Cannot suspend the last active AuthorityGrant holder"
        );
    }

    auto res = identities_.suspend_account(organisation_id, target_account_id);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "suspend_employee_account",
            target_account_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "identity",
        "suspend_employee_account",
        target_account_id.value,
        AuditOutcome::Succeeded,
        "Account suspended"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::revoke_employee_access(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const AccountId& target_account_id,
    std::string reason
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            target_account_id.value
        ); !auth) {
        return auth;
    }

    const auto target_perms = access_.effective_permissions(organisation_id, target_account_id);
    if (target_perms.contains(Permission::AuthorityGrant) ||
        target_perms.contains(Permission::FinancialApprove)) {
        if (auto ag = require_permission(
                organisation_id,
                actor_account_id,
                Permission::AuthorityGrant,
                target_account_id.value
            ); !ag) {
            return ag;
        }
    }

    if (access_.evaluate(identities_, organisation_id, target_account_id, Permission::AuthorityGrant) ==
            AccessDecision::Allowed &&
        access_.count_active_holders_with_permission(
            identities_,
            organisation_id,
            Permission::AuthorityGrant
        ) <= 1U) {
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "revoke_employee_access",
            target_account_id.value,
            "Cannot revoke the last active AuthorityGrant holder"
        );
        return VoidResult::err(
            ErrorCode::LastAuthorityHolder,
            "Cannot revoke the last active AuthorityGrant holder"
        );
    }

    auto id_snap = identities_.snapshot();
    auto access_snap = access_.snapshot();
    auto rollback = [&]() {
        identities_.restore(std::move(id_snap));
        access_.restore(std::move(access_snap));
    };

    if (auto revoke_res = identities_.revoke_account(
            organisation_id,
            target_account_id,
            reason
        ); !revoke_res) {
        rollback();
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "revoke_employee_access",
            target_account_id.value,
            revoke_res.error().message
        );
        return revoke_res;
    }

    if (auto role_res = access_.revoke_all_roles(organisation_id, target_account_id); !role_res) {
        rollback();
        record_failure(
            organisation_id,
            actor_account_id,
            "identity",
            "revoke_employee_access",
            target_account_id.value,
            role_res.error().message
        );
        return role_res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "identity",
        "revoke_employee_access",
        target_account_id.value,
        AuditOutcome::Succeeded,
        std::move(reason)
    );

    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::register_device(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    DeviceId device_id,
    AccountId owner_account_id,
    std::string device_name,
    foundation::TargetPlatform platform
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::EmployeeProvision,
            device_id.value
        ); !auth) {
        return auth;
    }

    auto res = identities_.register_device(
        device_id,
        organisation_id,
        std::move(owner_account_id),
        std::move(device_name),
        platform
    );
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "device",
            "register_device",
            device_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "device",
        "register_device",
        device_id.value,
        AuditOutcome::Succeeded,
        "Registered device"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::revoke_device(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const DeviceId& device_id
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::SecurityManage,
            device_id.value
        ); !auth) {
        return auth;
    }

    auto res = identities_.revoke_device(organisation_id, device_id);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "device",
            "revoke_device",
            device_id.value,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "device",
        "revoke_device",
        device_id.value,
        AuditOutcome::Succeeded,
        "Revoked device"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::set_organisation_config(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    std::string key,
    ConfigValue value,
    bool locked
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::OrganisationConfigure,
            key
        ); !auth) {
        return auth;
    }

    auto res = configuration_.set_organisation(organisation_id, key, std::move(value), locked);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "configuration",
            "set_organisation_config",
            key,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "configuration",
        "set_organisation_config",
        key,
        AuditOutcome::Succeeded,
        locked ? "Set locked organisation configuration" : "Set organisation configuration"
    );
    return VoidResult::ok(Unit{});
}

VoidResult UniversalCore::set_local_node_config(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    std::string key,
    ConfigValue value,
    bool locked
) {
    if (auto auth = require_permission(
            organisation_id,
            actor_account_id,
            Permission::OrganisationConfigure,
            key
        ); !auth) {
        return auth;
    }

    auto res = configuration_.set_local_node(key, std::move(value), locked);
    if (!res) {
        record_failure(
            organisation_id,
            actor_account_id,
            "configuration",
            "set_local_node_config",
            key,
            res.error().message
        );
        return res;
    }

    (void)audit_log_.record(
        organisation_id,
        actor_account_id,
        "configuration",
        "set_local_node_config",
        key,
        AuditOutcome::Succeeded,
        locked ? "Set locked local node configuration" : "Set local node configuration"
    );
    return VoidResult::ok(Unit{});
}

AccessDecision UniversalCore::authorize(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    Permission permission,
    std::string_view action_target
) {
    const AccessDecision decision =
        access_.evaluate(identities_, organisation_id, actor_account_id, permission);

    if (is_valid_key_part(organisation_id.value)) {
        (void)audit_log_.record(
            organisation_id,
            actor_account_id,
            "access",
            std::string{to_string(permission)},
            std::string{action_target},
            decision == AccessDecision::Allowed ? AuditOutcome::Succeeded : AuditOutcome::Denied,
            std::string{to_string(decision)}
        );
    }

    return decision;
}

VoidResult UniversalCore::register_service(ServiceDescriptor descriptor) {
    return services_.register_service(std::move(descriptor));
}

VoidResult UniversalCore::start_service(const ServiceId& id) {
    return services_.start_service(id);
}

VoidResult UniversalCore::mark_service_degraded(const ServiceId& id, std::string detail) {
    return services_.mark_degraded(id, std::move(detail));
}

VoidResult UniversalCore::mark_service_failed(const ServiceId& id, std::string detail) {
    return services_.mark_failed(id, std::move(detail));
}

VoidResult UniversalCore::stop_service(const ServiceId& id) {
    return services_.stop_service(id);
}

VoidResult UniversalCore::register_service_handler(
    const ServiceId& service_id,
    std::string topic,
    ServiceRequestHandler handler
) {
    return service_bus_.register_handler(service_id, std::move(topic), std::move(handler));
}

Result<ServiceResponse> UniversalCore::send_service_request(ServiceMessage message) {
    return service_bus_.send_request(std::move(message));
}

Result<std::uint64_t> UniversalCore::subscribe_service_event(
    ServiceId subscriber_service,
    std::string topic,
    ServiceEventHandler handler
) {
    return service_bus_.subscribe(std::move(subscriber_service), std::move(topic), std::move(handler));
}

void UniversalCore::unsubscribe_service_event(std::uint64_t subscription_id) {
    service_bus_.unsubscribe(subscription_id);
}

VoidResult UniversalCore::enqueue_service_event(ServiceMessage message) {
    return service_bus_.enqueue_event(std::move(message));
}

Result<std::size_t> UniversalCore::flush_service_events() {
    return service_bus_.flush_events();
}

VoidResult UniversalCore::require_permission(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    Permission permission,
    std::string_view action_target
) {
    const AccessDecision decision =
        authorize(organisation_id, actor_account_id, permission, action_target);
    if (decision == AccessDecision::Allowed) {
        return VoidResult::ok(Unit{});
    }
    return VoidResult::err(
        access_decision_to_error_code(decision),
        "Authorization denied (" + std::string{to_string(decision)} + ") for permission " +
            std::string{to_string(permission)}
    );
}

VoidResult UniversalCore::ensure_actor_covers_permissions(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    const std::set<Permission>& required_permissions
) {
    const auto actor_perms = access_.effective_permissions(organisation_id, actor_account_id);
    for (const Permission perm : required_permissions) {
        if (!actor_perms.contains(perm)) {
            return VoidResult::err(
                ErrorCode::PermissionDenied,
                "Actor cannot delegate permission they do not hold: " +
                    std::string{to_string(perm)}
            );
        }
    }
    return VoidResult::ok(Unit{});
}

void UniversalCore::record_failure(
    const OrganisationId& organisation_id,
    const AccountId& actor_account_id,
    std::string category,
    std::string action,
    std::string target,
    std::string detail
) {
    if (is_valid_key_part(organisation_id.value)) {
        (void)audit_log_.record(
            organisation_id,
            actor_account_id,
            std::move(category),
            std::move(action),
            std::move(target),
            AuditOutcome::Failed,
            std::move(detail)
        );
    }
}

} // namespace mindweave::core
