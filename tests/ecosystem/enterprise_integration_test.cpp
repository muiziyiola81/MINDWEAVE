#include "mindweave/ecosystem/ecosystem_host.hpp"
#include "mindweave/network/tls_transport.hpp"
#include "mindweave/persistence/postgres_store.hpp"
#include "mindweave/persistence/sql_repositories.hpp"
#include "mindweave/persistence/sqlite_store.hpp"
#include "mindweave/sentinel/crypto.hpp"
#include "mindweave/sentinel/security_primitives.hpp"
#include "test_runner.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace mindweave;
using namespace mindweave::core;
using namespace mindweave::org_model;
using namespace mindweave::persistence;
using namespace mindweave::sentinel;
using namespace mindweave::network;
using namespace mindweave::operations;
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

OrganisationalModel make_sample_model(const std::string& org_id, const std::string& name, std::uint64_t ver) {
    OrganisationalModel m;
    m.model_id = ModelId{"mdl-" + org_id};
    m.organisation_id = OrganisationId{org_id};
    m.profile.organisation_id = OrganisationId{org_id};
    m.profile.display_name = name;
    m.profile.purpose = "Integration test org";
    m.version = ver;
    m.approval_status = ApprovalStatus::Approved;
    OrganisationalUnit hq;
    hq.id = UnitId{"u-hq"};
    hq.organisation_id = OrganisationId{org_id};
    hq.kind = UnitKind::Branch;
    hq.name = name + " HQ";
    m.units["u-hq"] = hq;
    return m;
}

MW_TEST(openssl_aes256_gcm_pbkdf2_and_zeroization) {
    if (!has_openssl_production_backend()) {
        std::cout << "  [skip] OpenSSL not linked\n";
        return;
    }

    // Real AES-256-GCM with AAD
    const std::string aad = "org:acme:doc:42";
    const auto sealed = seal_aead_aes256_gcm("master-secret-key-32b", "sensitive-payroll-payload", aad);
    MW_EXPECT_TRUE(sealed.has_value());
    MW_EXPECT_TRUE(sealed.value().starts_with("MWGCM1$"));
    MW_EXPECT_TRUE(sealed.value().find("sensitive-payroll-payload") == std::string::npos);

    const auto opened = open_aead_aes256_gcm("master-secret-key-32b", sealed.value(), aad);
    MW_EXPECT_TRUE(opened.has_value());
    MW_EXPECT_EQ(opened.value(), std::string{"sensitive-payroll-payload"});

    // Wrong AAD, wrong key, and tampered tag MUST fail
    MW_EXPECT_TRUE(!open_aead_aes256_gcm("master-secret-key-32b", sealed.value(), "org:other:doc:42").has_value());
    MW_EXPECT_TRUE(!open_aead_aes256_gcm("wrong-key", sealed.value(), aad).has_value());
    std::string tampered = sealed.value();
    tampered.back() = (tampered.back() == '0') ? '1' : '0';
    MW_EXPECT_TRUE(!open_aead_aes256_gcm("master-secret-key-32b", tampered, aad).has_value());

    // Real PBKDF2-HMAC-SHA256 (100,000 iterations)
    const auto verifier = derive_secret_verifier_pbkdf2("StrongPassphrase!42", "unique-salt-99", 100000U);
    MW_EXPECT_TRUE(verifier.has_value());
    MW_EXPECT_TRUE(verifier.value().starts_with("MWPBKDF2$100000$"));
    MW_EXPECT_TRUE(verify_secret_verifier_pbkdf2("StrongPassphrase!42", verifier.value()));
    MW_EXPECT_TRUE(!verify_secret_verifier_pbkdf2("WrongPassphrase", verifier.value()));

    // Key revocation clears material
    KeyManager km;
    MW_EXPECT_TRUE(km.generate_active_key("k-zero").has_value());
    MW_EXPECT_TRUE(km.revoke_key("k-zero").has_value());
    MW_EXPECT_TRUE(!km.lookup_for_verify("k-zero").has_value());
}

