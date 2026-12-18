#include "mindweave/core/identity.hpp"
#include "mindweave/core/permissions.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/operations/analytics_engine.hpp"
#include "mindweave/operations/communication_service.hpp"
#include "mindweave/operations/coordination_service.hpp"
#include "mindweave/operations/document_store.hpp"
#include "mindweave/org_model/model_service.hpp"
#include "mindweave/persistence/file_model_store.hpp"
#include "mindweave/runtime/app_registry.hpp"
#include "mindweave/runtime/environment_generator.hpp"
#include "mindweave/runtime/workflow_engine.hpp"
#include "mindweave/sentinel/crypto.hpp"
#include "mindweave/sentinel/sentinel_service.hpp"
#include "mindweave/treasury/treasury_engine.hpp"
#include "mindweave/understanding/understanding_engine.hpp"
#include "test_runner.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace mindweave;
using namespace mindweave::core;
using namespace mindweave::org_model;
using namespace mindweave::persistence;
using namespace mindweave::understanding;
using namespace mindweave::runtime;
using namespace mindweave::sentinel;
using namespace mindweave::treasury;
using namespace mindweave::operations;

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name)
        : path(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void bootstrap(
    UniversalCore& core,
    const std::string& org,
    const std::string& name,
    const std::string& leader
) {
    BootstrapOrganisationRequest req;
    req.organisation_id = OrganisationId{org};
    req.organisation_name = name;
    req.leader_account_id = AccountId{leader};
    req.leader_display_name = name + " Director";
    req.leader_email = "dir@" + org + ".example";
    req.leader_device_id = DeviceId{org + "-dev-lead"};
    req.leader_device_name = "Director Laptop";
    req.leader_platform = foundation::TargetPlatform::Linux;
    MW_EXPECT_TRUE(core.bootstrap_organisation(req).has_value());
}

MW_TEST(sentinel_crypto_fips_vectors_kdf_and_authenticated_envelope) {
    // Official NIST FIPS 180-4 SHA-256 test vectors
    MW_EXPECT_EQ(
        sha256_hex(std::string_view{""}),
        std::string{"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"}
    );
    MW_EXPECT_EQ(
        sha256_hex(std::string_view{"abc"}),
        std::string{"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}
    );

    // Salted secret verifier
    const std::string v = derive_secret_verifier("CorrectHorsePIN#9", "salt-01", 200U);
    MW_EXPECT_TRUE(verify_secret_verifier("CorrectHorsePIN#9", v));
    MW_EXPECT_TRUE(!verify_secret_verifier("wrong-pin", v));

    // Authenticated envelope confidentiality + tamper detection
    const auto sealed = seal_authenticated_envelope("master-key-xyz", "nonce-123", "sensitive-backup");
    MW_EXPECT_TRUE(sealed.has_value());
    MW_EXPECT_TRUE(sealed.value().find("sensitive-backup") == std::string::npos);

    const auto opened = open_authenticated_envelope("master-key-xyz", sealed.value());
    MW_EXPECT_TRUE(opened.has_value());
    MW_EXPECT_EQ(opened.value(), std::string{"sensitive-backup"});

    // Wrong key & tampered byte rejected
    MW_EXPECT_TRUE(!open_authenticated_envelope("wrong-key", sealed.value()).has_value());
    std::string tampered = sealed.value();
    tampered.back() = (tampered.back() == 'a') ? 'b' : 'a';
    MW_EXPECT_TRUE(!open_authenticated_envelope("master-key-xyz", tampered).has_value());
}

MW_TEST(understanding_engine_distinguishes_free_paid_and_unknown_orgs) {
    OrganisationUnderstandingEngine engine;

    // 1. Free public hospital
    OrganisationDescriptionInput free_hosp;
    free_hosp.organisation_id = OrganisationId{"org-free"};
    free_hosp.proposing_actor_id = AccountId{"ai-1"};
    free_hosp.organisation_name = "Public Relief Hospital";
    free_hosp.description_text =
        "A publicly funded charity hospital with entirely free healthcare and no patient billing across 2 branches.";
    const auto free_res = engine.analyze(free_hosp);
    MW_EXPECT_TRUE(free_res.has_value());
    MW_EXPECT_TRUE(free_res.value().detects_free_service_model);
    MW_EXPECT_TRUE(!free_res.value().detects_billing_required);
    bool billing_excluded = false;
    for (const auto& c : free_res.value().proposal.suggested_capabilities) {
        if (c.key == "patient.billing" && c.status == CapabilityStatus::ExplicitlyExcluded) {
            billing_excluded = true;
        }
    }
    MW_EXPECT_TRUE(billing_excluded);

    // 2. Private fee-for-service hospital
    OrganisationDescriptionInput priv_hosp;
    priv_hosp.organisation_id = OrganisationId{"org-paid"};
    priv_hosp.proposing_actor_id = AccountId{"ai-1"};
    priv_hosp.organisation_name = "Metro Private Hospital";
    priv_hosp.description_text =
        "A private hospital requiring patient billing, payments, insurance claims, and approval workflows.";
    const auto priv_res = engine.analyze(priv_hosp);
    MW_EXPECT_TRUE(priv_res.has_value());
    MW_EXPECT_TRUE(priv_res.value().detects_billing_required);

    // 3. Unknown cooperative organisation type
    OrganisationDescriptionInput unknown_org;
    unknown_org.organisation_id = OrganisationId{"org-coop"};
    unknown_org.proposing_actor_id = AccountId{"ai-1"};
    unknown_org.organisation_name = "Riverbend Seed Collective";
    unknown_org.description_text = "A community collective preserving heirloom seeds.";
    const auto unk_res = engine.analyze(unknown_org);
    MW_EXPECT_TRUE(unk_res.has_value());
    MW_EXPECT_TRUE(!unk_res.value().ambiguities.empty());
    MW_EXPECT_TRUE(!unk_res.value().proposal.clarification_requests.empty());
}

MW_TEST(durable_file_store_persistence_versions_and_tamper_detection) {
    TempDir tmp("mindweave_file_store_test");
    UniversalCore core;
    bootstrap(core, "org-disk", "Disk Verified Org", "lead-disk");

    {
        FileOrganisationalModelStore store(tmp.path);
        OrganisationalModelService svc(core, store);
        OrganisationProfile profile;
        profile.organisation_id = OrganisationId{"org-disk"};
        profile.display_name = "Disk Verified Org";
        profile.purpose = "Durability test";
        profile.attributes["tier"] = std::string{"enterprise"};
        MW_EXPECT_TRUE(svc.create_model(
            OrganisationId{"org-disk"}, AccountId{"lead-disk"}, ModelId{"mdl-disk"}, profile
        ).has_value());

        OrganisationalUnit u;
        u.id = UnitId{"u-hq"};
        u.organisation_id = OrganisationId{"org-disk"};
        u.kind = UnitKind::Branch;
        u.name = "Main HQ";
        MW_EXPECT_TRUE(svc.upsert_unit(OrganisationId{"org-disk"}, AccountId{"lead-disk"}, u).has_value());
    }

    // Re-open fresh store instance from disk and verify exact state + history survived
    {
        FileOrganisationalModelStore reopened(tmp.path);
        MW_EXPECT_TRUE(reopened.exists(OrganisationId{"org-disk"}));
        const auto loaded = reopened.load_model(OrganisationId{"org-disk"});
        MW_EXPECT_TRUE(loaded.has_value());
        MW_EXPECT_EQ(loaded.value().version, 2U);
        MW_EXPECT_EQ(loaded.value().units.at("u-hq").name, std::string{"Main HQ"});
        MW_EXPECT_EQ(reopened.list_versions(OrganisationId{"org-disk"}).size(), 2U);

        // Tamper with latest.mwmdl on disk -> SHA-256 checksum MUST reject load
        const auto lpath = tmp.path / "org-disk" / "latest.mwmdl";
        std::string contents;
        {
            std::ifstream ifs(lpath, std::ios::binary);
            contents.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
        }
        contents.append("tampered\n");
        {
            std::ofstream ofs(lpath, std::ios::binary | std::ios::trunc);
            ofs << contents;
        }
        const auto corrupted = reopened.load_model(OrganisationId{"org-disk"});
        MW_EXPECT_TRUE(!corrupted.has_value());
        MW_EXPECT_EQ(corrupted.error().code, ErrorCode::InvalidStateTransition);
    }
}

MW_TEST(full_end_to_end_mindweave_lifecycle_and_evolution) {
    TempDir tmp("mindweave_e2e_lifecycle");
    UniversalCore core;
    FileOrganisationalModelStore model_store(tmp.path);
    OrganisationalModelService org_service(core, model_store);
    OrganisationUnderstandingEngine understanding;
    SentinelService sentinel(core);
    EnvironmentGenerator env_gen;
    AppRegistry app_registry(core);
    WorkflowEngine workflows(core);
    TreasuryEngine treasury(core, sentinel);
    CoordinationService coordination(core);
    CommunicationService comms(core);
    DocumentStore docs(core);

    // 1. Register organisation + staff + AI assistant + devices
    const OrganisationId free_org{"org-free-hosp"};
    const AccountId director{"lead-free"};
    const AccountId cfo{"cfo-free"};
    const AccountId nurse{"nurse-free"};
    const AccountId ai_actor{"ai-understand"};
    bootstrap(core, free_org.value, "City Free Hospital", director.value);

    // Provision a second human leader/CFO for dual control & financial authority transfer
    MW_EXPECT_TRUE(core.provision_employee(
        free_org, director, cfo, "Finance Director", "cfo@free.example", RoleId{"org.leader"}
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        free_org, director, cfo, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(free_org, director, cfo).has_value());

    // Provision nurse with operational permissions only (no FinancialApprove / OrgConfigure)
    MW_EXPECT_TRUE(core.define_role(
        free_org, director, RoleId{"role.clinician"}, "Clinician",
        {Permission::WorkspaceAccess, Permission::RecordsRead, Permission::RecordsWrite,
         Permission::WorkflowExecute}
    ).has_value());
    MW_EXPECT_TRUE(core.provision_employee(
        free_org, director, nurse, "Lead Nurse", "nurse@free.example", RoleId{"role.clinician"}
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        free_org, director, nurse, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(free_org, director, nurse).has_value());
    MW_EXPECT_TRUE(core.register_device(
        free_org, director, DeviceId{"dev-nurse-win"}, nurse, "Ward Laptop",
        foundation::TargetPlatform::Windows
    ).has_value());

    // Provision AI engine with non-human RecordsRead/Write role only
    MW_EXPECT_TRUE(core.define_role(
        free_org, director, RoleId{"role.ai"}, "AI Suggester",
        {Permission::RecordsRead, Permission::RecordsWrite}
    ).has_value());
    MW_EXPECT_TRUE(core.provision_employee(
        free_org, director, ai_actor, "Understanding Engine", "ai@free.example",
        RoleId{"role.ai"}, ActorKind::AiEngine
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        free_org, director, ai_actor, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(free_org, director, ai_actor).has_value());

    // 2. Create model & run Understanding Engine proposal submission
    OrganisationProfile prof;
    prof.organisation_id = free_org;
    prof.display_name = "City Free Hospital";
    prof.purpose = "Universal free care";
    MW_EXPECT_TRUE(org_service.create_model(free_org, director, ModelId{"mdl-free"}, prof).has_value());

    OrganisationDescriptionInput desc;
    desc.organisation_id = free_org;
    desc.proposing_actor_id = ai_actor;
    desc.organisation_name = "City Free Hospital";
    desc.description_text =
        "Public charity hospital with free healthcare, no patient billing, grant funding, "
        "clinical records, approval workflows, and two regional branch clinics.";
    const auto analyzed = understanding.analyze_and_submit(desc, org_service);
    MW_EXPECT_TRUE(analyzed.has_value());

    // Add branch units, financial model (billing_required=false), activity, and mandatory policy
    OrganisationalUnit b1;
    b1.id = UnitId{"u-central"};
    b1.organisation_id = free_org;
    b1.kind = UnitKind::Branch;
    b1.name = "Central Hospital";
    OrganisationalUnit b2;
    b2.id = UnitId{"u-east"};
    b2.organisation_id = free_org;
    b2.kind = UnitKind::Branch;
    b2.name = "Eastside Clinic";
    MW_EXPECT_TRUE(org_service.upsert_unit(free_org, director, b1).has_value());
    MW_EXPECT_TRUE(org_service.upsert_unit(free_org, director, b2).has_value());

    FinancialOperatingModel fm;
    fm.id = FinancialModelId{"fm-free"};
    fm.organisation_id = free_org;
    fm.mode = FinancialMode::GrantAndDonation;
    fm.currency_code = "USD";
    fm.billing_required = false;
    fm.accepts_grants_or_donations = true;
    fm.human_approval_required_for_payments = true;
    MW_EXPECT_TRUE(org_service.set_financial_model(free_org, director, fm).has_value());

    ActivityDefinition intake;
    intake.id = ActivityId{"act-intake"};
    intake.organisation_id = free_org;
    intake.owning_unit_id = UnitId{"u-central"};
    intake.name = "Patient Intake";
    MW_EXPECT_TRUE(org_service.upsert_activity(free_org, director, intake).has_value());

    PolicyRule privacy;
    privacy.id = PolicyId{"pol-privacy"};
    privacy.organisation_id = free_org;
    privacy.name = "Clinical Record Confidentiality";
    privacy.enforcement = PolicyEnforcement::Mandatory;
    MW_EXPECT_TRUE(org_service.upsert_policy(free_org, director, privacy).has_value());

    // Human confirms clinical records capability & approves model
    MW_EXPECT_TRUE(org_service.confirm_capability_status(
        free_org, director, CapabilityId{"cap-u-records"},
        CapabilityStatus::RequiredConfirmed, "Confirmed by director"
    ).has_value());
    MW_EXPECT_TRUE(org_service.approve_model(free_org, director).has_value());

    const auto approved = org_service.get_model(free_org, director);
    MW_EXPECT_TRUE(approved.has_value());
    const auto readiness = org_service.readiness_summary(free_org, director);
    const auto validation = org_service.validate_model(free_org, director);

    // 3. Generate Dynamic Environment (verify billing is EXCLUDED, records ENABLED)
    MW_EXPECT_TRUE(env_gen.plan_environment(approved.value(), readiness.value()).has_value());
    MW_EXPECT_TRUE(env_gen.is_module_enabled(free_org, "records.case_management"));
    MW_EXPECT_TRUE(!env_gen.is_module_enabled(free_org, "patient.billing"));

    // Permission-scoped navigation: nurse does not see Sentinel/Treasury
    const auto nurse_nav = env_gen.navigation_for_permissions(
        free_org, core.access().effective_permissions(free_org, nurse)
    );
    bool nurse_sees_treasury = false;
    for (const auto& item : nurse_nav) {
        if (item.module_key.find("treasury") != std::string::npos) nurse_sees_treasury = true;
    }
    MW_EXPECT_TRUE(!nurse_sees_treasury);

    // 4. Safe Declarative App Generation (block script injection, approve valid draft)
    DeclarativeAppManifest malicious;
    malicious.app_id = "app-evil";
    malicious.organisation_id = free_org;
    malicious.name = "<script>alert(1)</script>";
    malicious.screens.push_back(AppScreenDefinition{"s1", "Bad", "form", {}, Permission::WorkspaceAccess});
    const auto rejected_app = app_registry.register_app_proposal(free_org, director, malicious);
    MW_EXPECT_TRUE(!rejected_app.has_value());

    MW_EXPECT_TRUE(app_registry.plan_custom_applications(approved.value()).has_value());
    const auto apps = app_registry.list_apps(free_org);
    MW_EXPECT_TRUE(!apps.empty());
    MW_EXPECT_TRUE(!app_registry.approve_app(free_org, ai_actor, apps[0].app_id).has_value());
    MW_EXPECT_TRUE(app_registry.approve_app(free_org, director, apps[0].app_id).has_value());
    const auto active_app = app_registry.get_app(free_org, nurse, apps[0].app_id);
    MW_EXPECT_TRUE(active_app.has_value());
    MW_EXPECT_EQ(active_app.value().status, AppLifecycleStatus::Active);

    // 5. Workflow Execution (sync, pause on human gate, block AI, recover failed run)
    MW_EXPECT_TRUE(workflows.sync_activities_and_policies(approved.value()).has_value());
    const auto started = workflows.start_workflow(free_org, nurse, "wf-act-intake", "run-1");
    MW_EXPECT_TRUE(started.has_value());
    const auto paused = workflows.advance_run(free_org, nurse, "run-1");
    MW_EXPECT_TRUE(paused.has_value());
    MW_EXPECT_EQ(paused.value().status, WorkflowRunStatus::WaitingHumanApproval);
    MW_EXPECT_TRUE(!workflows.approve_step(free_org, ai_actor, "run-1", "review").has_value());
    MW_EXPECT_TRUE(workflows.approve_step(free_org, director, "run-1", "review").has_value());
    const auto finished = workflows.advance_run(free_org, nurse, "run-1");
    MW_EXPECT_TRUE(finished.has_value());
    MW_EXPECT_EQ(finished.value().status, WorkflowRunStatus::Completed);

    // 6. Multi-Branch Coordination & Offline Sync (idempotency + conflict detection)
    std::vector<OrganisationalUnit> unit_vec{b1, b2};
    MW_EXPECT_TRUE(coordination.sync_branch_topology(free_org, unit_vec).has_value());
    MW_EXPECT_TRUE(coordination.set_branch_online(free_org, "u-east", false).has_value());
    SyncOperation op1{"op-1", free_org, "u-east", DeviceId{"dev-nurse-win"}, "patient:42", 0, "admit",
                      SyncOpStatus::QueuedOffline, 0};
    MW_EXPECT_TRUE(coordination.enqueue_sync_operation(free_org, nurse, op1).has_value());
    // Duplicate & conflicting op while online on central
    SyncOperation op_conflict{"op-2", free_org, "u-central", DeviceId{"dev-nurse-win"}, "patient:42", 0,
                              "other-edit", SyncOpStatus::QueuedOffline, 0};
    MW_EXPECT_TRUE(coordination.enqueue_sync_operation(free_org, nurse, op_conflict).has_value());
    MW_EXPECT_TRUE(coordination.set_branch_online(free_org, "u-east", true).has_value());
    const auto flushed = coordination.flush_sync_queue(free_org);
    MW_EXPECT_TRUE(flushed.has_value());
    MW_EXPECT_EQ(flushed.value().applied, 1U);
    MW_EXPECT_EQ(flushed.value().conflicts, 1U);

    // Duplicate replay ignored
    MW_EXPECT_TRUE(coordination.enqueue_sync_operation(free_org, nurse, op1).has_value());
    const auto replay = coordination.flush_sync_queue(free_org);
    MW_EXPECT_TRUE(replay.has_value());
    MW_EXPECT_EQ(replay.value().duplicates, 1U);

    // 7. Communications (announcement restricted; normal post works)
    MW_EXPECT_TRUE(comms.create_channel(free_org, director, "ch-ops").has_value());
    MW_EXPECT_TRUE(!comms.post_message(free_org, nurse, "ch-ops", "Fake", true).has_value());
    MW_EXPECT_TRUE(comms.post_message(free_org, director, "ch-ops", "Shift change", true).has_value());
    MW_EXPECT_TRUE(comms.post_message(free_org, nurse, "ch-ops", "Ward ready", false).has_value());

    // 8. Documents & Records (versioning, SHA-256, legal hold, soft-delete/restore, search)
    MW_EXPECT_TRUE(docs.put_document(
        free_org, director, "doc-policy", "Hospital Charter", "Free care for all citizens",
        {"charter", "public"}, "permanent", true
    ).has_value());
    MW_EXPECT_TRUE(docs.put_document(
        free_org, director, "doc-policy", "Hospital Charter", "Free care for all citizens v2",
        {"charter", "public"}, "permanent", true
    ).has_value());
    MW_EXPECT_TRUE(docs.verify_document_integrity(free_org, "doc-policy"));
    MW_EXPECT_TRUE(!docs.soft_delete_document(free_org, director, "doc-policy").has_value()); // legal hold!
    const auto found = docs.search_documents(free_org, nurse, "citizens");
    MW_EXPECT_TRUE(found.has_value());
    MW_EXPECT_EQ(found.value().size(), 1U);
    MW_EXPECT_EQ(found.value()[0].versions.size(), 2U);

    // 9. Treasury (free hospital rejects billing, dual control, step-up PIN+face, lockdown, transfer)
    MW_EXPECT_TRUE(treasury.configure_financial_model(free_org, fm).has_value());
    MW_EXPECT_TRUE(treasury.register_step_up_credential(free_org, director, "1234-pin", "salt-d", true).has_value());
    MW_EXPECT_TRUE(treasury.register_step_up_credential(free_org, cfo, "5678-pin", "salt-c", true).has_value());
    MW_EXPECT_TRUE(treasury.set_designated_financial_authority(free_org, director, director).has_value());
    MW_EXPECT_TRUE(treasury.set_dual_control_required(free_org, director, true).has_value());

    MW_EXPECT_TRUE(treasury.create_account(
        free_org, director, LedgerAccount{"acct-grant", free_org, "Public Grant Cash", AccountType::Asset, "USD", 500000, true}
    ).has_value());
    MW_EXPECT_TRUE(treasury.create_account(
        free_org, director, LedgerAccount{"acct-supplies", free_org, "Medical Supplies", AccountType::Expense, "USD", 0, true}
    ).has_value());

    // Patient billing proposal MUST be rejected on free public hospital
    PaymentProposal bad_bill;
    bad_bill.payment_id = "pay-bill-1";
    bad_bill.organisation_id = free_org;
    bad_bill.category = PaymentCategory::PatientOrCustomerBilling;
    bad_bill.source_account_id = "acct-grant";
    bad_bill.destination_account_id = "acct-supplies";
    bad_bill.amount_minor = 10000;
    MW_EXPECT_TRUE(!treasury.propose_payment(free_org, director, bad_bill).has_value());

    // Valid grant vendor payment proposed by CFO, approved by Director with PIN + face attestation
    PaymentProposal pay;
    pay.payment_id = "pay-med-1";
    pay.organisation_id = free_org;
    pay.category = PaymentCategory::VendorExpense;
    pay.source_account_id = "acct-grant";
    pay.destination_account_id = "acct-supplies";
    pay.counterparty = "MedSupply Co";
    pay.description = "Emergency bandages";
    pay.amount_minor = 25000;
    MW_EXPECT_TRUE(treasury.propose_payment(free_org, cfo, pay).has_value());
    // Missing face attestation rejected
    MW_EXPECT_TRUE(!treasury.approve_payment(free_org, director, "pay-med-1", StepUpProof{"1234-pin", false}).has_value());
    // Valid step-up proof succeeds and records ExternalSettlementRequired
    const auto approved_pay = treasury.approve_payment(
        free_org, director, "pay-med-1", StepUpProof{"1234-pin", true}
    );
    MW_EXPECT_TRUE(approved_pay.has_value());
    MW_EXPECT_EQ(approved_pay.value().settlement_status, std::string{"ExternalSettlementRequired"});
    MW_EXPECT_EQ(treasury.get_account(free_org, "acct-grant").value().balance_minor, 475000);
    MW_EXPECT_EQ(treasury.get_account(free_org, "acct-supplies").value().balance_minor, 25000);
    MW_EXPECT_TRUE(treasury.verify_ledger_integrity(free_org));

    // Sentinel lockdown blocks financial transfer & payment approval
    MW_EXPECT_TRUE(sentinel.apply_governance_policies(approved.value(), validation.value()).has_value());
    const auto bk = sentinel.create_protected_backup(
        free_org, director, "bk-1", "Pre-Transfer Backup", "bk-secret-key", "model-snapshot-data"
    );
    MW_EXPECT_TRUE(bk.has_value());
    MW_EXPECT_EQ(
        sentinel.restore_protected_backup(free_org, director, "bk-1", "bk-secret-key").value(),
        std::string{"model-snapshot-data"}
    );
    MW_EXPECT_TRUE(sentinel.trigger_emergency_lockdown(free_org, director, "Suspicious activity").has_value());
    MW_EXPECT_TRUE(!treasury.transfer_financial_authority(
        free_org, director, "tr-1", director, cfo, "Rotation", StepUpProof{"1234-pin", true}
    ).has_value());
    MW_EXPECT_TRUE(sentinel.lift_emergency_lockdown(free_org, director, "Cleared").has_value());

    // Transfer financial authority from director to cfo -> outgoing director immediately revoked
    const auto xfer = treasury.transfer_financial_authority(
        free_org, director, "tr-1", director, cfo, "Annual CFO rotation", StepUpProof{"1234-pin", true}
    );
    MW_EXPECT_TRUE(xfer.has_value());
    MW_EXPECT_TRUE(xfer.value().outgoing_revoked);

    // 10. Sentinel scan & Analytics BI report
    const auto scan = sentinel.run_security_scan(free_org);
    MW_EXPECT_TRUE(scan.has_value());
    const auto exec_report = build_executive_report(
        approved.value(), env_gen, workflows, docs, comms, coordination, treasury, sentinel,
        core.audit_log()
    );
    MW_EXPECT_EQ(exec_report.unit_count, 2U);
    MW_EXPECT_EQ(exec_report.workflow_runs_completed, 1U);
    MW_EXPECT_EQ(exec_report.active_documents, 1U);
    MW_EXPECT_EQ(exec_report.communication_messages, 2U);
    MW_EXPECT_EQ(exec_report.branch_conflicts, 1U);
    MW_EXPECT_EQ(exec_report.treasury_approved_payments, 1U);
    MW_EXPECT_TRUE(exec_report.treasury_ledger_valid);
    MW_EXPECT_TRUE(exec_report.audit_chain_valid);
    const std::string report_json = format_executive_report_json(exec_report);
    MW_EXPECT_TRUE(report_json.find("\"treasury_ledger_valid\": true") != std::string::npos);

    // 11. Evolution: add new branch after approval -> invalidates approval -> re-approve -> regenerate
    OrganisationalUnit b3;
    b3.id = UnitId{"u-north"};
    b3.organisation_id = free_org;
    b3.kind = UnitKind::Branch;
    b3.name = "North Outreach Clinic";
    MW_EXPECT_TRUE(org_service.upsert_unit(free_org, director, b3).has_value());
    MW_EXPECT_EQ(org_service.get_model(free_org, director).value().approval_status, ApprovalStatus::PendingHumanReview);
    MW_EXPECT_TRUE(org_service.approve_model(free_org, director).has_value());
    const auto v_final = org_service.get_model(free_org, director);
    MW_EXPECT_EQ(v_final.value().units.size(), 3U);
    MW_EXPECT_TRUE(core.audit_log().verify_integrity_chain());
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
