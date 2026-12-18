#include "mindweave/core/audit.hpp"

#include <mutex>
#include <shared_mutex>
#include <utility>

namespace mindweave::core {

namespace {

[[nodiscard]] constexpr std::uint64_t fnv1a_byte(std::uint64_t hash, unsigned char b) noexcept {
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    hash ^= static_cast<std::uint64_t>(b);
    hash *= kPrime;
    return hash;
}

[[nodiscard]] std::uint64_t fnv1a_str(std::uint64_t hash, std::string_view s) noexcept {
    for (const char ch : s) {
        hash = fnv1a_byte(hash, static_cast<unsigned char>(ch));
    }
    return fnv1a_byte(hash, static_cast<unsigned char>(kScopeDelimiter));
}

[[nodiscard]] std::uint64_t fnv1a_u64(std::uint64_t hash, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        hash = fnv1a_byte(hash, static_cast<unsigned char>((v >> (i * 8)) & 0xFFU));
    }
    return hash;
}

[[nodiscard]] std::uint64_t compute_entry_checksum(const AuditEntry& entry) noexcept {
    constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
    std::uint64_t h = kOffsetBasis;
    h = fnv1a_u64(h, entry.previous_checksum);
    h = fnv1a_u64(h, entry.sequence);
    const auto ticks = static_cast<std::uint64_t>(entry.timestamp.time_since_epoch().count());
    h = fnv1a_u64(h, ticks);
    h = fnv1a_str(h, entry.organisation_id.value);
    h = fnv1a_str(h, entry.actor_account_id.has_value() ? entry.actor_account_id->value : "");
    h = fnv1a_str(h, entry.category);
    h = fnv1a_str(h, entry.action);
    h = fnv1a_str(h, entry.target);
    h = fnv1a_str(h, to_string(entry.outcome));
    h = fnv1a_str(h, entry.detail);
    return h;
}

} // namespace

Result<std::uint64_t> AuditLog::record(
    const OrganisationId& organisation_id,
    std::optional<AccountId> actor_account_id,
    std::string category,
    std::string action,
    std::string target,
    AuditOutcome outcome,
    std::string detail
) {
    if (!is_valid_key_part(organisation_id.value)) {
        return Result<std::uint64_t>::err(
            ErrorCode::InvalidArgument,
            "Audit entry requires a valid non-empty organisation ID"
        );
    }
    if (category.empty() || action.empty()) {
        return Result<std::uint64_t>::err(
            ErrorCode::InvalidArgument,
            "Audit entry requires non-empty category and action"
        );
    }

    std::unique_lock lock(mutex_);
    const std::uint64_t seq = next_sequence_++;
    AuditEntry entry{
        .sequence = seq,
        .timestamp = now_utc(),
        .organisation_id = organisation_id,
        .actor_account_id = std::move(actor_account_id),
        .category = std::move(category),
        .action = std::move(action),
        .target = std::move(target),
        .outcome = outcome,
        .detail = std::move(detail),
        .previous_checksum = last_checksum_,
        .entry_checksum = 0,
    };
    entry.entry_checksum = compute_entry_checksum(entry);
    last_checksum_ = entry.entry_checksum;
    entries_.push_back(std::move(entry));
    return Result<std::uint64_t>::ok(seq);
}

std::vector<AuditEntry> AuditLog::entries_for_organisation(
    const OrganisationId& organisation_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<AuditEntry> result;
    for (const auto& entry : entries_) {
        if (entry.organisation_id == organisation_id) {
            result.push_back(entry);
        }
    }
    return result;
}

std::size_t AuditLog::total_entries() const noexcept {
    std::shared_lock lock(mutex_);
    return entries_.size();
}

bool AuditLog::verify_integrity_chain() const noexcept {
    std::shared_lock lock(mutex_);
    std::uint64_t expected_prev = 0;
    std::uint64_t expected_seq = 1;
    for (const auto& entry : entries_) {
        if (entry.sequence != expected_seq) {
            return false;
        }
        if (entry.previous_checksum != expected_prev) {
            return false;
        }
        if (compute_entry_checksum(entry) != entry.entry_checksum) {
            return false;
        }
        expected_prev = entry.entry_checksum;
        ++expected_seq;
    }
    return last_checksum_ == expected_prev;
}

} // namespace mindweave::core
