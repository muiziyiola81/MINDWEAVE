#include "mindweave/network/secure_transport.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <sstream>
#include <utility>

namespace mindweave::network {

namespace {

[[nodiscard]] std::string frame_auth_string(const NetworkEnvelope& f) {
    std::ostringstream oss;
    oss << f.message_id << "|" << f.organisation_id.value << "|" << f.source_branch_id
        << "|" << f.target_branch_id << "|" << f.sender_device_id.value
        << "|" << f.sequence << "|" << f.nonce << "|" << f.key_id
        << "|" << f.timestamp_epoch_sec << "|" << f.sealed_payload;
    return oss.str();
}

} // namespace

bool has_tls_library() noexcept {
    return sentinel::has_openssl_production_backend();
}

core::VoidResult validate_tls_config(const TlsConfig& config) {
    if (!config.require_tls) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied,
            "Plaintext network transport is disallowed for cross-branch communication"
        );
    }
    if (!config.verify_peer_certificate) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied,
            "Disabling peer certificate verification is prohibited"
        );
    }
    if (config.certificate_path.empty() || config.private_key_path.empty() ||
        config.ca_bundle_path.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument,
            "TLS certificate_path, private_key_path, and ca_bundle_path are required"
        );
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<NetworkEnvelope> seal_network_frame(
    const sentinel::KeyManager& keys,
    std::string message_id,
    core::OrganisationId organisation_id,
    std::string source_branch_id,
    std::string target_branch_id,
    core::DeviceId sender_device_id,
    std::uint64_t sequence,
    std::uint64_t timestamp_epoch_sec,
    std::string_view plaintext_payload
) {
    if (!core::is_valid_key_part(message_id) ||
        !core::is_valid_key_part(organisation_id.value) ||
        source_branch_id.empty() || target_branch_id.empty()) {
        return core::Result<NetworkEnvelope>::err(
            core::ErrorCode::InvalidArgument, "Invalid frame header fields"
        );
    }
    auto active_key = keys.active_key();
    if (!active_key) {
        return core::Result<NetworkEnvelope>::err(active_key.error());
    }
    auto nonce_hex = sentinel::secure_random_hex(16U);
    if (!nonce_hex) {
        return core::Result<NetworkEnvelope>::err(nonce_hex.error());
    }
    auto sealed = sentinel::seal_authenticated_envelope(
        active_key.value().material_hex, nonce_hex.value(), plaintext_payload
    );
    if (!sealed) {
        return core::Result<NetworkEnvelope>::err(sealed.error());
    }

    NetworkEnvelope env;
    env.message_id = std::move(message_id);
    env.organisation_id = std::move(organisation_id);
    env.source_branch_id = std::move(source_branch_id);
    env.target_branch_id = std::move(target_branch_id);
    env.sender_device_id = std::move(sender_device_id);
    env.sequence = sequence;
    env.nonce = nonce_hex.value();
    env.key_id = active_key.value().key_id;
    env.sealed_payload = std::move(sealed).value();
    env.timestamp_epoch_sec = timestamp_epoch_sec;
    env.hmac_tag = sentinel::hmac_sha256_hex(active_key.value().material_hex, frame_auth_string(env));
    return core::Result<NetworkEnvelope>::ok(std::move(env));
}

core::Result<std::string> open_network_frame(
    const sentinel::KeyManager& keys,
    sentinel::NonceReplayGuard& replay_guard,
    const NetworkEnvelope& frame
) {
    auto key_res = keys.lookup_for_verify(frame.key_id);
    if (!key_res) {
        return core::Result<std::string>::err(key_res.error());
    }
    const std::string expected_mac =
        sentinel::hmac_sha256_hex(key_res.value().material_hex, frame_auth_string(frame));
    if (!sentinel::constant_time_equal(frame.hmac_tag, expected_mac)) {
        return core::Result<std::string>::err(
            core::ErrorCode::PermissionDenied, "Network frame HMAC authentication failed"
        );
    }
    if (!replay_guard.check_and_record(frame.nonce)) {
        return core::Result<std::string>::err(
            core::ErrorCode::PermissionDenied, "Network frame replay detected"
        );
    }
    return sentinel::open_authenticated_envelope(key_res.value().material_hex, frame.sealed_payload);
}

