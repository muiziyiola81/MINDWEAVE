#include "mindweave/persistence/postgres_store.hpp"

#include <charconv>
#include <utility>
#include <vector>

#if defined(MINDWEAVE_HAS_LIBPQ)
#include <libpq-fe.h>
#endif

namespace mindweave::persistence {

namespace {

// Converts portable '?' parameter placeholders into PostgreSQL '$1', '$2', ... outside SQL string literals.
[[nodiscard]] std::string to_pg_placeholders(std::string_view sql) {
    std::string out;
    out.reserve(sql.size() + 16U);
    bool in_single_quote = false;
    std::size_t idx = 1U;
    for (std::size_t i = 0; i < sql.size(); ++i) {
        const char ch = sql[i];
        if (ch == '\'') {
            in_single_quote = !in_single_quote;
            out.push_back(ch);
        } else if (ch == '?' && !in_single_quote) {
            out.push_back('$');
            out.append(std::to_string(idx++));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

} // namespace

PostgresConnection::PostgresConnection(DatabaseConfig config)
    : config_(std::move(config)) {
    config_.backend = DatabaseBackend::PostgreSql;
}

PostgresConnection::~PostgresConnection() {
    close();
}

bool PostgresConnection::is_open() const noexcept {
    return conn_ != nullptr;
}

core::VoidResult PostgresConnection::open() {
#if !defined(MINDWEAVE_HAS_LIBPQ)
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable,
        "Native PostgreSQL libpq driver (MINDWEAVE_HAS_LIBPQ) is not linked in this build"
    );
#else
    if (auto valid = validate_database_config(config_); !valid) {
        return valid;
    }
    if (conn_ != nullptr) {
        return core::VoidResult::ok(core::Unit{});
    }
    conn_ = PQconnectdb(config_.connection_target.c_str());
    if (conn_ == nullptr || PQstatus(conn_) != CONNECTION_OK) {
        const std::string msg = conn_ != nullptr ? PQerrorMessage(conn_) : "PQconnectdb returned null";
        if (conn_ != nullptr) {
            PQfinish(conn_);
            conn_ = nullptr;
        }
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "PostgreSQL connect failed: " + msg);
    }
    return core::VoidResult::ok(core::Unit{});
#endif
}

void PostgresConnection::close() {
#if defined(MINDWEAVE_HAS_LIBPQ)
    if (conn_ != nullptr) {
        PQfinish(conn_);
        conn_ = nullptr;
    }
#endif
}

core::VoidResult PostgresConnection::begin_transaction() {
    return execute_ddl("BEGIN;");
}

core::VoidResult PostgresConnection::commit() {
    return execute_ddl("COMMIT;");
}

core::VoidResult PostgresConnection::rollback() {
    return execute_ddl("ROLLBACK;");
}

core::VoidResult PostgresConnection::execute_ddl(std::string_view sql) {
#if !defined(MINDWEAVE_HAS_LIBPQ)
    (void)sql;
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable, "Native PostgreSQL libpq driver is not linked"
    );
#else
    if (conn_ == nullptr) {
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "PostgreSQL connection is closed");
    }
    std::string sql_z(sql);
    PGresult* res = PQexec(conn_, sql_z.c_str());
    if (res == nullptr) {
        return core::VoidResult::err(core::ErrorCode::HandlerFailed, "PostgreSQL PQexec returned null");
    }
    const ExecStatusType st = PQresultStatus(res);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK) {
        const std::string msg = PQresultErrorMessage(res);
        PQclear(res);
        return core::VoidResult::err(core::ErrorCode::HandlerFailed, "PostgreSQL DDL error: " + msg);
    }
    PQclear(res);
    return core::VoidResult::ok(core::Unit{});
#endif
}

core::Result<std::int64_t> PostgresConnection::execute_prepared(
    std::string_view sql,
    const std::vector<SqlParam>& params
) {
#if !defined(MINDWEAVE_HAS_LIBPQ)
    (void)sql;
    (void)params;
    return core::Result<std::int64_t>::err(
        core::ErrorCode::ServiceUnavailable, "Native PostgreSQL libpq driver is not linked"
    );
#else
    if (conn_ == nullptr) {
        return core::Result<std::int64_t>::err(
            core::ErrorCode::ServiceUnavailable, "PostgreSQL connection is closed"
        );
    }
    const std::string pg_sql = to_pg_placeholders(sql);
    std::vector<std::string> owned;
    owned.reserve(params.size());
    std::vector<const char*> ptrs;
    ptrs.reserve(params.size());

    for (const auto& p : params) {
        if (std::holds_alternative<std::nullptr_t>(p)) {
            owned.emplace_back();
            ptrs.push_back(nullptr);
        } else if (std::holds_alternative<std::int64_t>(p)) {
            owned.push_back(std::to_string(std::get<std::int64_t>(p)));
            ptrs.push_back(owned.back().c_str());
        } else if (std::holds_alternative<double>(p)) {
            owned.push_back(std::to_string(std::get<double>(p)));
            ptrs.push_back(owned.back().c_str());
        } else {
            owned.push_back(std::get<std::string>(p));
            ptrs.push_back(owned.back().c_str());
        }
    }

    PGresult* res = PQexecParams(
        conn_,
        pg_sql.c_str(),
        static_cast<int>(params.size()),
        nullptr,
        ptrs.empty() ? nullptr : ptrs.data(),
        nullptr,
        nullptr,
        0
    );
    if (res == nullptr) {
        return core::Result<std::int64_t>::err(
            core::ErrorCode::HandlerFailed, "PostgreSQL PQexecParams returned null"
        );
    }
    const ExecStatusType st = PQresultStatus(res);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK) {
        const std::string msg = PQresultErrorMessage(res);
        PQclear(res);
        return core::Result<std::int64_t>::err(
            core::ErrorCode::HandlerFailed, "PostgreSQL execute failed: " + msg
        );
    }
    std::int64_t affected = 0;
    const char* cmd_tuples = PQcmdTuples(res);
    if (cmd_tuples != nullptr && cmd_tuples[0] != '\0') {
        const std::string_view sv(cmd_tuples);
        (void)std::from_chars(sv.data(), sv.data() + sv.size(), affected);
    }
    PQclear(res);
    return core::Result<std::int64_t>::ok(affected);
