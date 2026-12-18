#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/network/secure_transport.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace mindweave::network {

// Real OpenSSL TLS 1.2/1.3 mutual-TLS / CA-verified TCP loopback & LAN transport
// for cross-branch MINDWEAVE messaging (Phase 10 / Phase 14).
class TlsBranchServer {
public:
    using FrameHandler = std::function<core::Result<std::string>(const std::string& raw_frame)>;

    explicit TlsBranchServer(TlsConfig tls_config);
    ~TlsBranchServer();

    TlsBranchServer(const TlsBranchServer&) = delete;
    TlsBranchServer& operator=(const TlsBranchServer&) = delete;

    // Binds to bind_address:port (port 0 chooses an ephemeral port) and starts serving TLS connections.
    core::VoidResult start(
        const std::string& bind_address,
        std::uint16_t port,
        FrameHandler handler
    );

    void stop();

    [[nodiscard]] bool is_running() const noexcept { return running_.load(); }
    [[nodiscard]] std::uint16_t bound_port() const noexcept { return bound_port_; }

private:
    TlsConfig tls_config_;
    void* ssl_ctx_{nullptr};
    int listen_fd_{-1};
    std::uint16_t bound_port_{0};
    std::atomic<bool> running_{false};
    std::thread accept_thread_;
    FrameHandler handler_;
};

// Connects via OpenSSL TLS 1.2/1.3, verifies the server certificate against ca_bundle_path,
// optionally presents client cert/key for mTLS, sends a length-prefixed payload, and receives reply.
[[nodiscard]] core::Result<std::string> tls_send_frame(
    const TlsConfig& tls_config,
    const std::string& host,
    std::uint16_t port,
    std::string_view payload
);

// Serializes/deserializes NetworkEnvelope into a deterministic wire frame for TLS transport.
[[nodiscard]] std::string serialize_network_envelope(const NetworkEnvelope& env);
[[nodiscard]] core::Result<NetworkEnvelope> deserialize_network_envelope(std::string_view wire);

} // namespace mindweave::network
