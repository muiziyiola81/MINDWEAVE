#include "mindweave/persistence/sqlite_store.hpp"

#include <utility>

#if defined(MINDWEAVE_HAS_SQLITE3)
#include <sqlite3.h>
#endif

namespace mindweave::persistence {

SqliteConnection::SqliteConnection(std::filesystem::path db_path)
    : db_path_(std::move(db_path)) {}

SqliteConnection::~SqliteConnection() {
    close();
}

bool SqliteConnection::is_open() const noexcept {
    return db_ != nullptr;
}

core::VoidResult SqliteConnection::open() {
#if !defined(MINDWEAVE_HAS_SQLITE3)
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable,
        "Native SQLite3 driver (MINDWEAVE_HAS_SQLITE3) is not linked in this build"
    );
#else
    if (db_ != nullptr) {
        return core::VoidResult::ok(core::Unit{});
    }
    if (db_path_.empty()) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "SQLite database path is empty");
    }
    if (db_path_ != ":memory:" && db_path_.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(db_path_.parent_path(), ec);
    }

    const int rc = sqlite3_open_v2(
        db_path_.string().c_str(),
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr
    );
    if (rc != SQLITE_OK) {
        const std::string msg = db_ != nullptr ? sqlite3_errmsg(db_) : "sqlite3_open_v2 failed";
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "SQLite open failed: " + msg);
    }

    (void)sqlite3_busy_timeout(db_, 5000);
    if (auto fk = execute_ddl("PRAGMA foreign_keys = ON;"); !fk) {
        close();
        return fk;
    }
    if (db_path_ != ":memory:") {
        if (auto wal = execute_ddl("PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL;"); !wal) {
            close();
            return wal;
        }
    }
    return core::VoidResult::ok(core::Unit{});
#endif
}

void SqliteConnection::close() {
#if defined(MINDWEAVE_HAS_SQLITE3)
    if (db_ != nullptr) {
        (void)sqlite3_close_v2(db_);
        db_ = nullptr;
    }
#endif
}

core::VoidResult SqliteConnection::begin_transaction() {
    return execute_ddl("BEGIN IMMEDIATE;");
}

core::VoidResult SqliteConnection::commit() {
    return execute_ddl("COMMIT;");
}

core::VoidResult SqliteConnection::rollback() {
    return execute_ddl("ROLLBACK;");
}

core::VoidResult SqliteConnection::execute_ddl(std::string_view sql) {
#if !defined(MINDWEAVE_HAS_SQLITE3)
    (void)sql;
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable, "Native SQLite3 driver is not linked"
    );
#else
    if (db_ == nullptr) {
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "SQLite connection is closed");
    }
    std::string sql_z(sql);
    char* errmsg = nullptr;
    const int rc = sqlite3_exec(db_, sql_z.c_str(), nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        const std::string detail = errmsg != nullptr ? errmsg : sqlite3_errmsg(db_);
        sqlite3_free(errmsg);
        return core::VoidResult::err(core::ErrorCode::HandlerFailed, "SQLite DDL error: " + detail);
    }
    return core::VoidResult::ok(core::Unit{});
#endif
}

