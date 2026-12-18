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

struct CommMessage {
    std::uint64_t message_id{0};
    core::OrganisationId organisation_id;
    std::string channel_id;
    core::AccountId sender_id;
    std::string body;
    bool is_announcement{false};
    core::Timestamp sent_at{};
};

// MINDWEAVE Internal Communication System (Phase 16).
// Tenant-scoped channels, announcements, messages, permission checks, and ServiceBus events.
class CommunicationService {
public:
    explicit CommunicationService(core::UniversalCore& core);

    core::VoidResult create_channel(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string channel_id
    );

    core::Result<CommMessage> post_message(
        const core::OrganisationId& organisation_id,
        const core::AccountId& sender_account_id,
        const std::string& channel_id,
        std::string body,
        bool is_announcement = false
    );

    [[nodiscard]] core::Result<std::vector<CommMessage>> read_channel(
        const core::OrganisationId& organisation_id,
        const core::AccountId& reader_account_id,
        const std::string& channel_id
    ) const;

    [[nodiscard]] std::size_t message_count(const core::OrganisationId& organisation_id) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::uint64_t next_id_{1};
    std::map<std::string, std::map<std::string, std::vector<CommMessage>>> channels_;
};

} // namespace mindweave::operations
