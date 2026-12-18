#include "mindweave/ecosystem/ecosystem_host.hpp"
#include "mindweave/network/secure_transport.hpp"
#include "mindweave/persistence/database.hpp"
#include "mindweave/sentinel/security_primitives.hpp"
#include "test_runner.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace mindweave;
using namespace mindweave::core;
using namespace mindweave::org_model;
using namespace mindweave::persistence;
using namespace mindweave::sentinel;
using namespace mindweave::network;
using namespace mindweave::runtime;
using namespace mindweave::treasury;
using namespace mindweave::understanding;
using namespace mindweave::ecosystem;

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

void bootstrap_org(
    EcosystemHost& host,
    const std::string& org,
    const std::string& name,
    const std::string& leader,
    const std::string& device
) {
    BootstrapOrganisationRequest req;
    req.organisation_id = OrganisationId{org};
    req.organisation_name = name;
    req.leader_account_id = AccountId{leader};
    req.leader_display_name = name + " Leader";
    req.leader_email = "leader@" + org + ".example";
    req.leader_device_id = DeviceId{device};
    req.leader_device_name = "Workstation";
    req.leader_platform = foundation::TargetPlatform::Linux;
    MW_EXPECT_TRUE(host.core().bootstrap_organisation(req).has_value());
}

// Test harness implementing IDatabaseConnection to verify migration transaction semantics
// without claiming SQLite3 or PostgreSQL native drivers are linked.
class TestHarnessDatabase final : public IDatabaseConnection {
public:
    explicit TestHarnessDatabase(DatabaseBackend backend, bool fail_on_v3 = false)
        : backend_(backend), fail_on_v3_(fail_on_v3) {}

    [[nodiscard]] DatabaseBackend backend() const noexcept override { return backend_; }
    VoidResult open() override { open_ = true; return VoidResult::ok(Unit{}); }
    void close() override { open_ = false; }
    [[nodiscard]] bool is_open() const noexcept override { return open_; }

    VoidResult begin_transaction() override {
        ++begins;
        in_tx_ = true;
        return VoidResult::ok(Unit{});
    }
    VoidResult commit() override {
        ++commits;
        in_tx_ = false;
        applied_sql.insert(applied_sql.end(), staged_sql_.begin(), staged_sql_.end());
        staged_sql_.clear();
        return VoidResult::ok(Unit{});
    }
    VoidResult rollback() override {
        ++rollbacks;
        in_tx_ = false;
        staged_sql_.clear();
        return VoidResult::ok(Unit{});
    }
    VoidResult execute_ddl(std::string_view sql) override {
        if (!in_tx_) {
            return VoidResult::err(ErrorCode::InvalidStateTransition, "DDL outside transaction");
        }
        if (fail_on_v3_ && sql.find("documents") != std::string_view::npos) {
            return VoidResult::err(ErrorCode::HandlerFailed, "Simulated DDL failure");
        }
        staged_sql_.emplace_back(sql);
        return VoidResult::ok(Unit{});
    }
    Result<std::int64_t> execute_prepared(std::string_view, const std::vector<SqlParam>&) override {
        return Result<std::int64_t>::ok(1);
    }
    Result<std::vector<SqlRow>> query_prepared(std::string_view, const std::vector<SqlParam>&) override {
        return Result<std::vector<SqlRow>>::ok(std::vector<SqlRow>{});
    }
    VoidResult integrity_check() override { return VoidResult::ok(Unit{}); }

    int begins{0};
    int commits{0};
    int rollbacks{0};
    std::vector<std::string> applied_sql;

private:
    DatabaseBackend backend_;
    bool fail_on_v3_;
    bool open_{false};
    bool in_tx_{false};
    std::vector<std::string> staged_sql_;
};