MW_TEST(sqlite_native_driver_migrations_repos_tenant_isolation_and_online_backup) {
    if (!has_sqlite_driver()) {
        std::cout << "  [skip] SQLite3 not linked\n";
        return;
    }

    TempDir tmp("mindweave_sqlite_live");
    const auto db_path = tmp.path / "mindweave.db";
    const auto backup_path = tmp.path / "backup" / "mindweave_online.db";

    {
        SqliteConnection conn(db_path);
        MW_EXPECT_TRUE(conn.open().has_value());
        MW_EXPECT_TRUE(conn.integrity_check().has_value());

        SqlOrganisationalModelStore model_store(conn);
        MW_EXPECT_TRUE(model_store.initialize_schema(0U).has_value());
        MW_EXPECT_TRUE(conn.set_schema_version(4U).has_value());
        MW_EXPECT_EQ(conn.schema_version().value(), 4U);

        // Save two separate tenant models
        const auto m_a1 = make_sample_model("org-alpha", "Alpha Hospital", 1U);
        const auto m_b1 = make_sample_model("org-beta", "Beta School", 1U);
        MW_EXPECT_TRUE(model_store.save_model(m_a1, 0U).has_value());
        MW_EXPECT_TRUE(model_store.save_model(m_b1, 0U).has_value());

        // Optimistic concurrency rejects stale expected_version=0
        const auto m_a2 = make_sample_model("org-alpha", "Alpha Hospital v2", 2U);
        MW_EXPECT_TRUE(!model_store.save_model(m_a2, 0U).has_value());
        MW_EXPECT_TRUE(model_store.save_model(m_a2, 1U).has_value());

        // Tenant isolation & version history
        MW_EXPECT_EQ(model_store.list_versions(OrganisationId{"org-alpha"}).size(), 2U);
        MW_EXPECT_EQ(model_store.list_versions(OrganisationId{"org-beta"}).size(), 1U);
        MW_EXPECT_EQ(model_store.load_model(OrganisationId{"org-alpha"}).value().profile.display_name,
                     std::string{"Alpha Hospital v2"});
        MW_EXPECT_EQ(model_store.load_model(OrganisationId{"org-beta"}).value().profile.display_name,
                     std::string{"Beta School"});

        // Persistent Documents + Legal Hold + Soft Delete
        SqlDocumentRepository docs(conn);
        MW_EXPECT_TRUE(docs.save_version(PersistedDocumentRow{
            "org-alpha", "doc-charter", 1U, "Hospital Charter", "Free care", "", true, false
        }).has_value());
        MW_EXPECT_TRUE(docs.save_version(PersistedDocumentRow{
            "org-beta", "doc-notes", 1U, "School Notes", "Term 1", "", false, false
        }).has_value());
        MW_EXPECT_TRUE(docs.has_active_legal_holds(OrganisationId{"org-alpha"}));
        MW_EXPECT_TRUE(!docs.has_active_legal_holds(OrganisationId{"org-beta"}));
        // Legal hold blocks deletion
        MW_EXPECT_TRUE(!docs.set_soft_deleted(OrganisationId{"org-alpha"}, "doc-charter", true).has_value());
        MW_EXPECT_TRUE(docs.set_soft_deleted(OrganisationId{"org-beta"}, "doc-notes", true).has_value());
        // Cross-tenant query returns empty
        MW_EXPECT_TRUE(docs.load_history(OrganisationId{"org-beta"}, "doc-charter").value().empty());

        // Persistent Ledger & Audit
        SqlLedgerRepository ledger(conn);
        MW_EXPECT_TRUE(ledger.append_entry(PersistedLedgerRow{
            "org-alpha", 1U, "pay-1", "acct-dir", "[]", "0", sha256_hex("entry-1")
        }).has_value());
        MW_EXPECT_EQ(ledger.load_entries(OrganisationId{"org-alpha"}).value().size(), 1U);
        MW_EXPECT_TRUE(ledger.load_entries(OrganisationId{"org-beta"}).value().empty());

        AuditEntry ae;
        ae.organisation_id = OrganisationId{"org-alpha"};
        ae.category = "security";
        ae.action = "test_event";
        ae.target = "sqlite";
        ae.outcome = AuditOutcome::Succeeded;
        ae.detail = "verified";
        MW_EXPECT_TRUE(ledger.append_audit_record(OrganisationId{"org-alpha"}, ae).has_value());
        MW_EXPECT_EQ(ledger.count_audit_records(OrganisationId{"org-alpha"}).value(), 1U);

        // Tamper detection on SQL row
        MW_EXPECT_TRUE(conn.execute_prepared(
            "UPDATE mw_org_models SET payload = ? WHERE org_id = ? AND version = 2;",
            {std::string{"CORRUPTED"}, std::string{"org-alpha"}}
        ).has_value());
        MW_EXPECT_TRUE(!model_store.load_model(OrganisationId{"org-alpha"}).has_value());
        // Version 1 remains untampered
        MW_EXPECT_TRUE(model_store.load_version(OrganisationId{"org-alpha"}, 1U).has_value());

        // Restore integrity before online backup
        MW_EXPECT_TRUE(conn.execute_prepared(
            "DELETE FROM mw_org_models WHERE org_id = ? AND version = 2;",
            {std::string{"org-alpha"}}
        ).has_value());

        // SQLite Online Backup API
        MW_EXPECT_TRUE(conn.backup_to(backup_path).has_value());
    }

    // Reopen backed-up database and verify recovery
    {
        SqliteConnection recovered(backup_path);
        MW_EXPECT_TRUE(recovered.open().has_value());
        MW_EXPECT_TRUE(recovered.integrity_check().has_value());
        SqlOrganisationalModelStore store(recovered);
        MW_EXPECT_TRUE(store.exists(OrganisationId{"org-alpha"}));
        MW_EXPECT_TRUE(store.exists(OrganisationId{"org-beta"}));
        MW_EXPECT_EQ(store.load_model(OrganisationId{"org-alpha"}).value().profile.display_name,
                     std::string{"Alpha Hospital"});
    }
}

