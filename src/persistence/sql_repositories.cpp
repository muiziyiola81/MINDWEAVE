#include "mindweave/persistence/sql_repositories.hpp"

#include "mindweave/persistence/file_model_store.hpp"
#include "mindweave/sentinel/crypto.hpp"

#include <charconv>
#include <chrono>
#include <utility>

namespace mindweave::persistence {

namespace {

[[nodiscard]] std::int64_t now_epoch_ms() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

[[nodiscard]] std::uint64_t cell_to_u64(const SqlParam& p) {
    if (std::holds_alternative<std::int64_t>(p)) {
        return static_cast<std::uint64_t>(std::get<std::int64_t>(p));
    }
    if (std::holds_alternative<std::string>(p)) {
        std::uint64_t out = 0U;
        const auto& s = std::get<std::string>(p);
        (void)std::from_chars(s.data(), s.data() + s.size(), out);
        return out;
    }
    return 0U;
}

[[nodiscard]] bool cell_to_bool(const SqlParam& p) {
    if (std::holds_alternative<std::int64_t>(p)) {
        return std::get<std::int64_t>(p) != 0;
    }
    if (std::holds_alternative<std::string>(p)) {
        const auto& s = std::get<std::string>(p);
        return s == "1" || s == "t" || s == "true" || s == "TRUE";
    }
    return false;
}

[[nodiscard]] std::string cell_to_string(const SqlParam& p) {
    if (std::holds_alternative<std::string>(p)) {
        return std::get<std::string>(p);
    }
    if (std::holds_alternative<std::int64_t>(p)) {
        return std::to_string(std::get<std::int64_t>(p));
    }
    return {};
}

[[nodiscard]] std::string_view approval_status_label(org_model::ApprovalStatus st) noexcept {
    switch (st) {
        case org_model::ApprovalStatus::Draft:
            return "Draft";
        case org_model::ApprovalStatus::PendingHumanReview:
            return "PendingHumanReview";
        case org_model::ApprovalStatus::Approved:
            return "Approved";
        case org_model::ApprovalStatus::Rejected:
            return "Rejected";
    }
    return "Draft";
}

[[nodiscard]] std::string upsert_org_sql(DatabaseBackend backend) {
    if (backend == DatabaseBackend::PostgreSql) {
        return "INSERT INTO mw_organisations (org_id, display_name, active, created_at_ms, version) "
               "VALUES (?, ?, TRUE, ?, 1) ON CONFLICT (org_id) DO NOTHING;";
    }
    return "INSERT OR IGNORE INTO mw_organisations (org_id, display_name, active, created_at_ms, version) "
           "VALUES (?, ?, 1, ?, 1);";
}

} // namespace

SqlOrganisationalModelStore::SqlOrganisationalModelStore(IDatabaseConnection& connection)
    : conn_(connection) {}

core::VoidResult SqlOrganisationalModelStore::initialize_schema(std::uint32_t current_version) {
    std::lock_guard lock(mutex_);
    auto res = apply_pending_migrations(conn_, current_version);
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

core::VoidResult SqlOrganisationalModelStore::save_model(
    const org_model::OrganisationalModel& model,
    org_model::ModelVersionNumber expected_version
) {
    if (!core::is_valid_key_part(model.profile.organisation_id.value)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Invalid organisation_id");
    }

    std::lock_guard lock(mutex_);
    if (auto tx = conn_.begin_transaction(); !tx) {
        return tx;
    }

    // Ensure tenant organisation anchor row exists (satisfies FK constraint).
    auto org_res = conn_.execute_prepared(
        upsert_org_sql(conn_.backend()),
        {model.profile.organisation_id.value,
         model.profile.display_name.empty() ? model.profile.organisation_id.value : model.profile.display_name,
         now_epoch_ms()}
    );
    if (!org_res) {
        (void)conn_.rollback();
        return core::VoidResult::err(org_res.error());
    }

    // Optimistic concurrency check against highest stored version for this tenant.
    auto max_q = conn_.query_prepared(
        "SELECT COALESCE(MAX(version), 0) FROM mw_org_models WHERE org_id = ?;",
        {model.profile.organisation_id.value}
    );
    if (!max_q) {
        (void)conn_.rollback();
        return core::VoidResult::err(max_q.error());
    }
    const std::uint64_t current_ver =
        (max_q.value().empty() || max_q.value()[0].empty()) ? 0U : cell_to_u64(max_q.value()[0][0]);
    if (current_ver != expected_version) {
        (void)conn_.rollback();
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Optimistic concurrency conflict: expected version " + std::to_string(expected_version) +
                ", stored version " + std::to_string(current_ver)
        );
    }

    const std::string payload = serialize_organisational_model(model);
    const std::string checksum = sentinel::sha256_hex(payload);

    auto ins = conn_.execute_prepared(
        "INSERT INTO mw_org_models (org_id, version, approval_status, payload, sha256_checksum) "
        "VALUES (?, ?, ?, ?, ?);",
        {model.profile.organisation_id.value,
         static_cast<std::int64_t>(model.version),
         std::string{approval_status_label(model.approval_status)},
         payload,
         checksum}
    );
    if (!ins) {
        (void)conn_.rollback();
        return core::VoidResult::err(ins.error());
    }

    if (auto cm = conn_.commit(); !cm) {
        (void)conn_.rollback();
        return cm;
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<org_model::OrganisationalModel> SqlOrganisationalModelStore::load_model(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT payload, sha256_checksum FROM mw_org_models "
        "WHERE org_id = ? ORDER BY version DESC LIMIT 1;",
        {organisation_id.value}
    );
    if (!q) {
        return core::Result<org_model::OrganisationalModel>::err(q.error());
    }
    if (q.value().empty()) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::NotFound, "Organisational model not found in SQL store"
        );
    }
    const std::string payload = cell_to_string(q.value()[0][0]);
    const std::string stored_sum = cell_to_string(q.value()[0][1]);
    if (!sentinel::constant_time_equal(sentinel::sha256_hex(payload), stored_sum)) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidStateTransition,
            "SQL model integrity check failed (SHA-256 mismatch — possible tampering)"
        );
    }
    return deserialize_organisational_model(payload);
}

