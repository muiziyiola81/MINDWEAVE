#include "mindweave/core/universal_core.hpp"
#include "test_runner.hpp"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace {

using mindweave::core::AccessController;
using mindweave::core::AccessDecision;
using mindweave::core::AccountId;
using mindweave::core::AccountStatus;
using mindweave::core::ActorKind;
using mindweave::core::AiDependency;
using mindweave::core::AuditLog;
using mindweave::core::AuditOutcome;
using mindweave::core::BootstrapOrganisationRequest;
using mindweave::core::ConfigEntry;
using mindweave::core::ConfigScope;
using mindweave::core::ConfigurationStore;
using mindweave::core::DeviceId;
using mindweave::core::ErrorCode;
using mindweave::core::IdentityRegistry;
using mindweave::core::IdentityVerificationStatus;
using mindweave::core::OrganisationId;
using mindweave::core::Permission;
using mindweave::core::RoleId;
using mindweave::core::ServiceCoordinator;
using mindweave::core::ServiceDescriptor;
using mindweave::core::ServiceId;
using mindweave::core::ServiceState;
using mindweave::core::UniversalCore;
using mindweave::foundation::TargetPlatform;

[[nodiscard]] BootstrapOrganisationRequest make_bootstrap(
    std::string org_id,
    std::string org_name,
    std::string leader_id,
    std::string device_id = "dev-01"
) {
    return BootstrapOrganisationRequest{
        .organisation_id = OrganisationId{std::move(org_id)},
        .organisation_name = std::move(org_name),
        .leader_account_id = AccountId{std::move(leader_id)},
        .leader_display_name = "Authorised Leader",
        .leader_email = "leader@example.org",
        .leader_device_id = DeviceId{std::move(device_id)},
        .leader_device_name = "Leader Workstation",
        .leader_platform = TargetPlatform::Linux,
    };
}

MW_TEST(configuration_store_scopes_precedence_locks_and_serialization) {
    ConfigurationStore store;

    MW_EXPECT_TRUE(store.set_system("sys.mode", std::string{"managed"}, true).has_value());
    const auto locked_update = store.set_system("sys.mode", std::string{"unmanaged"}, false);
    MW_EXPECT_TRUE(!locked_update.has_value());
    MW_EXPECT_EQ(locked_update.error().code, ErrorCode::ConfigurationLocked);

    // Reject invalid keys and scope delimiter injection in organisation_id
    MW_EXPECT_EQ(store.set_system("", true).error().code, ErrorCode::InvalidArgument);
    MW_EXPECT_EQ(store.set_system("bad\x1Fkey", true).error().code, ErrorCode::InvalidArgument);
    MW_EXPECT_EQ(
        store.set_organisation(OrganisationId{"bad\x1Forg"}, "k", true).error().code,
        ErrorCode::InvalidArgument
    );

    const OrganisationId org_a{"org-alpha"};
    const OrganisationId org_b{"org-beta"};
    MW_EXPECT_TRUE(store.set_system("timeout_sec", std::int64_t{30}, false).has_value());
    MW_EXPECT_TRUE(store.set_local_node("timeout_sec", std::int64_t{45}, false).has_value());
    MW_EXPECT_TRUE(store.set_organisation(org_a, "timeout_sec", std::int64_t{60}, false).has_value());

    // Precedence: Locked System -> Organisation -> LocalNode -> System
    MW_EXPECT_EQ(store.get_effective_int64(org_a, "timeout_sec").value(), std::int64_t{60});
    MW_EXPECT_EQ(store.get_effective_int64(org_b, "timeout_sec").value(), std::int64_t{45});
    MW_EXPECT_EQ(store.get_effective_string(org_a, "sys.mode").value(), std::string{"managed"});

    // Locked system entry overrides org entry
    MW_EXPECT_TRUE(store.set_organisation(org_a, "sys.mode", std::string{"bypass"}, false).has_value());
    MW_EXPECT_EQ(store.get_effective_string(org_a, "sys.mode").value(), std::string{"managed"});

    // Version bumps on unlocked overwrite + subscription notification
    int callback_count = 0;
    ConfigScope last_scope = ConfigScope::System;
    const auto sub_id = store.subscribe([&](const ConfigEntry& entry) {
        ++callback_count;
        last_scope = entry.scope;
    });
    MW_EXPECT_TRUE(store.set_organisation(org_a, "timezone", std::string{"UTC\tline\n1"}).has_value());
    MW_EXPECT_TRUE(store.set_organisation(org_a, "timezone", std::string{"Europe/London"}).has_value());
    MW_EXPECT_EQ(callback_count, 2);
    MW_EXPECT_EQ(last_scope, ConfigScope::Organisation);
    MW_EXPECT_EQ(store.get_organisation(org_a, "timezone")->metadata.version, 2ULL);
    store.unsubscribe(sub_id);

    // Round-trip serialization/deserialization
    const std::string encoded = store.serialize();
    ConfigurationStore reloaded;
    MW_EXPECT_TRUE(reloaded.load_serialized(encoded).has_value());
    MW_EXPECT_EQ(reloaded.get_effective_string(org_a, "timezone").value(), std::string{"Europe/London"});
    MW_EXPECT_EQ(reloaded.get_effective_int64(org_a, "timeout_sec").value(), std::int64_t{60});
    MW_EXPECT_TRUE(reloaded.get_system("sys.mode")->locked);

    // Snapshot cannot overwrite an already-locked entry
    MW_EXPECT_EQ(
        reloaded.load_serialized("MWCFG1\nsys\t\tsys.mode\t0\t9\ts\toverride\n").error().code,
        ErrorCode::ConfigurationLocked
    );
    MW_EXPECT_EQ(
        reloaded.load_serialized("INVALID_HEADER\n").error().code,
        ErrorCode::InvalidArgument
    );
}

