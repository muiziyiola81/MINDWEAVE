#pragma once

#include "mindweave/core/audit.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/sentinel/security_primitives.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace mindweave::network {

struct TlsConfig {
    bool require_tls{true};
    bool verify_peer_certificate{true};
    std::string certificate_path;
    std::string private_key_path;
    std::string ca_bundle_path;
};

struct NetworkEnvelope {
    std::string message_id;
    core::OrganisationId organisation_id;
    std::string source_branch_id;
    std::string target_branch_id;
    core::DeviceId sender_device_id;
    std::uint64_t sequence{0};
    std::string nonce;
    std::string key_id;
    std::string sealed_payload;
    std::uint64_t timestamp_epoch_sec{0};
    std::string hmac_tag;
};

// Runtime probe: reports whether native TLS library (OpenSSL) was linked at build time.
[[nodiscard]] bool has_tls_library() noexcept;
[[nodiscard]] core::VoidResult validate_tls_config(const TlsConfig& config);

// Seals and authenticates a cross-branch payload with KeyManager + CSPRNG nonce.
[[nodiscard]] core::Result<NetworkEnvelope> seal_network_frame(
    const sentinel::KeyManager& keys,
    std::string message_id,
    core::OrganisationId organisation_id,
    std::string source_branch_id,
    std::string target_branch_id,
    core::DeviceId sender_device_id,
    std::uint64_t sequence,
    std::uint64_t timestamp_epoch_sec,
    std::string_view plaintext_payload
);

// Verifies HMAC tag, key status, nonce freshness (replay protection), and decrypts payload.
[[nodiscard]] core::Result<std::string> open_network_frame(
    const sentinel::KeyManager& keys,
    sentinel::NonceReplayGuard& replay_guard,
    const NetworkEnvelope& frame
);

// Authenticated multi-branch message router with tenant isolation, device trust checking,
// replay protection, deduplication, offline buffering, and audit recording.
// NOTE: Operates in-process for deterministic verification until native TLS socket library
// (OpenSSL/Boost.Asio) is installed in the deployment build environment.
class AuthenticatedBranchRouter {
public:
    AuthenticatedBranchRouter(
        core::UniversalCore& core,
        sentinel::KeyManager& keys
    );

    core::VoidResult set_branch_reachable(
        const core::OrganisationId& organisation_id,
        const std::string& branch_id,
        bool reachable
    );

    // Authenticates frame, enforces sender device trust and tenant isolation, deduplicates,
    // prevents replay, and delivers or queues if target branch is offline.
    core::VoidResult route_frame(const NetworkEnvelope& frame);

    // Flushes queued frames for a branch once it comes back online.
    core::Result<std::size_t> flush_branch_inbox(
        const core::OrganisationId& organisation_id,
        const std::string& branch_id
    );

    [[nodiscard]] std::vector<std::string> drain_delivered_payloads(
        const core::OrganisationId& organisation_id,
        const std::string& branch_id
    );

    [[nodiscard]] std::size_t pending_count(
        const core::OrganisationId& organisation_id,
        const std::string& branch_id
    ) const;

private:
    core::UniversalCore& core_;
    sentinel::KeyManager& keys_;
    sentinel::NonceReplayGuard replay_guard_{4096U};
    mutable std::mutex mutex_;
    std::map<std::string, std::map<std::string, bool>> reachable_;
    std::map<std::string, std::set<std::string>> seen_message_ids_;
    std::map<std::string, std::map<std::string, std::vector<NetworkEnvelope>>> offline_queue_;
    std::map<std::string, std::map<std::string, std::vector<std::string>>> delivered_;
};

} // namespace mindweave::network
