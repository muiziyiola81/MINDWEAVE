#include "mindweave/operations/document_store.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace mindweave::operations {

namespace {

[[nodiscard]] std::string to_lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

} // namespace

DocumentStore::DocumentStore(core::UniversalCore& core)
    : core_(core) {}

core::Result<DocumentRecord> DocumentStore::put_document(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string document_id,
    std::string title,
    std::string content,
    std::vector<std::string> tags,
    std::string retention_policy,
    bool legal_hold
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, document_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<DocumentRecord>::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required"
        );
    }
    if (!core::is_valid_key_part(document_id) || title.empty()) {
        return core::Result<DocumentRecord>::err(
            core::ErrorCode::InvalidArgument, "Valid document_id and title required"
        );
    }

    const std::string checksum = sentinel::sha256_hex(content);
    std::lock_guard lock(mutex_);
    auto& org_docs = docs_[organisation_id.value];
    auto& doc = org_docs[document_id];
    const bool is_new = doc.versions.empty();
    if (is_new) {
        doc.document_id = document_id;
        doc.organisation_id = organisation_id;
        doc.retention_policy = std::move(retention_policy);
        doc.legal_hold = legal_hold;
    } else if (legal_hold) {
        doc.legal_hold = true;
    }
    doc.title = std::move(title);
    doc.tags = std::move(tags);
    doc.soft_deleted = false;
    doc.versions.push_back(DocumentVersion{
        .version = static_cast<std::uint64_t>(doc.versions.size() + 1U),
        .content = std::move(content),
        .sha256_checksum = checksum,
        .author_account_id = actor_account_id,
        .created_at = core::now_utc(),
    });
    return core::Result<DocumentRecord>::ok(doc);
}

core::Result<DocumentRecord> DocumentStore::get_document(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& document_id
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsRead, document_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<DocumentRecord>::err(
            core::access_decision_to_error_code(decision), "RecordsRead required"
        );
    }
    std::lock_guard lock(mutex_);
    const auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end() || !oit->second.contains(document_id)) {
        return core::Result<DocumentRecord>::err(core::ErrorCode::NotFound, "Document not found");
    }
    return core::Result<DocumentRecord>::ok(oit->second.at(document_id));
}

core::VoidResult DocumentStore::soft_delete_document(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& document_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, document_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required"
        );
    }
    std::lock_guard lock(mutex_);
    auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end() || !oit->second.contains(document_id)) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Document not found");
    }
    auto& doc = oit->second.at(document_id);
    if (doc.legal_hold) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied,
            "Document cannot be deleted while under legal hold"
        );
    }
    doc.soft_deleted = true;
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult DocumentStore::restore_document(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& document_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, document_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required"
        );
    }
    std::lock_guard lock(mutex_);
    auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end() || !oit->second.contains(document_id)) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Document not found");
    }
    oit->second.at(document_id).soft_deleted = false;
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::vector<DocumentRecord>> DocumentStore::search_documents(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string_view query
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsRead, "search"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::vector<DocumentRecord>>::err(
            core::access_decision_to_error_code(decision), "RecordsRead required"
        );
    }
    const std::string q_lower = to_lower(query);
    std::vector<DocumentRecord> matches;
    std::lock_guard lock(mutex_);
    const auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end()) {
        return core::Result<std::vector<DocumentRecord>>::ok(matches);
    }
    for (const auto& [k, doc] : oit->second) {
        (void)k;
        if (doc.soft_deleted || doc.versions.empty()) continue;
        const bool title_hit = to_lower(doc.title).find(q_lower) != std::string::npos;
        const bool body_hit = to_lower(doc.versions.back().content).find(q_lower) != std::string::npos;
        bool tag_hit = false;
        for (const auto& t : doc.tags) {
            if (to_lower(t).find(q_lower) != std::string::npos) {
                tag_hit = true;
                break;
            }
        }
        if (title_hit || body_hit || tag_hit) {
            matches.push_back(doc);
        }
    }
    return core::Result<std::vector<DocumentRecord>>::ok(std::move(matches));
}

bool DocumentStore::verify_document_integrity(
    const core::OrganisationId& organisation_id,
    const std::string& document_id
) const {
    std::lock_guard lock(mutex_);
    const auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end() || !oit->second.contains(document_id)) {
        return false;
    }
    for (const auto& v : oit->second.at(document_id).versions) {
        if (!sentinel::constant_time_equal(sentinel::sha256_hex(v.content), v.sha256_checksum)) {
            return false;
        }
    }
    return true;
}

std::size_t DocumentStore::active_document_count(
    const core::OrganisationId& organisation_id
) const {
    std::size_t count = 0U;
    std::lock_guard lock(mutex_);
    const auto oit = docs_.find(organisation_id.value);
    if (oit == docs_.end()) return 0U;
    for (const auto& [k, d] : oit->second) {
        (void)k;
        if (!d.soft_deleted) ++count;
    }
    return count;
}

} // namespace mindweave::operations