MW_TEST(bootstrap_atomicity_and_cross_org_isolation) {
    UniversalCore core;

    // Invalid device name with non-empty device ID must fail without leaving partial org state
    const auto bad_boot = core.bootstrap_organisation(BootstrapOrganisationRequest{
        .organisation_id = OrganisationId{"org-partial"},
        .organisation_name = "Partial Org",
        .leader_account_id = AccountId{"acc-l"},
        .leader_display_name = "Leader",
        .leader_email = "l@example.org",
        .leader_device_id = DeviceId{"dev-bad"},
        .leader_device_name = "",
        .leader_platform = TargetPlatform::Linux,
    });
    MW_EXPECT_TRUE(!bad_boot.has_value());
    MW_EXPECT_TRUE(!core.identities().find_organisation(OrganisationId{"org-partial"}).has_value());

    const OrganisationId hospital_id{"org-charity-hospital"};
    const OrganisationId clinic_id{"org-private-clinic"};
    const AccountId hospital_leader{"acc-leader-1"};
    const AccountId clinic_leader{"acc-leader-2"};

    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-charity-hospital", "Free Care General Hospital", "acc-leader-1", "dev-win-01")
    ).has_value());
    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-private-clinic", "Metro Specialist Clinic", "acc-leader-2", "dev-lin-01")
    ).has_value());

    // Duplicate org rejected
    MW_EXPECT_EQ(
        core.bootstrap_organisation(
            make_bootstrap("org-charity-hospital", "Duplicate", "acc-dup", "dev-dup")
        ).error().code,
        ErrorCode::AlreadyExists
    );

    // Leader authorized in own organisation
    MW_EXPECT_EQ(
        core.authorize(hospital_id, hospital_leader, Permission::OrganisationConfigure, "org"),
        AccessDecision::Allowed
    );

    // Cross-organisation and unknown-organisation decisions are distinct
    MW_EXPECT_EQ(
        core.authorize(clinic_id, hospital_leader, Permission::RecordsRead, "clinic-records"),
        AccessDecision::DeniedCrossOrganisation
    );
    MW_EXPECT_EQ(
        core.authorize(OrganisationId{"org-does-not-exist"}, hospital_leader, Permission::RecordsRead),
        AccessDecision::DeniedUnknownOrganisation
    );
    MW_EXPECT_EQ(
        core.authorize(hospital_id, AccountId{"acc-ghost"}, Permission::RecordsRead),
        AccessDecision::DeniedUnknownAccount
    );
}