bool SqlOrganisationalModelStore::exists(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT COUNT(*) FROM mw_org_models WHERE org_id = ?;",
        {organisation_id.value}
    );
    if (!q || q.value().empty() || q.value()[0].empty()) {
        return false;
    }
    return cell_to_u64(q.value()[0][0]) > 0U;
}

std::vector<core::OrganisationId> SqlOrganisationalModelStore::list_organisations() const {
    std::vector<core::OrganisationId> out;
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT DISTINCT org_id FROM mw_org_models ORDER BY org_id ASC;", {}
    );
    if (!q) return out;
    for (const auto& row : q.value()) {
        if (!row.empty()) {
            out.push_back(core::OrganisationId{cell_to_string(row[0])});
        }
    }
    return out;
}

std::vector<org_model::ModelVersionNumber> SqlOrganisationalModelStore::list_versions(
    const core::OrganisationId& organisation_id
) const {
    std::vector<org_model::ModelVersionNumber> out;
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT version FROM mw_org_models WHERE org_id = ? ORDER BY version ASC;",
        {organisation_id.value}
    );
    if (!q) return out;
    for (const auto& row : q.value()) {
        if (!row.empty()) {
            out.push_back(cell_to_u64(row[0]));
        }
    }
    return out;
}

core::Result<org_model::OrganisationalModel> SqlOrganisationalModelStore::load_version(
    const core::OrganisationId& organisation_id,
    org_model::ModelVersionNumber version
) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT payload, sha256_checksum FROM mw_org_models WHERE org_id = ? AND version = ?;",
        {organisation_id.value, static_cast<std::int64_t>(version)}
    );
    if (!q) {
        return core::Result<org_model::OrganisationalModel>::err(q.error());
    }
    if (q.value().empty()) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::NotFound, "Requested model version not found"
        );
    }
    const std::string payload = cell_to_string(q.value()[0][0]);
    const std::string stored_sum = cell_to_string(q.value()[0][1]);
    if (!sentinel::constant_time_equal(sentinel::sha256_hex(payload), stored_sum)) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidStateTransition,
            "SQL model version integrity check failed (SHA-256 mismatch)"
        );
    }
    return deserialize_organisational_model(payload);
}

// --- SqlDocumentRepository ---

SqlDocumentRepository::SqlDocumentRepository(IDatabaseConnection& connection)
    : conn_(connection) {}