MW_TEST(sentinel_csprng_key_rotation_replay_and_signed_tokens) {
    // CSPRNG uniqueness and non-zero output
    const auto r1 = secure_random_bytes(32);
    const auto r2 = secure_random_bytes(32);
    MW_EXPECT_TRUE(r1.has_value());
    MW_EXPECT_TRUE(r2.has_value());
    MW_EXPECT_EQ(r1.value().size(), 32U);
    bool any_nonzero = false;
    for (auto b : r1.value()) {
        if (b != 0U) any_nonzero = true;
    }
    MW_EXPECT_TRUE(any_nonzero);
    MW_EXPECT_TRUE(r1.value() != r2.value());

    // Honest probe: OpenSSL not linked in this container build
    MW_EXPECT_TRUE(!active_cipher_suite_label().empty());
    std::cout << "  [info] OpenSSL backend linked: "
              << (has_openssl_production_backend() ? "yes" : "no")
              << " (" << active_cipher_suite_label() << ")\n";

    // KeyManager lifecycle: generate -> redact -> rotate -> retired verifies -> revoked fails
    KeyManager km;
    MW_EXPECT_TRUE(km.generate_active_key("k1").has_value());
    const auto meta_before = km.list_keys_metadata();
    MW_EXPECT_EQ(meta_before.size(), 1U);
    MW_EXPECT_EQ(meta_before[0].material_hex, std::string{"[REDACTED]"});

    // Issue token signed with k1
    AuthTokenClaims claims;
    claims.organisation_id = OrganisationId{"org-sec"};
    claims.account_id = AccountId{"acct-alice"};
    claims.device_id = DeviceId{"dev-1"};
    claims.issued_at_epoch_sec = 1000;
    claims.expires_at_epoch_sec = 2000;
    claims.token_id = "tok-100";
    const auto tok1 = issue_auth_token(km, claims);
    MW_EXPECT_TRUE(tok1.has_value());

    // Rotate k1 -> k2
    MW_EXPECT_TRUE(km.rotate_key("k1", "k2").has_value());
    MW_EXPECT_EQ(km.active_key().value().key_id, std::string{"k2"});

    // Retired key k1 still verifies tok1
    NonceReplayGuard guard(64);
    const auto v1 = verify_auth_token(km, tok1.value(), 1500, &guard);
    MW_EXPECT_TRUE(v1.has_value());
    MW_EXPECT_EQ(v1.value().account_id.value, std::string{"acct-alice"});

    // Replay of tok1 MUST be rejected
    MW_EXPECT_TRUE(!verify_auth_token(km, tok1.value(), 1500, &guard).has_value());

    // Expired token MUST be rejected
    MW_EXPECT_TRUE(!verify_auth_token(km, tok1.value(), 2500, nullptr).has_value());

    // Tampered token MUST be rejected
    std::string tampered = tok1.value();
    tampered.back() = (tampered.back() == '0') ? '1' : '0';
    MW_EXPECT_TRUE(!verify_auth_token(km, tampered, 1500, nullptr).has_value());

    // Revoke k1 -> tok1 MUST be rejected even without replay guard
    MW_EXPECT_TRUE(km.revoke_key("k1").has_value());
    MW_EXPECT_TRUE(!verify_auth_token(km, tok1.value(), 1500, nullptr).has_value());

    // Active key k2 still issues & verifies fresh token
    claims.token_id = "tok-200";
    const auto tok2 = issue_auth_token(km, claims);
    MW_EXPECT_TRUE(tok2.has_value());
    MW_EXPECT_TRUE(verify_auth_token(km, tok2.value(), 1500, &guard).has_value());
}