MW_TEST(postgres_live_driver_when_dsn_configured) {
    if (!has_postgres_driver()) {
        std::cout << "  [skip] PostgreSQL libpq not linked\n";
        return;
    }
    const char* dsn = std::getenv("MINDWEAVE_TEST_PG_DSN");
    if (dsn == nullptr || dsn[0] == '\0') {
        std::cout << "  [skip] MINDWEAVE_TEST_PG_DSN not set\n";
        return;
    }

    DatabaseConfig cfg;
    cfg.backend = DatabaseBackend::PostgreSql;
    cfg.connection_target = dsn;
    cfg.require_tls = false; // Ephemeral local unix/loopback test instance
    PostgresConnection conn(cfg);
    MW_EXPECT_TRUE(conn.open().has_value());
    MW_EXPECT_TRUE(conn.integrity_check().has_value());

    SqlOrganisationalModelStore model_store(conn);
    MW_EXPECT_TRUE(model_store.initialize_schema(0U).has_value());
    MW_EXPECT_TRUE(conn.set_schema_version(4U).has_value());
    MW_EXPECT_EQ(conn.schema_version().value(), 4U);

    const auto m1 = make_sample_model("pg-org-1", "PG Research Lab", 1U);
    const auto m2 = make_sample_model("pg-org-2", "PG Factory", 1U);
    MW_EXPECT_TRUE(model_store.save_model(m1, 0U).has_value());
    MW_EXPECT_TRUE(model_store.save_model(m2, 0U).has_value());
    // Stale expected_version rejected
    MW_EXPECT_TRUE(!model_store.save_model(make_sample_model("pg-org-1", "Stale", 2U), 0U).has_value());
    // Valid update succeeds
    MW_EXPECT_TRUE(model_store.save_model(make_sample_model("pg-org-1", "PG Research Lab v2", 2U), 1U).has_value());
    MW_EXPECT_EQ(model_store.load_model(OrganisationId{"pg-org-1"}).value().profile.display_name,
                 std::string{"PG Research Lab v2"});
    MW_EXPECT_EQ(model_store.load_model(OrganisationId{"pg-org-2"}).value().profile.display_name,
                 std::string{"PG Factory"});

    // Transaction rollback test
    MW_EXPECT_TRUE(conn.begin_transaction().has_value());
    MW_EXPECT_TRUE(conn.execute_prepared(
        "INSERT INTO mw_organisations (org_id, display_name, active, created_at_ms, version) "
        "VALUES (?, ?, TRUE, 1, 1);",
        {std::string{"pg-rolled-back"}, std::string{"Should Not Exist"}}
    ).has_value());
    MW_EXPECT_TRUE(conn.rollback().has_value());
    const auto check_rb = conn.query_prepared(
        "SELECT COUNT(*) FROM mw_organisations WHERE org_id = ?;",
        {std::string{"pg-rolled-back"}}
    );
    MW_EXPECT_TRUE(check_rb.has_value());
    MW_EXPECT_EQ(std::get<std::string>(check_rb.value()[0][0]), std::string{"0"});

    // Persistent Document repository on PostgreSQL
    SqlDocumentRepository docs(conn);
    MW_EXPECT_TRUE(docs.save_version(PersistedDocumentRow{
        "pg-org-1", "doc-pg-1", 1U, "Lab Protocol", "SOP v1", "", true, false
    }).has_value());
    MW_EXPECT_TRUE(docs.has_active_legal_holds(OrganisationId{"pg-org-1"}));
    MW_EXPECT_TRUE(!docs.set_soft_deleted(OrganisationId{"pg-org-1"}, "doc-pg-1", true).has_value());
    MW_EXPECT_TRUE(docs.load_history(OrganisationId{"pg-org-2"}, "doc-pg-1").value().empty());
}