MW_TEST(verification_required_before_activation_and_separated_from_financial_authority) {
    UniversalCore core;
    const OrganisationId org_id{"org-hospital"};
    const AccountId leader_id{"acc-director"};
    const AccountId staff_id{"acc-nurse-01"};

    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-hospital", "Community Care", "acc-director")
    ).has_value());

    const RoleId staff_role{"role.clinical_staff"};
    MW_EXPECT_TRUE(core.define_role(
        org_id,
        leader_id,
        staff_role,
        "Clinical Staff",
        {Permission::WorkspaceAccess, Permission::RecordsRead}
    ).has_value());

    MW_EXPECT_TRUE(core.provision_employee(
        org_id,
        leader_id,
        staff_id,
        "Samira Khan",
        "samira@care.example",
        staff_role
    ).has_value());

    // Activating an unverified account must fail
    const auto premature_activate = core.activate_employee_account(org_id, leader_id, staff_id);
    MW_EXPECT_TRUE(!premature_activate.has_value());
    MW_EXPECT_EQ(premature_activate.error().code, ErrorCode::UnverifiedAccount);

    // Verification succeeds, activation succeeds, financial authority remains denied
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id,
        leader_id,
        staff_id,
        IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, staff_id).has_value());

    MW_EXPECT_EQ(
        core.authorize(org_id, staff_id, Permission::WorkspaceAccess),
        AccessDecision::Allowed
    );
    MW_EXPECT_EQ(
        core.authorize(org_id, staff_id, Permission::FinancialApprove),
        AccessDecision::DeniedNoPermission
    );
}

MW_TEST(privilege_escalation_in_provision_employee_is_blocked) {
    UniversalCore core;
    const OrganisationId org_id{"org-secure"};
    const AccountId leader_id{"acc-ceo"};
    const AccountId hr_id{"acc-hr"};

    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-secure", "Secure Org", "acc-ceo")
    ).has_value());

    const RoleId hr_role{"role.hr_only"};
    MW_EXPECT_TRUE(core.define_role(
        org_id,
        leader_id,
        hr_role,
        "HR Provisioner",
        {Permission::EmployeeProvision, Permission::WorkspaceAccess}
    ).has_value());

    const RoleId member_role{"role.member"};
    MW_EXPECT_TRUE(core.define_role(
        org_id,
        leader_id,
        member_role,
        "Member",
        {Permission::WorkspaceAccess}
    ).has_value());

    MW_EXPECT_TRUE(core.provision_employee(
        org_id, leader_id, hr_id, "HR Lead", "hr@secure.example", hr_role
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id, leader_id, hr_id, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, hr_id).has_value());

    // HR without RoleManage cannot provision any account with a role
    const auto attempt_member = core.provision_employee(
        org_id, hr_id, AccountId{"acc-new-1"}, "New User", "u@secure.example", member_role
    );
    MW_EXPECT_TRUE(!attempt_member.has_value());
    MW_EXPECT_EQ(attempt_member.error().code, ErrorCode::PermissionDenied);

    // Even a manager with EmployeeProvision + RoleManage (without AuthorityGrant) cannot assign org.leader
    const RoleId mgr_role{"role.manager"};
    MW_EXPECT_TRUE(core.define_role(
        org_id,
        leader_id,
        mgr_role,
        "Manager",
        {Permission::EmployeeProvision, Permission::RoleManage, Permission::WorkspaceAccess}
    ).has_value());
    // Note: define_role above succeeded because leader holds AuthorityGrant; now test assignment block
    const AccountId mgr_id{"acc-mgr"};
    MW_EXPECT_TRUE(core.provision_employee(
        org_id, leader_id, mgr_id, "Manager", "mgr@secure.example", mgr_role
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id, leader_id, mgr_id, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, mgr_id).has_value());

    const auto escalate = core.provision_employee(
        org_id, mgr_id, AccountId{"acc-escalated"}, "Fake Leader", "f@secure.example", RoleId{"org.leader"}
    );
    MW_EXPECT_TRUE(!escalate.has_value());
    MW_EXPECT_EQ(escalate.error().code, ErrorCode::PermissionDenied);
    // Ensure failed provision rolled back cleanly (account was NOT left in registry)
    MW_EXPECT_TRUE(!core.identities().find_account(org_id, AccountId{"acc-escalated"}).has_value());
}