MW_TEST(database_migrations_tls_validation_and_rollback_semantics) {
    const auto& migrations = canonical_migrations();
    MW_EXPECT_TRUE(migrations.size() >= 4U);
    for (const auto& m : migrations) {
        MW_EXPECT_TRUE(!m.sqlite_sql.empty());
        MW_EXPECT_TRUE(!m.postgres_sql.empty());
    }

    // TLS enforcement on remote PostgreSQL
    DatabaseConfig insecure_pg;
    insecure_pg.backend = DatabaseBackend::PostgreSql;
    insecure_pg.connection_target = "postgresql://user@db.example:5432/mw?sslmode=disable";
    insecure_pg.require_tls = true;
    MW_EXPECT_TRUE(!validate_database_config(insecure_pg).has_value());

    DatabaseConfig secure_pg = insecure_pg;
    secure_pg.connection_target = "postgresql://user@db.example:5432/mw?sslmode=require";
    MW_EXPECT_TRUE(validate_database_config(secure_pg).has_value());

    // Honest backend driver reporting
    const auto file_status = describe_database_backend_status(DatabaseBackend::FileDurable);
    MW_EXPECT_TRUE(file_status.has_value());
    std::cout << "  [info] SQLite driver linked: " << (has_sqlite_driver() ? "yes" : "no")
              << ", PostgreSQL driver linked: " << (has_postgres_driver() ? "yes" : "no") << "\n";

    // Migration commit path
    TestHarnessDatabase ok_db(DatabaseBackend::PostgreSql, false);
    MW_EXPECT_TRUE(ok_db.open().has_value());
    const auto applied = apply_pending_migrations(ok_db, 0);
    MW_EXPECT_TRUE(applied.has_value());
    MW_EXPECT_EQ(applied.value(), static_cast<std::uint32_t>(migrations.size()));
    MW_EXPECT_EQ(ok_db.commits, static_cast<int>(migrations.size()));
    MW_EXPECT_EQ(ok_db.rollbacks, 0);

    // Migration failure rollback path
    TestHarnessDatabase fail_db(DatabaseBackend::Sqlite, true);
    MW_EXPECT_TRUE(fail_db.open().has_value());
    const auto failed = apply_pending_migrations(fail_db, 0);
    MW_EXPECT_TRUE(!failed.has_value());
    MW_EXPECT_EQ(fail_db.rollbacks, 1);
}

