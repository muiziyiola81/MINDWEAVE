#include "mindweave/persistence/database.hpp"

namespace mindweave::persistence {

bool has_sqlite_driver() noexcept {
#if defined(MINDWEAVE_HAS_SQLITE3)
    return true;
#else
    return false;
#endif
}

bool has_postgres_driver() noexcept {
#if defined(MINDWEAVE_HAS_LIBPQ)
    return true;
#else
    return false;
#endif
}

std::string_view to_string(DatabaseBackend backend) noexcept {
    switch (backend) {
        case DatabaseBackend::FileDurable:
            return "FileDurable";
        case DatabaseBackend::Sqlite:
            return "SQLite";
        case DatabaseBackend::PostgreSql:
            return "PostgreSQL";
    }
    return "Unknown";
}

const std::vector<SchemaMigration>& canonical_migrations() {
    static const std::vector<SchemaMigration> kMigrations{
        SchemaMigration{
            .version = 1U,
            .name = "core_identity_and_audit",
            .sqlite_sql =
                "CREATE TABLE IF NOT EXISTS mw_organisations ("
                "  org_id TEXT PRIMARY KEY, display_name TEXT NOT NULL, active INTEGER NOT NULL DEFAULT 1,"
                "  created_at_ms INTEGER NOT NULL, version INTEGER NOT NULL DEFAULT 1);"
                "CREATE TABLE IF NOT EXISTS mw_accounts ("
                "  org_id TEXT NOT NULL, account_id TEXT NOT NULL, display_name TEXT NOT NULL,"
                "  actor_kind TEXT NOT NULL, status TEXT NOT NULL, verification_status TEXT NOT NULL,"
                "  PRIMARY KEY (org_id, account_id), FOREIGN KEY (org_id) REFERENCES mw_organisations(org_id));"
                "CREATE TABLE IF NOT EXISTS mw_audit_log ("
                "  sequence INTEGER PRIMARY KEY AUTOINCREMENT, org_id TEXT NOT NULL, actor_id TEXT,"
                "  category TEXT NOT NULL, action TEXT NOT NULL, target TEXT NOT NULL,"
                "  outcome TEXT NOT NULL, detail TEXT, prev_hash TEXT NOT NULL, entry_hash TEXT NOT NULL);",
            .postgres_sql =
                "CREATE TABLE IF NOT EXISTS mw_organisations ("
                "  org_id TEXT PRIMARY KEY, display_name TEXT NOT NULL, active BOOLEAN NOT NULL DEFAULT TRUE,"
                "  created_at_ms BIGINT NOT NULL, version BIGINT NOT NULL DEFAULT 1);"
                "CREATE TABLE IF NOT EXISTS mw_accounts ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id), account_id TEXT NOT NULL,"
                "  display_name TEXT NOT NULL, actor_kind TEXT NOT NULL, status TEXT NOT NULL,"
                "  verification_status TEXT NOT NULL, PRIMARY KEY (org_id, account_id));"
                "CREATE TABLE IF NOT EXISTS mw_audit_log ("
                "  sequence BIGSERIAL PRIMARY KEY, org_id TEXT NOT NULL, actor_id TEXT,"
                "  category TEXT NOT NULL, action TEXT NOT NULL, target TEXT NOT NULL,"
                "  outcome TEXT NOT NULL, detail TEXT, prev_hash TEXT NOT NULL, entry_hash TEXT NOT NULL);",
        },
        SchemaMigration{
            .version = 2U,
            .name = "organisational_models",
            .sqlite_sql =
                "CREATE TABLE IF NOT EXISTS mw_org_models ("
                "  org_id TEXT NOT NULL, version INTEGER NOT NULL, approval_status TEXT NOT NULL,"
                "  payload TEXT NOT NULL, sha256_checksum TEXT NOT NULL,"
                "  PRIMARY KEY (org_id, version));",
            .postgres_sql =
                "CREATE TABLE IF NOT EXISTS mw_org_models ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id),"
                "  version BIGINT NOT NULL, approval_status TEXT NOT NULL,"
                "  payload TEXT NOT NULL, sha256_checksum TEXT NOT NULL,"
                "  PRIMARY KEY (org_id, version));",
        },
        SchemaMigration{
            .version = 3U,
            .name = "runtime_apps_and_workflows",
            .sqlite_sql =
                "CREATE TABLE IF NOT EXISTS mw_apps ("
                "  org_id TEXT NOT NULL, app_id TEXT NOT NULL, status TEXT NOT NULL,"
                "  manifest_json TEXT NOT NULL, approved_by TEXT, PRIMARY KEY (org_id, app_id));"
                "CREATE TABLE IF NOT EXISTS mw_workflow_runs ("
                "  org_id TEXT NOT NULL, run_id TEXT NOT NULL, workflow_id TEXT NOT NULL,"
                "  status TEXT NOT NULL, state_json TEXT NOT NULL, PRIMARY KEY (org_id, run_id));",
            .postgres_sql =
                "CREATE TABLE IF NOT EXISTS mw_apps ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id),"
                "  app_id TEXT NOT NULL, status TEXT NOT NULL, manifest_json TEXT NOT NULL,"
                "  approved_by TEXT, PRIMARY KEY (org_id, app_id));"
                "CREATE TABLE IF NOT EXISTS mw_workflow_runs ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id),"
                "  run_id TEXT NOT NULL, workflow_id TEXT NOT NULL, status TEXT NOT NULL,"
                "  state_json TEXT NOT NULL, PRIMARY KEY (org_id, run_id));",
        },
        SchemaMigration{
            .version = 4U,
            .name = "treasury_and_documents",
            .sqlite_sql =
                "CREATE TABLE IF NOT EXISTS mw_ledger_entries ("
                "  org_id TEXT NOT NULL, sequence INTEGER NOT NULL, reference_id TEXT NOT NULL,"
                "  authorized_by TEXT NOT NULL, lines_json TEXT NOT NULL,"
                "  prev_sha256 TEXT NOT NULL, entry_sha256 TEXT NOT NULL,"
                "  PRIMARY KEY (org_id, sequence));"
                "CREATE TABLE IF NOT EXISTS mw_documents ("
                "  org_id TEXT NOT NULL, document_id TEXT NOT NULL, version INTEGER NOT NULL,"
                "  title TEXT NOT NULL, content TEXT NOT NULL, sha256_checksum TEXT NOT NULL,"
                "  legal_hold INTEGER NOT NULL DEFAULT 0, soft_deleted INTEGER NOT NULL DEFAULT 0,"
                "  PRIMARY KEY (org_id, document_id, version));",
            .postgres_sql =
                "CREATE TABLE IF NOT EXISTS mw_ledger_entries ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id),"
                "  sequence BIGINT NOT NULL, reference_id TEXT NOT NULL,"
                "  authorized_by TEXT NOT NULL, lines_json TEXT NOT NULL,"
                "  prev_sha256 TEXT NOT NULL, entry_sha256 TEXT NOT NULL,"
                "  PRIMARY KEY (org_id, sequence));"
                "CREATE TABLE IF NOT EXISTS mw_documents ("
                "  org_id TEXT NOT NULL REFERENCES mw_organisations(org_id),"
                "  document_id TEXT NOT NULL, version BIGINT NOT NULL, title TEXT NOT NULL,"
                "  content TEXT NOT NULL, sha256_checksum TEXT NOT NULL,"
                "  legal_hold BOOLEAN NOT NULL DEFAULT FALSE, soft_deleted BOOLEAN NOT NULL DEFAULT FALSE,"
                "  PRIMARY KEY (org_id, document_id, version));",
        },
    };
    return kMigrations;
}

core::VoidResult validate_database_config(const DatabaseConfig& config) {
    if (config.connection_target.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Database connection_target must be non-empty"
        );
    }
    if (config.max_connections == 0U) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "max_connections must be at least 1"
        );
    }
    if (config.backend == DatabaseBackend::PostgreSql && config.require_tls) {
        if (config.connection_target.find("sslmode=disable") != std::string::npos) {
            return core::VoidResult::err(
                core::ErrorCode::PermissionDenied,
                "Insecure PostgreSQL connection (sslmode=disable) rejected while require_tls=true"
            );
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::uint32_t> apply_pending_migrations(
    IDatabaseConnection& conn,
    std::uint32_t current_version
) {
    if (!conn.is_open()) {
        return core::Result<std::uint32_t>::err(
            core::ErrorCode::ServiceUnavailable, "Database connection must be open before migrating"
        );
    }
    std::uint32_t applied = current_version;
    for (const auto& m : canonical_migrations()) {
        if (m.version <= current_version) continue;
        if (auto tx = conn.begin_transaction(); !tx) {
            return core::Result<std::uint32_t>::err(tx.error());
        }
        const std::string_view ddl = (conn.backend() == DatabaseBackend::PostgreSql)
                                         ? std::string_view{m.postgres_sql}
                                         : std::string_view{m.sqlite_sql};
        if (auto ddl_res = conn.execute_ddl(ddl); !ddl_res) {
            (void)conn.rollback();
            return core::Result<std::uint32_t>::err(ddl_res.error());
        }
        if (auto cm = conn.commit(); !cm) {
            (void)conn.rollback();
            return core::Result<std::uint32_t>::err(cm.error());
        }
        applied = m.version;
    }
    return core::Result<std::uint32_t>::ok(applied);
}

core::Result<std::string> describe_database_backend_status(DatabaseBackend backend) {
    switch (backend) {
        case DatabaseBackend::FileDurable:
            return core::Result<std::string>::ok("Available (built-in atomic SHA-256 disk store)");
        case DatabaseBackend::Sqlite:
            if (has_sqlite_driver()) {
                return core::Result<std::string>::ok("Available (native sqlite3 driver linked)");
            }
            return core::Result<std::string>::err(
                core::ErrorCode::ServiceUnavailable,
                "SQLite driver (sqlite3.h / libsqlite3) not installed in this build environment"
            );
        case DatabaseBackend::PostgreSql:
            if (has_postgres_driver()) {
                return core::Result<std::string>::ok("Available (native libpq driver linked)");
            }
            return core::Result<std::string>::err(
                core::ErrorCode::ServiceUnavailable,
                "PostgreSQL driver (libpq-fe.h / libpq) not installed in this build environment"
            );
    }
    return core::Result<std::string>::err(core::ErrorCode::InvalidArgument, "Unknown backend");
}

} // namespace mindweave::persistence