#endif
}

core::Result<std::vector<SqlRow>> PostgresConnection::query_prepared(
    std::string_view sql,
    const std::vector<SqlParam>& params
) {
#if !defined(MINDWEAVE_HAS_LIBPQ)
    (void)sql;
    (void)params;
    return core::Result<std::vector<SqlRow>>::err(
        core::ErrorCode::ServiceUnavailable, "Native PostgreSQL libpq driver is not linked"
    );
#else
    if (conn_ == nullptr) {
        return core::Result<std::vector<SqlRow>>::err(
            core::ErrorCode::ServiceUnavailable, "PostgreSQL connection is closed"
        );
    }
    const std::string pg_sql = to_pg_placeholders(sql);
    std::vector<std::string> owned;
    owned.reserve(params.size());
    std::vector<const char*> ptrs;
    ptrs.reserve(params.size());

    for (const auto& p : params) {
        if (std::holds_alternative<std::nullptr_t>(p)) {
            owned.emplace_back();
            ptrs.push_back(nullptr);
        } else if (std::holds_alternative<std::int64_t>(p)) {
            owned.push_back(std::to_string(std::get<std::int64_t>(p)));
            ptrs.push_back(owned.back().c_str());
        } else if (std::holds_alternative<double>(p)) {
            owned.push_back(std::to_string(std::get<double>(p)));
            ptrs.push_back(owned.back().c_str());
        } else {
            owned.push_back(std::get<std::string>(p));
            ptrs.push_back(owned.back().c_str());
        }
    }

    PGresult* res = PQexecParams(
        conn_,
        pg_sql.c_str(),
        static_cast<int>(params.size()),
        nullptr,
        ptrs.empty() ? nullptr : ptrs.data(),
        nullptr,
        nullptr,
        0
    );
    if (res == nullptr) {
        return core::Result<std::vector<SqlRow>>::err(
            core::ErrorCode::HandlerFailed, "PostgreSQL query returned null"
        );
    }
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        const std::string msg = PQresultErrorMessage(res);
        PQclear(res);
        return core::Result<std::vector<SqlRow>>::err(
            core::ErrorCode::HandlerFailed, "PostgreSQL query failed: " + msg
        );
    }

    const int n_rows = PQntuples(res);
    const int n_cols = PQnfields(res);
    std::vector<SqlRow> rows;
    rows.reserve(static_cast<std::size_t>(n_rows));
    for (int r = 0; r < n_rows; ++r) {
        SqlRow row;
        row.reserve(static_cast<std::size_t>(n_cols));
        for (int c = 0; c < n_cols; ++c) {
            if (PQgetisnull(res, r, c) != 0) {
                row.emplace_back(nullptr);
            } else {
                const char* val = PQgetvalue(res, r, c);
                const int len = PQgetlength(res, r, c);
                row.emplace_back(std::string(val, static_cast<std::size_t>(len)));
            }
        }
        rows.push_back(std::move(row));
    }
    PQclear(res);
    return core::Result<std::vector<SqlRow>>::ok(std::move(rows));
#endif
}

core::VoidResult PostgresConnection::integrity_check() {
    auto res = query_prepared("SELECT 1;", {});
    if (!res) {
        return core::VoidResult::err(res.error());
    }
    if (res.value().empty()) {
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "PostgreSQL ping returned no rows");
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::uint32_t> PostgresConnection::schema_version() {
    if (auto mk = execute_ddl(
            "CREATE TABLE IF NOT EXISTS mw_schema_meta ("
            "  id INTEGER PRIMARY KEY, schema_version INTEGER NOT NULL);"
        );
        !mk) {
        return core::Result<std::uint32_t>::err(mk.error());
    }
    auto res = query_prepared("SELECT schema_version FROM mw_schema_meta WHERE id = 1;", {});
    if (!res) {
        return core::Result<std::uint32_t>::err(res.error());
    }
    if (res.value().empty() || res.value()[0].empty()) {
        return core::Result<std::uint32_t>::ok(0U);
    }
    const auto& cell = res.value()[0][0];
    if (std::holds_alternative<std::int64_t>(cell)) {
        return core::Result<std::uint32_t>::ok(static_cast<std::uint32_t>(std::get<std::int64_t>(cell)));
    }
    if (std::holds_alternative<std::string>(cell)) {
        std::uint32_t v = 0U;
        const auto& s = std::get<std::string>(cell);
        (void)std::from_chars(s.data(), s.data() + s.size(), v);
        return core::Result<std::uint32_t>::ok(v);
    }
    return core::Result<std::uint32_t>::ok(0U);
}

core::VoidResult PostgresConnection::set_schema_version(std::uint32_t version) {
    if (auto mk = execute_ddl(
            "CREATE TABLE IF NOT EXISTS mw_schema_meta ("
            "  id INTEGER PRIMARY KEY, schema_version INTEGER NOT NULL);"
        );
        !mk) {
        return mk;
    }
    auto res = execute_prepared(
        "INSERT INTO mw_schema_meta (id, schema_version) VALUES (1, ?) "
        "ON CONFLICT (id) DO UPDATE SET schema_version = EXCLUDED.schema_version;",
        {static_cast<std::int64_t>(version)}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

} // namespace mindweave::persistence