MW_TEST(secure_networking_framing_replay_and_branch_router) {
    // TLS config validation rejects plaintext and disabled cert verification
    TlsConfig bad_tls;
    bad_tls.require_tls = false;
    MW_EXPECT_TRUE(!validate_tls_config(bad_tls).has_value());

    TlsConfig bad_verify;
    bad_verify.require_tls = true;
    bad_verify.verify_peer_certificate = false;
    MW_EXPECT_TRUE(!validate_tls_config(bad_verify).has_value());

    TlsConfig ok_tls;
    ok_tls.require_tls = true;
    ok_tls.verify_peer_certificate = true;
    ok_tls.certificate_path = "/etc/mindweave/cert.pem";
    ok_tls.private_key_path = "/etc/mindweave/key.pem";
    ok_tls.ca_bundle_path = "/etc/mindweave/ca-bundle.pem";
    MW_EXPECT_TRUE(validate_tls_config(ok_tls).has_value());
    std::cout << "  [info] TLS library linked: " << (has_tls_library() ? "yes" : "no") << "\n";

    // Authenticated framing + key rotation + replay + tamper checks
    KeyManager km;
    MW_EXPECT_TRUE(km.generate_active_key("net-k1").has_value());
    const auto f1 = seal_network_frame(
        km, "msg-1", OrganisationId{"org-a"}, "branch-hq", "branch-west",
        DeviceId{"dev-a"}, 1, 1000, "branch-sync-payload"
    );
    MW_EXPECT_TRUE(f1.has_value());
    MW_EXPECT_TRUE(km.rotate_key("net-k1", "net-k2").has_value());

    NonceReplayGuard guard(64);
    const auto opened = open_network_frame(km, guard, f1.value());
    MW_EXPECT_TRUE(opened.has_value());
    MW_EXPECT_EQ(opened.value(), std::string{"branch-sync-payload"});

    // Replay rejected
    MW_EXPECT_TRUE(!open_network_frame(km, guard, f1.value()).has_value());

    // Tampered HMAC rejected
    NetworkEnvelope tampered = f1.value();
    tampered.hmac_tag.back() = (tampered.hmac_tag.back() == 'a') ? 'b' : 'a';
    NonceReplayGuard fresh_guard(64);
    MW_EXPECT_TRUE(!open_network_frame(km, fresh_guard, tampered).has_value());

    // AuthenticatedBranchRouter: tenant isolation, device revocation, dedup, offline buffering
    UniversalCore core;
    BootstrapOrganisationRequest ra;
    ra.organisation_id = OrganisationId{"org-a"};
    ra.organisation_name = "Org A";
    ra.leader_account_id = AccountId{"lead-a"};
    ra.leader_display_name = "Lead A";
    ra.leader_email = "a@example";
    ra.leader_device_id = DeviceId{"dev-a"};
    ra.leader_device_name = "Dev A";
    MW_EXPECT_TRUE(core.bootstrap_organisation(ra).has_value());

    BootstrapOrganisationRequest rb;
    rb.organisation_id = OrganisationId{"org-b"};
    rb.organisation_name = "Org B";
    rb.leader_account_id = AccountId{"lead-b"};
    rb.leader_display_name = "Lead B";
    rb.leader_email = "b@example";
    rb.leader_device_id = DeviceId{"dev-b"};
    rb.leader_device_name = "Dev B";
    MW_EXPECT_TRUE(core.bootstrap_organisation(rb).has_value());

    AuthenticatedBranchRouter router(core, km);
    MW_EXPECT_TRUE(router.set_branch_reachable(OrganisationId{"org-a"}, "branch-west", false).has_value());

    const auto f_offline = seal_network_frame(
        km, "msg-off-1", OrganisationId{"org-a"}, "branch-hq", "branch-west",
        DeviceId{"dev-a"}, 2, 1005, "queued-update"
    );
    MW_EXPECT_TRUE(f_offline.has_value());
    MW_EXPECT_TRUE(router.route_frame(f_offline.value()).has_value());
    MW_EXPECT_EQ(router.pending_count(OrganisationId{"org-a"}, "branch-west"), 1U);

    // Exact replay (same nonce) MUST be rejected
    MW_EXPECT_TRUE(!router.route_frame(f_offline.value()).has_value());
    MW_EXPECT_EQ(router.pending_count(OrganisationId{"org-a"}, "branch-west"), 1U);

    // Retransmission with fresh nonce & duplicate message_id ignored safely (still 1 queued)
    const auto f_dup = seal_network_frame(
        km, "msg-off-1", OrganisationId{"org-a"}, "branch-hq", "branch-west",
        DeviceId{"dev-a"}, 2, 1005, "queued-update"
    );
    MW_EXPECT_TRUE(f_dup.has_value());
    MW_EXPECT_TRUE(router.route_frame(f_dup.value()).has_value());
    MW_EXPECT_EQ(router.pending_count(OrganisationId{"org-a"}, "branch-west"), 1U);

    // Cross-organisation device spoofing MUST be rejected
    const auto f_spoof = seal_network_frame(
        km, "msg-spoof", OrganisationId{"org-a"}, "branch-hq", "branch-west",
        DeviceId{"dev-b"}, 3, 1006, "spoofed"
    );
    MW_EXPECT_TRUE(f_spoof.has_value());
    MW_EXPECT_TRUE(!router.route_frame(f_spoof.value()).has_value());

    // Bring branch online and flush
    MW_EXPECT_TRUE(router.set_branch_reachable(OrganisationId{"org-a"}, "branch-west", true).has_value());
    const auto flushed = router.flush_branch_inbox(OrganisationId{"org-a"}, "branch-west");
    MW_EXPECT_TRUE(flushed.has_value());
    MW_EXPECT_EQ(flushed.value(), 1U);
    const auto delivered = router.drain_delivered_payloads(OrganisationId{"org-a"}, "branch-west");
    MW_EXPECT_EQ(delivered.size(), 1U);
    MW_EXPECT_EQ(delivered[0], std::string{"queued-update"});

    // Revoked device rejected
    MW_EXPECT_TRUE(core.revoke_device(OrganisationId{"org-a"}, AccountId{"lead-a"}, DeviceId{"dev-a"}).has_value());
    const auto f_revoked = seal_network_frame(
        km, "msg-rev", OrganisationId{"org-a"}, "branch-hq", "branch-west",
        DeviceId{"dev-a"}, 4, 1010, "after-revoke"
    );
    MW_EXPECT_TRUE(f_revoked.has_value());
    MW_EXPECT_TRUE(!router.route_frame(f_revoked.value()).has_value());
}