AuthenticatedBranchRouter::AuthenticatedBranchRouter(
    core::UniversalCore& core,
    sentinel::KeyManager& keys
)
    : core_(core)
    , keys_(keys) {}

core::VoidResult AuthenticatedBranchRouter::set_branch_reachable(
    const core::OrganisationId& organisation_id,
    const std::string& branch_id,
    bool reachable
) {
    std::lock_guard lock(mutex_);
    reachable_[organisation_id.value][branch_id] = reachable;
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult AuthenticatedBranchRouter::route_frame(const NetworkEnvelope& frame) {
    // Verify sender device belongs to the SAME organisation and is active (not revoked).
    const auto device = core_.identities().find_device(frame.organisation_id, frame.sender_device_id);
    if (!device.has_value() || !device->active) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied,
            "Sender device is unregistered, revoked, or belongs to a different organisation"
        );
    }

    // Authenticate frame and enforce nonce replay protection.
    auto opened = open_network_frame(keys_, replay_guard_, frame);
    if (!opened) {
        return core::VoidResult::err(opened.error());
    }

    std::lock_guard lock(mutex_);
    auto& seen = seen_message_ids_[frame.organisation_id.value];
    if (seen.contains(frame.message_id)) {
        return core::VoidResult::ok(core::Unit{}); // Idempotent duplicate ignored
    }
    seen.insert(frame.message_id);

    const auto org_r = reachable_.find(frame.organisation_id.value);
    const bool target_online = (org_r == reachable_.end()) ||
                               (!org_r->second.contains(frame.target_branch_id)) ||
                               org_r->second.at(frame.target_branch_id);

    if (target_online) {
        delivered_[frame.organisation_id.value][frame.target_branch_id].push_back(std::move(opened).value());
    } else {
        offline_queue_[frame.organisation_id.value][frame.target_branch_id].push_back(frame);
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::size_t> AuthenticatedBranchRouter::flush_branch_inbox(
    const core::OrganisationId& organisation_id,
    const std::string& branch_id
) {
    std::lock_guard lock(mutex_);
    const auto org_r = reachable_.find(organisation_id.value);
    if (org_r != reachable_.end() && org_r->second.contains(branch_id) &&
        !org_r->second.at(branch_id)) {
        return core::Result<std::size_t>::ok(0U);
    }
    auto& q = offline_queue_[organisation_id.value][branch_id];
    std::size_t count = 0U;
    for (const auto& frame : q) {
        auto key_res = keys_.lookup_for_verify(frame.key_id);
        if (!key_res) continue;
        auto opened = sentinel::open_authenticated_envelope(
            key_res.value().material_hex, frame.sealed_payload
        );
        if (!opened) continue;
        delivered_[organisation_id.value][branch_id].push_back(std::move(opened).value());
        ++count;
    }
    q.clear();
    return core::Result<std::size_t>::ok(count);
}

std::vector<std::string> AuthenticatedBranchRouter::drain_delivered_payloads(
    const core::OrganisationId& organisation_id,
    const std::string& branch_id
) {
    std::lock_guard lock(mutex_);
    auto& inbox = delivered_[organisation_id.value][branch_id];
    std::vector<std::string> out = std::move(inbox);
    inbox.clear();
    return out;
}

std::size_t AuthenticatedBranchRouter::pending_count(
    const core::OrganisationId& organisation_id,
    const std::string& branch_id
) const {
    std::lock_guard lock(mutex_);
    const auto oit = offline_queue_.find(organisation_id.value);
    if (oit == offline_queue_.end()) return 0U;
    const auto bit = oit->second.find(branch_id);
    return bit != oit->second.end() ? bit->second.size() : 0U;
}

} // namespace mindweave::network
