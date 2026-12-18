#include "mindweave/operations/communication_service.hpp"

#include "mindweave/core/service_bus.hpp"

#include <utility>

namespace mindweave::operations {

CommunicationService::CommunicationService(core::UniversalCore& core)
    : core_(core) {}

core::VoidResult CommunicationService::create_channel(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string channel_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkspaceAccess, channel_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "WorkspaceAccess required"
        );
    }
    if (!core::is_valid_key_part(channel_id)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Invalid channel_id");
    }
    std::lock_guard lock(mutex_);
    channels_[organisation_id.value].try_emplace(std::move(channel_id));
    return core::VoidResult::ok(core::Unit{});
}

core::Result<CommMessage> CommunicationService::post_message(
    const core::OrganisationId& organisation_id,
    const core::AccountId& sender_account_id,
    const std::string& channel_id,
    std::string body,
    bool is_announcement
) {
    const core::Permission needed = is_announcement
                                        ? core::Permission::OrganisationConfigure
                                        : core::Permission::WorkspaceAccess;
    const auto decision = core_.authorize(organisation_id, sender_account_id, needed, channel_id);
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<CommMessage>::err(
            core::access_decision_to_error_code(decision), "Insufficient permission to post message"
        );
    }
    if (body.empty()) {
        return core::Result<CommMessage>::err(core::ErrorCode::InvalidArgument, "Message body empty");
    }

    CommMessage msg;
    {
        std::lock_guard lock(mutex_);
        auto org_it = channels_.find(organisation_id.value);
        if (org_it == channels_.end() || !org_it->second.contains(channel_id)) {
            return core::Result<CommMessage>::err(core::ErrorCode::NotFound, "Channel not found");
        }
        msg.message_id = next_id_++;
        msg.organisation_id = organisation_id;
        msg.channel_id = channel_id;
        msg.sender_id = sender_account_id;
        msg.body = std::move(body);
        msg.is_announcement = is_announcement;
        msg.sent_at = core::now_utc();
        org_it->second.at(channel_id).push_back(msg);
    }

    (void)core_.enqueue_service_event(core::ServiceMessage{
        .id = {},
        .correlation_id = {},
        .source_service = core::ServiceId{"core.identity"},
        .target_service = {},
        .organisation_id = organisation_id,
        .actor_account_id = sender_account_id,
        .topic = is_announcement ? "comms.announcement" : "comms.message",
        .payload = channel_id,
        .timestamp = {},
    });
    return core::Result<CommMessage>::ok(std::move(msg));
}

core::Result<std::vector<CommMessage>> CommunicationService::read_channel(
    const core::OrganisationId& organisation_id,
    const core::AccountId& reader_account_id,
    const std::string& channel_id
) const {
    const auto decision = core_.authorize(
        organisation_id, reader_account_id, core::Permission::WorkspaceAccess, channel_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::vector<CommMessage>>::err(
            core::access_decision_to_error_code(decision), "WorkspaceAccess required"
        );
    }
    std::lock_guard lock(mutex_);
    const auto org_it = channels_.find(organisation_id.value);
    if (org_it == channels_.end() || !org_it->second.contains(channel_id)) {
        return core::Result<std::vector<CommMessage>>::err(core::ErrorCode::NotFound, "Channel not found");
    }
    return core::Result<std::vector<CommMessage>>::ok(org_it->second.at(channel_id));
}

std::size_t CommunicationService::message_count(const core::OrganisationId& organisation_id) const {
    std::size_t count = 0U;
    std::lock_guard lock(mutex_);
    const auto org_it = channels_.find(organisation_id.value);
    if (org_it == channels_.end()) return 0U;
    for (const auto& [k, msgs] : org_it->second) {
        (void)k;
        count += msgs.size();
    }
    return count;
}

} // namespace mindweave::operations