MW_TEST(live_openssl_mtls_branch_transport_and_untrusted_cert_rejection) {
    if (!has_tls_library()) {
        std::cout << "  [skip] OpenSSL TLS not linked\n";
        return;
    }

    TempDir tmp("mindweave_tls_certs");
    const auto d = tmp.path.string();
    // Generate ephemeral CA + server + client + rogue (untrusted) certificates using openssl CLI
    const std::string cmd =
        "openssl req -x509 -newkey rsa:2048 -nodes -keyout " + d + "/ca.key -out " + d + "/ca.crt "
        "-days 1 -subj '/CN=MW-Test-CA' >/dev/null 2>&1 && "
        "openssl req -newkey rsa:2048 -nodes -keyout " + d + "/srv.key -out " + d + "/srv.csr "
        "-subj '/CN=127.0.0.1' >/dev/null 2>&1 && "
        "openssl x509 -req -in " + d + "/srv.csr -CA " + d + "/ca.crt -CAkey " + d + "/ca.key "
        "-CAcreateserial -out " + d + "/srv.crt -days 1 >/dev/null 2>&1 && "
        "openssl req -newkey rsa:2048 -nodes -keyout " + d + "/cli.key -out " + d + "/cli.csr "
        "-subj '/CN=mw-branch-west' >/dev/null 2>&1 && "
        "openssl x509 -req -in " + d + "/cli.csr -CA " + d + "/ca.crt -CAkey " + d + "/ca.key "
        "-CAcreateserial -out " + d + "/cli.crt -days 1 >/dev/null 2>&1 && "
        "openssl req -x509 -newkey rsa:2048 -nodes -keyout " + d + "/rogue.key -out " + d + "/rogue.crt "
        "-days 1 -subj '/CN=rogue-attacker' >/dev/null 2>&1";
    const int gen_rc = std::system(cmd.c_str());
    MW_EXPECT_EQ(gen_rc, 0);

    // Bootstrap core + KeyManager + router on HQ side
    EcosystemHost hq(tmp.path / "hq_data");
    MW_EXPECT_TRUE(hq.initialize().has_value());
    BootstrapOrganisationRequest req;
    req.organisation_id = OrganisationId{"org-net"};
    req.organisation_name = "Networked HQ";
    req.leader_account_id = AccountId{"lead-net"};
    req.leader_display_name = "HQ Lead";
    req.leader_email = "hq@net.example";
    req.leader_device_id = DeviceId{"dev-west-1"};
    req.leader_device_name = "West Branch Terminal";
    MW_EXPECT_TRUE(hq.core().bootstrap_organisation(req).has_value());

    TlsConfig srv_cfg{true, true, d + "/srv.crt", d + "/srv.key", d + "/ca.crt"};
    TlsConfig cli_cfg{true, true, d + "/cli.crt", d + "/cli.key", d + "/ca.crt"};
    TlsConfig rogue_cfg{true, true, d + "/rogue.crt", d + "/rogue.key", d + "/ca.crt"};

    TlsBranchServer server(srv_cfg);
    auto started = server.start("127.0.0.1", 0U, [&hq](const std::string& raw) -> Result<std::string> {
        auto env = deserialize_network_envelope(raw);
        if (!env) return Result<std::string>::err(env.error());
        auto routed = hq.branch_router().route_frame(env.value());
        if (!routed) return Result<std::string>::err(routed.error());
        return Result<std::string>::ok("ACK:" + env.value().message_id);
    });
    MW_EXPECT_TRUE(started.has_value());
    const std::uint16_t port = server.bound_port();
    MW_EXPECT_TRUE(port > 0U);

    // Legitimate mTLS client sends signed, encrypted NetworkEnvelope
    const auto frame = seal_network_frame(
        hq.key_manager(), "msg-tls-1", OrganisationId{"org-net"},
        "branch-west", "hq", DeviceId{"dev-west-1"}, 1U, 1000U, "daily-census-42"
    );
    MW_EXPECT_TRUE(frame.has_value());
    const std::string wire = serialize_network_envelope(frame.value());
    const auto reply = tls_send_frame(cli_cfg, "127.0.0.1", port, wire);
    MW_EXPECT_TRUE(reply.has_value());
    MW_EXPECT_EQ(reply.value(), std::string{"OK:ACK:msg-tls-1"});

    const auto inbox = hq.branch_router().drain_delivered_payloads(OrganisationId{"org-net"}, "hq");
    MW_EXPECT_EQ(inbox.size(), 1U);
    MW_EXPECT_EQ(inbox[0], std::string{"daily-census-42"});

    // Replay of identical TLS frame MUST be rejected by HQ router
    const auto replay = tls_send_frame(cli_cfg, "127.0.0.1", port, wire);
    MW_EXPECT_TRUE(replay.has_value());
    MW_EXPECT_TRUE(replay.value().starts_with("ERR:"));

    // Rogue untrusted certificate MUST fail mTLS handshake
    const auto bad_reply = tls_send_frame(rogue_cfg, "127.0.0.1", port, wire);
    MW_EXPECT_TRUE(!bad_reply.has_value());

    server.stop();
    hq.shutdown();
}

