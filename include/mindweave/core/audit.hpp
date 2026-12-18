#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"

#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace mindweave::core {

enum class AuditOutcome {
    Succeeded,
    Denied,
    Failed
};

struct AuditEntry {
    std::uint64_t sequence{0};
    Timestamp timestamp{};
    OrganisationId organisation_id;
    std::optional<AccountId> actor_account_id;
    std::string category;
    std::string action;
    std::string target;
    AuditOutcome outcome{AuditOutcome::Succeeded};
    std::string detail;
    // Deterministic 64-bit FNV-1a chain checksum for in-memory integrity verification.
    // Cryptographic signatures/SHA-256 will be layered in by MINDWEAVE Sentinel.
    std::uint64_t previous_checksum{0};
    std::uint64_t entry_checksum{0};
};

[[nodiscard]] constexpr std::string_view to_string(AuditOutcome outcome) noexcept {
    switch (outcome) {
        case AuditOutcome::Succeeded:
            return "Succeeded";
        case AuditOutcome::Denied:
            return "Denied";
        case AuditOutcome::Failed:
            return "Failed";
    }
    return "Unknown";
}

class IAuditSink {
public:
    virtual ~IAuditSink() = default;

    virtual Result<std::uint64_t> record(
        const OrganisationId& organisation_id,
        std::optional<AccountId> actor_account_id,
        std::string category,
        std::string action,
        std::string target,
        AuditOutcome outcome,
        std::string detail = {}
    ) = 0;

    [[nodiscard]] virtual std::vector<AuditEntry> entries_for_organisation(
        const OrganisationId& organisation_id
    ) const = 0;

    [[nodiscard]] virtual std::size_t total_entries() const noexcept = 0;

    [[nodiscard]] virtual bool verify_integrity_chain() const noexcept = 0;
};

class AuditLog final : public IAuditSink {
public:
    AuditLog() = default;
    AuditLog(const AuditLog&) = delete;
    AuditLog& operator=(const AuditLog&) = delete;
    AuditLog(AuditLog&&) = delete;
    AuditLog& operator=(AuditLog&&) = delete;

    Result<std::uint64_t> record(
        const OrganisationId& organisation_id,
        std::optional<AccountId> actor_account_id,
        std::string category,
        std::string action,
        std::string target,
        AuditOutcome outcome,
        std::string detail = {}
    ) override;

    [[nodiscard]] std::vector<AuditEntry> entries_for_organisation(
        const OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] std::size_t total_entries() const noexcept override;

    [[nodiscard]] bool verify_integrity_chain() const noexcept override;

private:
    mutable std::shared_mutex mutex_;
    std::uint64_t next_sequence_{1};
    std::uint64_t last_checksum_{0};
    std::vector<AuditEntry> entries_;
};

} // namespace mindweave::core