MW_TEST(non_human_actors_blocked_from_all_governance_and_human_authority_permissions) {
    UniversalCore core;
    const OrganisationId org_id{"org-enterprise"};
    const AccountId leader_id{"acc-ceo"};
    const AccountId ai_id{"acc-ai-advisor"};
    const AccountId svc_id{"acc-auto-svc"};

    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-enterprise", "Enterprise Ops", "acc-ceo")
    ).has_value());

    const RoleId analyst_role{"role.ai_analyst"};
    MW_EXPECT_TRUE(core.define_role(
        org_id,
        leader_id,
        analyst_role,
        "AI Analyst",
        {Permission::RecordsRead, Permission::FinancialPropose}
    ).has_value());

    MW_EXPECT_TRUE(core.provision_employee(
        org_id, leader_id, ai_id, "AI Advisor", "ai@internal", analyst_role, ActorKind::AiEngine
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id, leader_id, ai_id, IdentityVerificationStatus::VerifiedViaRecoveryMethod
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, ai_id).has_value());

    MW_EXPECT_TRUE(core.provision_employee(
        org_id, leader_id, svc_id, "Sync Worker", "svc@internal", analyst_role, ActorKind::AutomatedService
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id, leader_id, svc_id, IdentityVerificationStatus::VerifiedViaRecoveryMethod
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, svc_id).has_value());

    // Governance/security/provisioning roles must be denied to both AI and AutomatedService actors
    for (const Permission forbidden : {
             Permission::OrganisationConfigure,
             Permission::EmployeeProvision,
             Permission::RoleManage,
             Permission::AuthorityGrant,
             Permission::FinancialApprove,
             Permission::SecurityManage,
         }) {
        MW_EXPECT_EQ(
            core.authorize(org_id, ai_id, forbidden),
            AccessDecision::DeniedHumanAuthorityRequired
        );
        MW_EXPECT_EQ(
            core.authorize(org_id, svc_id, forbidden),
            AccessDecision::DeniedHumanAuthorityRequired
        );
    }

    const RoleId gov_role{"role.gov_test"};
    MW_EXPECT_TRUE(core.define_role(
        org_id, leader_id, gov_role, "Security Admin", {Permission::SecurityManage}
    ).has_value());
    MW_EXPECT_EQ(
        core.assign_role(org_id, leader_id, svc_id, gov_role).error().code,
        ErrorCode::HumanAuthorityRequired
    );

    // Non-human actors retain allowed non-governance permissions
    MW_EXPECT_EQ(
        core.authorize(org_id, ai_id, Permission::FinancialPropose),
        AccessDecision::Allowed
    );
}

MW_TEST(revocation_immutability_last_leader_guard_and_audit_chain) {
    UniversalCore core;
    const OrganisationId org_id{"org-ops"};
    const AccountId leader_id{"acc-admin"};
    const AccountId employee_id{"acc-emp-42"};
    const DeviceId emp_device{"dev-emp-42"};

    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-ops", "Ops Corp", "acc-admin")
    ).has_value());

    // Cannot revoke or suspend the last active AuthorityGrant holder
    MW_EXPECT_EQ(
        core.revoke_employee_access(org_id, leader_id, leader_id, "Self revoke").error().code,
        ErrorCode::LastAuthorityHolder
    );
    MW_EXPECT_EQ(
        core.suspend_employee_account(org_id, leader_id, leader_id).error().code,
        ErrorCode::LastAuthorityHolder
    );
    MW_EXPECT_EQ(
        core.revoke_role(org_id, leader_id, leader_id, RoleId{"org.leader"}).error().code,
        ErrorCode::LastAuthorityHolder
    );

    const RoleId member_role{"role.member"};
    MW_EXPECT_TRUE(core.define_role(
        org_id, leader_id, member_role, "Member", {Permission::WorkspaceAccess, Permission::RecordsRead}
    ).has_value());
    MW_EXPECT_TRUE(core.provision_employee(
        org_id, leader_id, employee_id, "Jordan Blake", "jordan@ops.example", member_role
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        org_id, leader_id, employee_id, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(org_id, leader_id, employee_id).has_value());
    MW_EXPECT_TRUE(core.register_device(
        org_id, leader_id, emp_device, employee_id, "Jordan Laptop", TargetPlatform::Windows
    ).has_value());

    // Revoke device once succeeds; second revoke fails to protect immutable timestamp
    MW_EXPECT_TRUE(core.revoke_device(org_id, leader_id, emp_device).has_value());
    MW_EXPECT_EQ(
        core.revoke_device(org_id, leader_id, emp_device).error().code,
        ErrorCode::InvalidStateTransition
    );

    // Revoke employee disables access & clears roles while preserving history
    MW_EXPECT_TRUE(core.revoke_employee_access(
        org_id, leader_id, employee_id, "Employee offboarded"
    ).has_value());
    MW_EXPECT_EQ(
        core.authorize(org_id, employee_id, Permission::WorkspaceAccess),
        AccessDecision::DeniedInactiveAccount
    );
    MW_EXPECT_TRUE(core.access().roles_for_account(org_id, employee_id).empty());

    // Re-revoking employee cannot overwrite historical reason/timestamp
    MW_EXPECT_EQ(
        core.revoke_employee_access(org_id, leader_id, employee_id, "Overwrite attempt").error().code,
        ErrorCode::InvalidStateTransition
    );
    MW_EXPECT_EQ(
        core.identities().find_account(org_id, employee_id)->revocation_reason,
        std::string{"Employee offboarded"}
    );

    // Audit log validation & integrity chain
    AuditLog audit;
    MW_EXPECT_EQ(
        audit.record(OrganisationId{""}, leader_id, "cat", "act", "t", AuditOutcome::Succeeded).error().code,
        ErrorCode::InvalidArgument
    );
    MW_EXPECT_TRUE(core.audit_log().verify_integrity_chain());
}