MW_TEST(multi_branch_conflict_resolution_and_enterprise_readiness_phase24) {
    TempDir tmp("mindweave_enterprise_p24");
    EcosystemHost host(tmp.path);
    MW_EXPECT_TRUE(host.initialize().has_value());

    const OrganisationId org{"org-ent"};
    const AccountId lead{"lead-ent"};
    BootstrapOrganisationRequest req;
    req.organisation_id = org;
    req.organisation_name = "Global Multi-Branch Corp";
    req.leader_account_id = lead;
    req.leader_display_name = "CEO";
    req.leader_email = "ceo@ent.example";
    req.leader_device_id = DeviceId{"dev-hq"};
    req.leader_device_name = "HQ Device";
    MW_EXPECT_TRUE(host.core().bootstrap_organisation(req).has_value());

    // Multi-branch HQ + Branch North + Branch South with conflict resolution
    OrganisationalUnit hq;
    hq.id = UnitId{"hq"};
    hq.organisation_id = org;
    hq.kind = UnitKind::Branch;
    hq.name = "Headquarters";
    OrganisationalUnit b_n;
    b_n.id = UnitId{"north"};
    b_n.organisation_id = org;
    b_n.kind = UnitKind::Branch;
    b_n.name = "North Branch";
    OrganisationalUnit b_s;
    b_s.id = UnitId{"south"};
    b_s.organisation_id = org;
    b_s.kind = UnitKind::Branch;
    b_s.name = "South Branch";
    MW_EXPECT_TRUE(host.coordination().sync_branch_topology(org, {hq, b_n, b_s}).has_value());
    MW_EXPECT_TRUE(host.coordination().set_branch_online(org, "south", false).has_value());

    SyncOperation op_hq{"op-hq", org, "hq", DeviceId{"dev-hq"}, "policy:travel", 0U, "hq-edit", SyncOpStatus::QueuedOffline, 0U};
    SyncOperation op_s{"op-south", org, "south", DeviceId{"dev-hq"}, "policy:travel", 0U, "south-edit", SyncOpStatus::QueuedOffline, 0U};
    MW_EXPECT_TRUE(host.coordination().enqueue_sync_operation(org, lead, op_hq).has_value());
    MW_EXPECT_TRUE(host.coordination().enqueue_sync_operation(org, lead, op_s).has_value());

    const auto f1 = host.coordination().flush_sync_queue(org);
    MW_EXPECT_EQ(f1.value().applied, 1U);
    MW_EXPECT_TRUE(host.coordination().set_branch_online(org, "south", true).has_value());
    const auto f2 = host.coordination().flush_sync_queue(org);
    MW_EXPECT_EQ(f2.value().conflicts, 1U);
    MW_EXPECT_EQ(host.coordination().conflicts(org).size(), 1U);

    // Explicit human conflict resolution (MergeManual) advances revision & clears conflict
    const auto resolved = host.coordination().resolve_conflict(
        org, lead, "op-south", ConflictResolutionStrategy::MergeManual, "merged-policy"
    );
    MW_EXPECT_TRUE(resolved.has_value());
    MW_EXPECT_EQ(resolved.value(), 2U);
    MW_EXPECT_TRUE(host.coordination().conflicts(org).empty());

    // Phase 24 Enterprise backup policy + retention pruning (max 2)
    BackupPolicy pol;
    pol.max_retained_backups = 2U;
    pol.schedule_interval_minutes = 30U;
    pol.encrypt_backups = true;
    pol.verify_checksum_after_write = true;
    pol.backup_directory = tmp.path / "enterprise_backups";
    MW_EXPECT_TRUE(host.enterprise().set_backup_policy(org, lead, pol).has_value());

    const auto b1 = host.enterprise().create_encrypted_backup(org, lead, "bk-1", "snapshot-one");
    const auto b2 = host.enterprise().create_encrypted_backup(org, lead, "bk-2", "snapshot-two");
    const auto b3 = host.enterprise().create_encrypted_backup(org, lead, "bk-3", "snapshot-three");
    MW_EXPECT_TRUE(b1.has_value() && b2.has_value() && b3.has_value());
    MW_EXPECT_EQ(host.enterprise().list_backups(org).size(), 2U);
    MW_EXPECT_TRUE(!std::filesystem::exists(b1.value().file_path)); // Pruned!
    MW_EXPECT_EQ(host.enterprise().restore_encrypted_backup(org, lead, "bk-3").value(),
                 std::string{"snapshot-three"});

    // Upgrade compatibility check
    const auto upg_ok = host.enterprise().check_upgrade_compatibility(2U);
    MW_EXPECT_TRUE(upg_ok.safe_to_upgrade && upg_ok.schema_upgrade_needed);
    const auto upg_bad = host.enterprise().check_upgrade_compatibility(99U);
    MW_EXPECT_TRUE(!upg_bad.safe_to_upgrade);

    // Safe decommission guard blocks uninstall when legal holds exist
    MW_EXPECT_TRUE(!host.enterprise().verify_safe_decommission(org, lead, true).has_value());
    MW_EXPECT_TRUE(host.enterprise().verify_safe_decommission(org, lead, false).has_value());

    // Operational metrics JSON
    const auto health = host.health_report();
    const auto metrics = host.enterprise().collect_metrics(
        org, health.initialized, health.registered_services, health.running_services,
        health.service_graph_valid, health.essential_core_operational
    );
    MW_EXPECT_EQ(metrics.version, std::string{"0.2.0"});
    MW_EXPECT_TRUE(metrics.audit_chain_valid);
    const std::string mjson = host.enterprise().format_metrics_json(metrics);
    MW_EXPECT_TRUE(mjson.find("\"version\": \"0.2.0\"") != std::string::npos);
    host.shutdown();
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
