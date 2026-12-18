#pragma once

#include "mindweave/core/audit.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/storage.hpp"
#include "mindweave/persistence/database.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace mindweave::persistence {

// Tenant-isolated, optimistic-concurrency, SHA-256 checksum-verified OrganisationalModel store
// backed by any IDatabaseConnection (SQLite or PostgreSQL).
class SqlOrganisationalModelStore final : public org_model::IOrganisationalModelStore {
public:
    explicit SqlOrganisationalModelStore(IDatabaseConnection& connection);

    SqlOrganisationalModelStore(const SqlOrganisationalModelStore&) = delete;
    SqlOrganisationalModelStore& operator=(const SqlOrganisationalModelStore&) = delete;

    // Ensures all canonical migrations are applied and organisation rows exist.
    core::VoidResult initialize_schema(std::uint32_t current_version = 0U);

    core::VoidResult save_model(
        const org_model::OrganisationalModel& model,
        org_model::ModelVersionNumber expected_version
    ) override;

    [[nodiscard]] core::Result<org_model::OrganisationalModel> load_model(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] bool exists(const core::OrganisationId& organisation_id) const override;

    [[nodiscard]] std::vector<core::OrganisationId> list_organisations() const override;

    [[nodiscard]] std::vector<org_model::ModelVersionNumber> list_versions(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] core::Result<org_model::OrganisationalModel> load_version(
        const core::OrganisationId& organisation_id,
        org_model::ModelVersionNumber version
    ) const override;

private:
    IDatabaseConnection& conn_;
    mutable std::mutex mutex_;
};

struct PersistedDocumentRow {
    std::string organisation_id;
    std::string document_id;
    std::uint64_t version{1};
    std::string title;
    std::string content;
    std::string sha256_checksum;
    bool legal_hold{false};
    bool soft_deleted{false};
};

// Tenant-isolated SQL repository for versioned Documents & Records (Phase 17).
class SqlDocumentRepository {
public:
    explicit SqlDocumentRepository(IDatabaseConnection& connection);

    core::VoidResult ensure_organisation(
        const core::OrganisationId& organisation_id,
        std::string_view display_name
    );

    core::VoidResult save_version(const PersistedDocumentRow& row);

    [[nodiscard]] core::Result<std::vector<PersistedDocumentRow>> load_history(
        const core::OrganisationId& organisation_id,
        const std::string& document_id
    ) const;

    core::VoidResult set_soft_deleted(
        const core::OrganisationId& organisation_id,
        const std::string& document_id,
        bool soft_deleted
    );

    [[nodiscard]] bool has_active_legal_holds(const core::OrganisationId& organisation_id) const;

private:
    IDatabaseConnection& conn_;
    mutable std::mutex mutex_;
};

struct PersistedLedgerRow {
    std::string organisation_id;
    std::uint64_t sequence{0};
    std::string reference_id;
    std::string authorized_by;
    std::string lines_payload;
    std::string prev_sha256;
    std::string entry_sha256;
};

// Tenant-isolated SQL repository for immutable Treasury ledger entries and Audit records.
class SqlLedgerRepository {
public:
    explicit SqlLedgerRepository(IDatabaseConnection& connection);

    core::VoidResult append_entry(const PersistedLedgerRow& row);
    [[nodiscard]] core::Result<std::vector<PersistedLedgerRow>> load_entries(
        const core::OrganisationId& organisation_id
    ) const;

    core::VoidResult append_audit_record(
        const core::OrganisationId& organisation_id,
        const core::AuditEntry& entry
    );
    [[nodiscard]] core::Result<std::size_t> count_audit_records(
        const core::OrganisationId& organisation_id
    ) const;

private:
    IDatabaseConnection& conn_;
    mutable std::mutex mutex_;
};

} // namespace mindweave::persistence