MW_TEST(service_coordinator_cycles_transitive_ai_and_failure_cascading) {
    ServiceCoordinator coordinator;

    // Self-dependency rejected
    MW_EXPECT_EQ(
        coordinator.register_service(ServiceDescriptor{
            .id = ServiceId{"svc.self"},
            .display_name = "Self",
            .essential_for_baseline = true,
            .ai_dependency = AiDependency::None,
            .dependencies = {ServiceId{"svc.self"}},
        }).error().code,
        ErrorCode::CyclicDependency
    );

    // Cycle A -> B -> A rejected by validate_graph and start_service
    MW_EXPECT_TRUE(coordinator.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.a"},
        .display_name = "A",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"svc.b"}},
    }).has_value());
    MW_EXPECT_TRUE(coordinator.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.b"},
        .display_name = "B",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"svc.a"}},
    }).has_value());
    MW_EXPECT_EQ(coordinator.validate_graph().error().code, ErrorCode::CyclicDependency);
    MW_EXPECT_EQ(coordinator.start_service(ServiceId{"svc.a"}).error().code, ErrorCode::CyclicDependency);

    // Essential baseline service depending transitively on AI-required service must fail
    ServiceCoordinator ai_graph;
    MW_EXPECT_TRUE(ai_graph.register_service(ServiceDescriptor{
        .id = ServiceId{"ai.engine"},
        .display_name = "AI",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::Required,
        .dependencies = {},
    }).has_value());
    MW_EXPECT_TRUE(ai_graph.register_service(ServiceDescriptor{
        .id = ServiceId{"bridge.mid"},
        .display_name = "Bridge",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::Optional,
        .dependencies = {ServiceId{"ai.engine"}},
    }).has_value());
    MW_EXPECT_TRUE(ai_graph.register_service(ServiceDescriptor{
        .id = ServiceId{"core.bad"},
        .display_name = "Bad Core",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"bridge.mid"}},
    }).has_value());
    MW_EXPECT_EQ(ai_graph.validate_graph().error().code, ErrorCode::InvalidArgument);

    // Cascading failure and stop propagation
    ServiceCoordinator chain;
    MW_EXPECT_TRUE(chain.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.base"},
        .display_name = "Base",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {},
    }).has_value());
    MW_EXPECT_TRUE(chain.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.child"},
        .display_name = "Child",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {ServiceId{"svc.base"}},
    }).has_value());
    MW_EXPECT_TRUE(chain.start_service(ServiceId{"svc.base"}).has_value());
    MW_EXPECT_TRUE(chain.start_service(ServiceId{"svc.child"}).has_value());
    MW_EXPECT_TRUE(chain.are_all_essential_services_healthy());

    MW_EXPECT_TRUE(chain.mark_failed(ServiceId{"svc.base"}, "crash").has_value());
    MW_EXPECT_EQ(chain.status_of(ServiceId{"svc.child"})->state, ServiceState::Degraded);
    MW_EXPECT_TRUE(!chain.are_all_essential_services_healthy());

    MW_EXPECT_TRUE(chain.stop_service(ServiceId{"svc.base"}).has_value());
    MW_EXPECT_EQ(chain.status_of(ServiceId{"svc.child"})->state, ServiceState::Stopped);
    MW_EXPECT_TRUE(!chain.is_essential_core_operational());
}

MW_TEST(concurrent_core_reads_and_audit_integrity) {
    UniversalCore core;
    const OrganisationId org_id{"org-mt"};
    const AccountId leader_id{"acc-mt-leader"};
    MW_EXPECT_TRUE(core.bootstrap_organisation(
        make_bootstrap("org-mt", "Threaded Org", "acc-mt-leader")
    ).has_value());

    std::atomic<int> allowed_count{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&]() {
            for (int i = 0; i < 25; ++i) {
                if (core.authorize(org_id, leader_id, Permission::RecordsRead, "rec") ==
                    AccessDecision::Allowed) {
                    ++allowed_count;
                }
            }
        });
    }
    for (auto& w : workers) {
        w.join();
    }

    MW_EXPECT_EQ(allowed_count.load(), 100);
    MW_EXPECT_TRUE(core.audit_log().verify_integrity_chain());
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