core::VoidResult SqlDocumentRepository::ensure_organisation(
    const core::OrganisationId& organisation_id,
    std::string_view display_name
) {
    std::lock_guard lock(mutex_);
    auto res = conn_.execute_prepared(
        upsert_org_sql(conn_.backend()),
        {organisation_id.value, std::string{display_name}, now_epoch_ms()}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

core::VoidResult SqlDocumentRepository::save_version(const PersistedDocumentRow& row) {
    std::lock_guard lock(mutex_);
    const std::string checksum = row.sha256_checksum.empty()
                                   ? sentinel::sha256_hex(row.content)
                                   : row.sha256_checksum;
    auto org_res = conn_.execute_prepared(
        upsert_org_sql(conn_.backend()),
        {row.organisation_id, row.organisation_id, now_epoch_ms()}
    );
    if (!org_res) return core::VoidResult::err(org_res.error());

    const SqlParam hold_param = (conn_.backend() == DatabaseBackend::PostgreSql)
                                  ? SqlParam{std::string{row.legal_hold ? "true" : "false"}}
                                  : SqlParam{static_cast<std::int64_t>(row.legal_hold ? 1 : 0)};
    const SqlParam del_param = (conn_.backend() == DatabaseBackend::PostgreSql)
                                 ? SqlParam{std::string{row.soft_deleted ? "true" : "false"}}
                                 : SqlParam{static_cast<std::int64_t>(row.soft_deleted ? 1 : 0)};

    auto res = conn_.execute_prepared(
        "INSERT INTO mw_documents (org_id, document_id, version, title, content, sha256_checksum, legal_hold, soft_deleted) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?);",
        {row.organisation_id, row.document_id, static_cast<std::int64_t>(row.version),
         row.title, row.content, checksum, hold_param, del_param}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

core::Result<std::vector<PersistedDocumentRow>> SqlDocumentRepository::load_history(
    const core::OrganisationId& organisation_id,
    const std::string& document_id
) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT org_id, document_id, version, title, content, sha256_checksum, legal_hold, soft_deleted "
        "FROM mw_documents WHERE org_id = ? AND document_id = ? ORDER BY version ASC;",
        {organisation_id.value, document_id}
    );
    if (!q) {
        return core::Result<std::vector<PersistedDocumentRow>>::err(q.error());
    }
    std::vector<PersistedDocumentRow> out;
    for (const auto& r : q.value()) {
        if (r.size() < 8U) continue;
        PersistedDocumentRow item;
        item.organisation_id = cell_to_string(r[0]);
        item.document_id = cell_to_string(r[1]);
        item.version = cell_to_u64(r[2]);
        item.title = cell_to_string(r[3]);
        item.content = cell_to_string(r[4]);
        item.sha256_checksum = cell_to_string(r[5]);
        item.legal_hold = cell_to_bool(r[6]);
        item.soft_deleted = cell_to_bool(r[7]);
        if (!sentinel::constant_time_equal(sentinel::sha256_hex(item.content), item.sha256_checksum)) {
            return core::Result<std::vector<PersistedDocumentRow>>::err(
                core::ErrorCode::InvalidStateTransition,
                "Document version integrity check failed (SHA-256 mismatch)"
            );
        }
        out.push_back(std::move(item));
    }
    return core::Result<std::vector<PersistedDocumentRow>>::ok(std::move(out));
}

core::VoidResult SqlDocumentRepository::set_soft_deleted(
    const core::OrganisationId& organisation_id,
    const std::string& document_id,
    bool soft_deleted
) {
    std::lock_guard lock(mutex_);
    if (soft_deleted) {
        auto hold_q = conn_.query_prepared(
            "SELECT COUNT(*) FROM mw_documents WHERE org_id = ? AND document_id = ? AND legal_hold = " +
                std::string{conn_.backend() == DatabaseBackend::PostgreSql ? "TRUE" : "1"} + ";",
            {organisation_id.value, document_id}
        );
        if (!hold_q) return core::VoidResult::err(hold_q.error());
        if (!hold_q.value().empty() && cell_to_u64(hold_q.value()[0][0]) > 0U) {
            return core::VoidResult::err(
                core::ErrorCode::PermissionDenied,
                "Document cannot be deleted while under legal hold"
            );
        }
    }
    const SqlParam del_param = (conn_.backend() == DatabaseBackend::PostgreSql)
                                 ? SqlParam{std::string{soft_deleted ? "true" : "false"}}
                                 : SqlParam{static_cast<std::int64_t>(soft_deleted ? 1 : 0)};
    auto res = conn_.execute_prepared(
        "UPDATE mw_documents SET soft_deleted = ? WHERE org_id = ? AND document_id = ?;",
        {del_param, organisation_id.value, document_id}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

bool SqlDocumentRepository::has_active_legal_holds(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT COUNT(*) FROM mw_documents WHERE org_id = ? AND legal_hold = " +
            std::string{conn_.backend() == DatabaseBackend::PostgreSql ? "TRUE" : "1"} + ";",
        {organisation_id.value}
    );
    if (!q || q.value().empty() || q.value()[0].empty()) return false;
    return cell_to_u64(q.value()[0][0]) > 0U;
}

// --- SqlLedgerRepository ---

SqlLedgerRepository::SqlLedgerRepository(IDatabaseConnection& connection)
    : conn_(connection) {}

core::VoidResult SqlLedgerRepository::append_entry(const PersistedLedgerRow& row) {
    std::lock_guard lock(mutex_);
    auto org_res = conn_.execute_prepared(
        upsert_org_sql(conn_.backend()),
        {row.organisation_id, row.organisation_id, now_epoch_ms()}
    );
    if (!org_res) return core::VoidResult::err(org_res.error());
    auto res = conn_.execute_prepared(
        "INSERT INTO mw_ledger_entries "
        "(org_id, sequence, reference_id, authorized_by, lines_json, prev_sha256, entry_sha256) "
        "VALUES (?, ?, ?, ?, ?, ?, ?);",
        {row.organisation_id, static_cast<std::int64_t>(row.sequence), row.reference_id,
         row.authorized_by, row.lines_payload, row.prev_sha256, row.entry_sha256}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

core::Result<std::vector<PersistedLedgerRow>> SqlLedgerRepository::load_entries(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT org_id, sequence, reference_id, authorized_by, lines_json, prev_sha256, entry_sha256 "
        "FROM mw_ledger_entries WHERE org_id = ? ORDER BY sequence ASC;",
        {organisation_id.value}
    );
    if (!q) return core::Result<std::vector<PersistedLedgerRow>>::err(q.error());
    std::vector<PersistedLedgerRow> out;
    for (const auto& r : q.value()) {
        if (r.size() < 7U) continue;
        PersistedLedgerRow item;
        item.organisation_id = cell_to_string(r[0]);
        item.sequence = cell_to_u64(r[1]);
        item.reference_id = cell_to_string(r[2]);
        item.authorized_by = cell_to_string(r[3]);
        item.lines_payload = cell_to_string(r[4]);
        item.prev_sha256 = cell_to_string(r[5]);
        item.entry_sha256 = cell_to_string(r[6]);
        out.push_back(std::move(item));
    }
    return core::Result<std::vector<PersistedLedgerRow>>::ok(std::move(out));
}

core::VoidResult SqlLedgerRepository::append_audit_record(
    const core::OrganisationId& organisation_id,
    const core::AuditEntry& entry
) {
    std::lock_guard lock(mutex_);
    const SqlParam actor_param = entry.actor_account_id.has_value()
                                   ? SqlParam{entry.actor_account_id->value}
                                   : SqlParam{nullptr};
    const std::string outcome_str{core::to_string(entry.outcome)};
    auto res = conn_.execute_prepared(
        "INSERT INTO mw_audit_log "
        "(org_id, actor_id, category, action, target, outcome, detail, prev_hash, entry_hash) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        {organisation_id.value, actor_param, entry.category, entry.action, entry.target,
         outcome_str, entry.detail,
         std::to_string(entry.previous_checksum), std::to_string(entry.entry_checksum)}
    );
    return res ? core::VoidResult::ok(core::Unit{}) : core::VoidResult::err(res.error());
}

core::Result<std::size_t> SqlLedgerRepository::count_audit_records(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    auto q = conn_.query_prepared(
        "SELECT COUNT(*) FROM mw_audit_log WHERE org_id = ?;",
        {organisation_id.value}
    );
    if (!q) return core::Result<std::size_t>::err(q.error());
    if (q.value().empty() || q.value()[0].empty()) return core::Result<std::size_t>::ok(0U);
    return core::Result<std::size_t>::ok(static_cast<std::size_t>(cell_to_u64(q.value()[0][0])));
}

} // namespace mindweave::persistence