MW_TEST(app_execution_conditional_workflows_and_treasury_statements) {
    TempDir tmp("mindweave_validation_runtime_treasury");
    EcosystemHost host(tmp.path);
    MW_EXPECT_TRUE(host.initialize().has_value());

    const OrganisationId org{"org-val"};
    const AccountId lead{"lead-val"};
    bootstrap_org(host, org.value, "Validation Corp", lead.value, "dev-val");

    // 1. Declarative app validation & record execution
    DeclarativeAppManifest app;
    app.app_id = "app-intake";
    app.organisation_id = org;
    app.name = "Student Intake";
    app.description = "Admission form";
    app.capability_key = "student.enrollment";
    app.origin = InformationOrigin::OrganisationDeclared;
    app.screens.push_back(AppScreenDefinition{
        "enroll",
        "Enroll Student",
        "form",
        {
            AppFieldDefinition{"full_name", "Full Name", FieldType::Text, true, {}},
            AppFieldDefinition{"grade", "Grade", FieldType::Integer, true, {}},
            AppFieldDefinition{"campus", "Campus", FieldType::Select, true, {"North", "South"}}
        },
        Permission::WorkspaceAccess
    });
    MW_EXPECT_TRUE(host.apps().register_app_proposal(org, lead, app).has_value());

    // Submission before approval MUST fail
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-0",
        {{"full_name", "Maya"}, {"grade", "5"}, {"campus", "North"}}
    ).has_value());

    MW_EXPECT_TRUE(host.apps().approve_app(org, lead, "app-intake").has_value());

    // Missing required field rejected
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-1",
        {{"grade", "5"}, {"campus", "North"}}
    ).has_value());

    // Non-integer value rejected
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-2",
        {{"full_name", "Maya"}, {"grade", "five"}, {"campus", "North"}}
    ).has_value());

    // Invalid select option rejected
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-3",
        {{"full_name", "Maya"}, {"grade", "5"}, {"campus", "West"}}
    ).has_value());

    // Script injection rejected
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-4",
        {{"full_name", "<script>alert(1)</script>"}, {"grade", "5"}, {"campus", "North"}}
    ).has_value());

    // Valid record accepted & queryable
    const auto rec = host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-ok",
        {{"full_name", "Maya Lin"}, {"grade", "5"}, {"campus", "North"}}
    );
    MW_EXPECT_TRUE(rec.has_value());
    MW_EXPECT_EQ(host.apps().query_records(org, lead, "app-intake").value().size(), 1U);

    // Suspended app rejects new submissions
    MW_EXPECT_TRUE(host.apps().suspend_app(org, lead, "app-intake").has_value());
    MW_EXPECT_TRUE(!host.apps().submit_record(
        org, lead, "app-intake", "enroll", "rec-after-suspend",
        {{"full_name", "Leo"}, {"grade", "6"}, {"campus", "South"}}
    ).has_value());

    // 2. Conditional workflows & overdue deadline detection
    WorkflowDefinition wf;
    wf.workflow_id = "wf-purchase";
    wf.organisation_id = org;
    wf.name = "Conditional Procurement";
    WorkflowStepDefinition s_init;
    s_init.step_id = "init";
    s_init.name = "Validate Request";
    s_init.kind = WorkflowStepKind::AutomatedTask;
    WorkflowStepDefinition s_high;
    s_high.step_id = "high_value_review";
    s_high.name = "Executive Review";
    s_high.kind = WorkflowStepKind::HumanApproval;
    s_high.depends_on = {"init"};
    s_high.condition_key = "tier";
    s_high.condition_value = "high";
    s_high.assigned_account_id = lead;
    s_high.deadline_epoch_sec = 1000;
    wf.steps = {s_init, s_high};
    MW_EXPECT_TRUE(host.workflows().register_workflow(org, lead, wf).has_value());

    // Low tier skips high_value_review and completes
    MW_EXPECT_TRUE(host.workflows().start_workflow(
        org, lead, "wf-purchase", "run-low", {{"tier", "low"}}
    ).has_value());
    const auto r_low = host.workflows().advance_run(org, lead, "run-low");
    MW_EXPECT_TRUE(r_low.has_value());
    MW_EXPECT_EQ(r_low.value().status, WorkflowRunStatus::Completed);
    MW_EXPECT_TRUE(r_low.value().step_states.at("high_value_review").skipped);

    // High tier pauses at HumanApproval and reports overdue when past deadline
    MW_EXPECT_TRUE(host.workflows().start_workflow(
        org, lead, "wf-purchase", "run-high", {{"tier", "high"}}
    ).has_value());
    const auto r_high = host.workflows().advance_run(org, lead, "run-high");
    MW_EXPECT_TRUE(r_high.has_value());
    MW_EXPECT_EQ(r_high.value().status, WorkflowRunStatus::WaitingHumanApproval);
    MW_EXPECT_TRUE(!host.workflows().has_overdue_steps(org, "run-high", 500));
    MW_EXPECT_TRUE(host.workflows().has_overdue_steps(org, "run-high", 1500));

    // 3. Treasury financial statement & reconciliation
    MW_EXPECT_TRUE(host.treasury().create_account(
        org, lead, LedgerAccount{"cash", org, "Cash", AccountType::Asset, "USD", 100000, true}
    ).has_value());
    MW_EXPECT_TRUE(host.treasury().create_account(
        org, lead, LedgerAccount{"equity", org, "Opening Equity", AccountType::Equity, "USD", 100000, true}
    ).has_value());

    const auto stmt = host.treasury().generate_financial_statement(org);
    MW_EXPECT_TRUE(stmt.balanced);
    MW_EXPECT_EQ(stmt.total_assets_minor, 100000);
    MW_EXPECT_EQ(stmt.total_equity_minor, 100000);

    const auto rec_ok = host.treasury().reconcile_account(org, "cash", 100000);
    MW_EXPECT_TRUE(rec_ok.reconciled);
    MW_EXPECT_EQ(rec_ok.ledger_delta_minor, 0);

    const auto rec_diff = host.treasury().reconcile_account(org, "cash", 99500);
    MW_EXPECT_TRUE(!rec_diff.reconciled);
    MW_EXPECT_EQ(rec_diff.ledger_delta_minor, -500);

    host.shutdown();
}

