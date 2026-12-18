#pragma once

#include "mindweave/core/result.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace mindweave::persistence {

enum class DatabaseBackend {
    FileDurable,
    Sqlite,
    PostgreSql
};

using SqlParam = std::variant<std::nullptr_t, std::int64_t, double, std::string>;
using SqlRow = std::vector<SqlParam>;

struct SchemaMigration {
    std::uint32_t version{0};
    std::string name;
    std::string sqlite_sql;
    std::string postgres_sql;
};

struct DatabaseConfig {
    DatabaseBackend backend{DatabaseBackend::FileDurable};
    std::string connection_target; // directory path (FileDurable), file path (Sqlite), or libpq URI (PostgreSql)
    std::uint32_t max_connections{4};
    bool require_tls{true}; // Enforced for PostgreSql remote connections
};

// Runtime probe: reports whether native SQLite3 / PostgreSQL (libpq) drivers were linked at build time.
[[nodiscard]] bool has_sqlite_driver() noexcept;
[[nodiscard]] bool has_postgres_driver() noexcept;
[[nodiscard]] std::string_view to_string(DatabaseBackend backend) noexcept;

// Abstract database connection supporting parameterized prepared statements and explicit transactions.
class IDatabaseConnection {
public:
    virtual ~IDatabaseConnection() = default;

    [[nodiscard]] virtual DatabaseBackend backend() const noexcept = 0;
    virtual core::VoidResult open() = 0;
    virtual void close() = 0;
    [[nodiscard]] virtual bool is_open() const noexcept = 0;

    virtual core::VoidResult begin_transaction() = 0;
    virtual core::VoidResult commit() = 0;
    virtual core::VoidResult rollback() = 0;

    virtual core::VoidResult execute_ddl(std::string_view sql) = 0;
    virtual core::Result<std::int64_t> execute_prepared(
        std::string_view sql,
        const std::vector<SqlParam>& params
    ) = 0;
    virtual core::Result<std::vector<SqlRow>> query_prepared(
        std::string_view sql,
        const std::vector<SqlParam>& params
    ) = 0;

    [[nodiscard]] virtual core::VoidResult integrity_check() = 0;
};

// Canonical versioned SQL schema migrations for SQLite and PostgreSQL deployments.
[[nodiscard]] const std::vector<SchemaMigration>& canonical_migrations();

// Validates database configuration (e.g., rejects plaintext remote PostgreSQL when require_tls=true).
[[nodiscard]] core::VoidResult validate_database_config(const DatabaseConfig& config);

// Applies any pending migrations >= current_version inside a transaction per migration.
core::Result<std::uint32_t> apply_pending_migrations(
    IDatabaseConnection& conn,
    std::uint32_t current_version
);

// Factory returning an unavailable error loudly when native SQLite/PostgreSQL driver is not linked.
[[nodiscard]] core::Result<std::string> describe_database_backend_status(DatabaseBackend backend);

} // namespace mindweave::persistence