#if defined(MINDWEAVE_HAS_SQLITE3)
namespace {

core::VoidResult bind_params(sqlite3_stmt* stmt, const std::vector<SqlParam>& params) {
    for (std::size_t i = 0; i < params.size(); ++i) {
        const int idx = static_cast<int>(i + 1U);
        int rc = SQLITE_OK;
        const auto& p = params[i];
        if (std::holds_alternative<std::nullptr_t>(p)) {
            rc = sqlite3_bind_null(stmt, idx);
        } else if (std::holds_alternative<std::int64_t>(p)) {
            rc = sqlite3_bind_int64(stmt, idx, std::get<std::int64_t>(p));
        } else if (std::holds_alternative<double>(p)) {
            rc = sqlite3_bind_double(stmt, idx, std::get<double>(p));
        } else {
            const auto& s = std::get<std::string>(p);
            rc = sqlite3_bind_text(stmt, idx, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        }
        if (rc != SQLITE_OK) {
            return core::VoidResult::err(core::ErrorCode::InvalidArgument, "SQLite parameter bind failed");
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

} // namespace
#endif

core::Result<std::int64_t> SqliteConnection::execute_prepared(
    std::string_view sql,
    const std::vector<SqlParam>& params
) {
#if !defined(MINDWEAVE_HAS_SQLITE3)
    (void)sql;
    (void)params;
    return core::Result<std::int64_t>::err(
        core::ErrorCode::ServiceUnavailable, "Native SQLite3 driver is not linked"
    );
#else
    if (db_ == nullptr) {
        return core::Result<std::int64_t>::err(
            core::ErrorCode::ServiceUnavailable, "SQLite connection is closed"
        );
    }
    sqlite3_stmt* stmt = nullptr;
    const int prep = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt, nullptr);
    if (prep != SQLITE_OK || stmt == nullptr) {
        return core::Result<std::int64_t>::err(
            core::ErrorCode::InvalidArgument,
            std::string{"SQLite prepare failed: "} + sqlite3_errmsg(db_)
        );
    }

    auto bind_res = bind_params(stmt, params);
    if (!bind_res) {
        sqlite3_finalize(stmt);
        return core::Result<std::int64_t>::err(bind_res.error());
    }

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return core::Result<std::int64_t>::err(
            core::ErrorCode::HandlerFailed,
            std::string{"SQLite execute failed: "} + sqlite3_errmsg(db_)
        );
    }
    return core::Result<std::int64_t>::ok(static_cast<std::int64_t>(sqlite3_changes64(db_)));
#endif
}

core::Result<std::vector<SqlRow>> SqliteConnection::query_prepared(
    std::string_view sql,
    const std::vector<SqlParam>& params
) {
#if !defined(MINDWEAVE_HAS_SQLITE3)
    (void)sql;
    (void)params;
    return core::Result<std::vector<SqlRow>>::err(
        core::ErrorCode::ServiceUnavailable, "Native SQLite3 driver is not linked"
    );
#else
    if (db_ == nullptr) {
        return core::Result<std::vector<SqlRow>>::err(
            core::ErrorCode::ServiceUnavailable, "SQLite connection is closed"
        );
    }
    sqlite3_stmt* stmt = nullptr;
    const int prep = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt, nullptr);
    if (prep != SQLITE_OK || stmt == nullptr) {
        return core::Result<std::vector<SqlRow>>::err(
            core::ErrorCode::InvalidArgument,
            std::string{"SQLite query prepare failed: "} + sqlite3_errmsg(db_)
        );
    }

    auto bind_res = bind_params(stmt, params);
    if (!bind_res) {
        sqlite3_finalize(stmt);
        return core::Result<std::vector<SqlRow>>::err(bind_res.error());
    }

    std::vector<SqlRow> rows;
    const int col_count = sqlite3_column_count(stmt);
    while (true) {
        const int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) {
            break;
        }
        if (rc != SQLITE_ROW) {
            const std::string msg = sqlite3_errmsg(db_);
            sqlite3_finalize(stmt);
            return core::Result<std::vector<SqlRow>>::err(
                core::ErrorCode::HandlerFailed, "SQLite query step failed: " + msg
            );
        }
        SqlRow row;
        row.reserve(static_cast<std::size_t>(col_count));
        for (int c = 0; c < col_count; ++c) {
            switch (sqlite3_column_type(stmt, c)) {
                case SQLITE_NULL:
                    row.emplace_back(nullptr);
                    break;
                case SQLITE_INTEGER:
                    row.emplace_back(static_cast<std::int64_t>(sqlite3_column_int64(stmt, c)));
                    break;
                case SQLITE_FLOAT:
                    row.emplace_back(sqlite3_column_double(stmt, c));
                    break;
                default: {
                    const unsigned char* txt = sqlite3_column_text(stmt, c);
                    const int n = sqlite3_column_bytes(stmt, c);
                    row.emplace_back(
                        txt != nullptr
                            ? std::string(reinterpret_cast<const char*>(txt), static_cast<std::size_t>(n))
                            : std::string{}
                    );
                    break;
                }
            }
        }
        rows.push_back(std::move(row));
    }
    sqlite3_finalize(stmt);
    return core::Result<std::vector<SqlRow>>::ok(std::move(rows));
#endif
}

core::VoidResult SqliteConnection::integrity_check() {
    auto res = query_prepared("PRAGMA integrity_check;", {});
    if (!res) {
        return core::VoidResult::err(res.error());
    }
    if (res.value().empty() || res.value()[0].empty() ||
        !std::holds_alternative<std::string>(res.value()[0][0]) ||
        std::get<std::string>(res.value()[0][0]) != "ok") {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition, "SQLite PRAGMA integrity_check reported corruption"
        );
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult SqliteConnection::backup_to(const std::filesystem::path& destination_path) {
#if !defined(MINDWEAVE_HAS_SQLITE3)
    (void)destination_path;
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable, "Native SQLite3 driver is not linked"
    );
#else
    if (db_ == nullptr) {
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "SQLite connection is closed");
    }
    if (destination_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(destination_path.parent_path(), ec);
    }

    sqlite3* dest = nullptr;
    if (sqlite3_open_v2(
            destination_path.string().c_str(),
            &dest,
            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
            nullptr
        ) != SQLITE_OK) {
        const std::string msg = dest != nullptr ? sqlite3_errmsg(dest) : "open backup dest failed";
        if (dest != nullptr) sqlite3_close(dest);
        return core::VoidResult::err(core::ErrorCode::HandlerFailed, "SQLite backup open failed: " + msg);
    }

    sqlite3_backup* bkup = sqlite3_backup_init(dest, "main", db_, "main");
    if (bkup == nullptr) {
        const std::string msg = sqlite3_errmsg(dest);
        sqlite3_close(dest);
        return core::VoidResult::err(core::ErrorCode::HandlerFailed, "SQLite backup init failed: " + msg);
    }
    (void)sqlite3_backup_step(bkup, -1);
    const int finish_rc = sqlite3_backup_finish(bkup);
    sqlite3_close(dest);
    if (finish_rc != SQLITE_OK) {
        return core::VoidResult::err(
            core::ErrorCode::HandlerFailed,
            "SQLite online backup failed with code " + std::to_string(finish_rc)
        );
    }
    return core::VoidResult::ok(core::Unit{});
#endif
}

core::Result<std::uint32_t> SqliteConnection::schema_version() {
    auto res = query_prepared("PRAGMA user_version;", {});
    if (!res) {
        return core::Result<std::uint32_t>::err(res.error());
    }
    if (res.value().empty() || res.value()[0].empty() ||
        !std::holds_alternative<std::int64_t>(res.value()[0][0])) {
        return core::Result<std::uint32_t>::ok(0U);
    }
    return core::Result<std::uint32_t>::ok(static_cast<std::uint32_t>(std::get<std::int64_t>(res.value()[0][0])));
}

core::VoidResult SqliteConnection::set_schema_version(std::uint32_t version) {
    return execute_ddl("PRAGMA user_version = " + std::to_string(version) + ";");
}

} // namespace mindweave::persistence