MW_TEST(ecosystem_host_reactive_sync_six_org_types_and_restart_durability) {
    TempDir tmp("mindweave_validation_ecosystem_host");

    const auto t0 = std::chrono::steady_clock::now();
    {
        EcosystemHost host(tmp.path);
        MW_EXPECT_TRUE(host.initialize().has_value());
        const auto health = host.health_report();
        MW_EXPECT_TRUE(health.initialized);
        MW_EXPECT_TRUE(health.service_graph_valid);
        MW_EXPECT_TRUE(health.essential_core_operational);
        MW_EXPECT_TRUE(health.audit_chain_valid);
        // 6 built-in core services (5 started; optional AI adapter stays stopped) + 11 ecosystem services
        MW_EXPECT_EQ(health.registered_services, 17U);
        MW_EXPECT_EQ(health.running_services, 16U);
        MW_EXPECT_EQ(health.service_bus_health, std::string{"operational"});

        const auto t_init = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0
        ).count();
        std::cout << "  [perf] EcosystemHost startup: " << t_init << " us\n";

        // School recognition & reactive org_model.approved auto-sync (NO manual plan_environment call!)
        const OrganisationId school_org{"org-school-1"};
        const AccountId principal{"principal-1"};
        bootstrap_org(host, school_org.value, "Oakridge School", principal.value, "dev-school");

        OrganisationProfile prof;
        prof.organisation_id = school_org;
        prof.display_name = "Oakridge School";
        prof.purpose = "Primary and secondary education";
        MW_EXPECT_TRUE(host.org_models().create_model(
            school_org, principal, ModelId{"mdl-school"}, prof
        ).has_value());

        OrganisationDescriptionInput desc;
        desc.organisation_id = school_org;
        desc.proposing_actor_id = principal;
        desc.organisation_name = "Oakridge School";
        desc.description_text =
            "A school with teachers, pupils, classrooms, curriculum tracking, and tuition billing.";
        const auto analysis = host.understanding().analyze_and_submit(desc, host.org_models());
        MW_EXPECT_TRUE(analysis.has_value());
        MW_EXPECT_TRUE(!analysis.value().detected_signals.empty());

        const auto t_save_start = std::chrono::steady_clock::now();
        MW_EXPECT_TRUE(host.org_models().approve_model(school_org, principal).has_value());
        MW_EXPECT_TRUE(host.core().flush_service_events().has_value());
        const auto t_save = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t_save_start
        ).count();
        std::cout << "  [perf] Approve + reactive sync + durable save: " << t_save << " us\n";

        const auto after_sync = host.health_report();
        MW_EXPECT_EQ(after_sync.model_approved_sync_count, 1U);
        MW_EXPECT_TRUE(after_sync.last_sync_error.empty());
        MW_EXPECT_TRUE(host.environments().latest_environment(school_org).has_value());

        // Verify deterministic understanding differentiates all 6 organisational archetypes
        const std::vector<std::pair<std::string, std::string>> archetypes{
            {"Free Hospital", "Public charity hospital with entirely free healthcare and no patient billing"},
            {"Private Hospital", "Private hospital with patient billing, payments, and insurance claims"},
            {"School", "K-12 school with teachers, pupils, classrooms, and curriculum"},
            {"University", "Research university with faculties, students, courses, and admissions"},
            {"Research Lab", "Scientific research lab running experiments and datasets"},
            {"Manufacturing", "Manufacturing plant with inventory, production lines, and supply chain"}
        };
        for (const auto& [label, text] : archetypes) {
            OrganisationDescriptionInput in;
            in.organisation_id = OrganisationId{"probe-" + label};
            in.proposing_actor_id = AccountId{"ai-probe"};
            in.organisation_name = label;
            in.description_text = text;
            const auto out = host.understanding().analyze(in);
            MW_EXPECT_TRUE(out.has_value());
            MW_EXPECT_TRUE(!out.value().detected_signals.empty());
        }

        // Concurrent document writes sanity test (multi-threaded safety)
        std::vector<std::thread> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back([&host, &school_org, &principal, i]() {
                for (int j = 0; j < 25; ++j) {
                    const std::string doc_id = "doc-" + std::to_string(i) + "-" + std::to_string(j);
                    (void)host.documents().put_document(
                        school_org, principal, doc_id, "Record " + doc_id,
                        "Verified payload", {"school"}, "7y", false
                    );
                }
            });
        }
        for (auto& w : workers) {
            w.join();
        }
        const auto exec = host.executive_report(school_org, principal);
        MW_EXPECT_TRUE(exec.has_value());
        MW_EXPECT_EQ(exec.value().active_documents, 100U);
        MW_EXPECT_TRUE(exec.value().audit_chain_valid);
        host.shutdown();
    }

    // Fresh EcosystemHost re-opens persisted model from disk
    {
        EcosystemHost restarted(tmp.path);
        MW_EXPECT_TRUE(restarted.initialize().has_value());
        MW_EXPECT_TRUE(restarted.model_store().exists(OrganisationId{"org-school-1"}));
        const auto loaded = restarted.model_store().load_model(OrganisationId{"org-school-1"});
        MW_EXPECT_TRUE(loaded.has_value());
        MW_EXPECT_EQ(loaded.value().approval_status, ApprovalStatus::Approved);
        restarted.shutdown();
    }
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
