#pragma once

#include "mindweave/persistence/database.hpp"

#include <cstdint>
#include <string>

struct pg_conn;

namespace mindweave::persistence {

// Native PostgreSQL (libpq) IDatabaseConnection implementation with parameterized PQexecParams,
// explicit transactions, TLS enforcement, schema version tracking, and integrity checks.
class PostgresConnection final : public IDatabaseConnection {
public:
    explicit PostgresConnection(DatabaseConfig config);
    ~PostgresConnection() override;

    PostgresConnection(const PostgresConnection&) = delete;
    PostgresConnection& operator=(const PostgresConnection&) = delete;

    [[nodiscard]] DatabaseBackend backend() const noexcept override { return DatabaseBackend::PostgreSql; }
    core::VoidResult open() override;
    void close() override;
    [[nodiscard]] bool is_open() const noexcept override;

    core::VoidResult begin_transaction() override;
    core::VoidResult commit() override;
    core::VoidResult rollback() override;

    core::VoidResult execute_ddl(std::string_view sql) override;
    core::Result<std::int64_t> execute_prepared(
        std::string_view sql,
        const std::vector<SqlParam>& params
    ) override;
    core::Result<std::vector<SqlRow>> query_prepared(
        std::string_view sql,
        const std::vector<SqlParam>& params
    ) override;

    [[nodiscard]] core::VoidResult integrity_check() override;

    // Reads/updates schema version stored in mw_schema_meta table.
    [[nodiscard]] core::Result<std::uint32_t> schema_version();
    core::VoidResult set_schema_version(std::uint32_t version);

private:
    DatabaseConfig config_;
    pg_conn* conn_{nullptr};
};

} // namespace mindweave::persistence
