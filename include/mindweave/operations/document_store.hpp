#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mindweave::operations {

struct DocumentVersion {
    std::uint64_t version{1};
    std::string content;
    std::string sha256_checksum;
    core::AccountId author_account_id;
    core::Timestamp created_at{};
};

struct DocumentRecord {
    std::string document_id;
    core::OrganisationId organisation_id;
    std::string title;
    std::string classification{"internal"};
    std::string retention_policy{"standard"};
    bool legal_hold{false};
    bool soft_deleted{false};
    std::vector<std::string> tags;
    std::vector<DocumentVersion> versions;
};

// Document & Records Management Store (Phase 17).
// Versioned records, SHA-256 content integrity, retention/legal-hold deletion protection,
// soft-delete recovery, tenant isolation, permission checks, and search.
class DocumentStore {
public:
    explicit DocumentStore(core::UniversalCore& core);

    core::Result<DocumentRecord> put_document(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string document_id,
        std::string title,
        std::string content,
        std::vector<std::string> tags = {},
        std::string retention_policy = "standard",
        bool legal_hold = false
    );

    core::Result<DocumentRecord> get_document(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& document_id
    ) const;

    core::VoidResult soft_delete_document(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& document_id
    );

    core::VoidResult restore_document(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& document_id
    );

    [[nodiscard]] core::Result<std::vector<DocumentRecord>> search_documents(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string_view query
    ) const;

    [[nodiscard]] bool verify_document_integrity(
        const core::OrganisationId& organisation_id,
        const std::string& document_id
    ) const;

    [[nodiscard]] std::size_t active_document_count(
        const core::OrganisationId& organisation_id
    ) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::map<std::string, std::map<std::string, DocumentRecord>> docs_;
};

} // namespace mindweave::operations
