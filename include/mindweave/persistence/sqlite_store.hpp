#pragma once

#include "mindweave/persistence/database.hpp"

#include <cstddef>
#include <filesystem>
#include <string>

struct sqlite3;

namespace mindweave::persistence {

// Native SQLite3 IDatabaseConnection implementation with WAL journaling, foreign keys,
// strict parameterized bindings, explicit transactions, integrity checks, and online backup.
class SqliteConnection final : public IDatabaseConnection {
public:
    explicit SqliteConnection(std::filesystem::path db_path);
    ~SqliteConnection() override;

    SqliteConnection(const SqliteConnection&) = delete;
    SqliteConnection& operator=(const SqliteConnection&) = delete;

    [[nodiscard]] DatabaseBackend backend() const noexcept override { return DatabaseBackend::Sqlite; }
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

    // Online atomic backup using SQLite Online Backup API (sqlite3_backup_*).
    core::VoidResult backup_to(const std::filesystem::path& destination_path);

    // Reads/updates schema version stored in PRAGMA user_version.
    [[nodiscard]] core::Result<std::uint32_t> schema_version();
    core::VoidResult set_schema_version(std::uint32_t version);

    [[nodiscard]] const std::filesystem::path& database_path() const noexcept { return db_path_; }

private:
    std::filesystem::path db_path_;
    sqlite3* db_{nullptr};
};

} // namespace mindweave::persistence
