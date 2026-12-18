#include "mindweave/network/tls_transport.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <array>
#include <charconv>
#include <cstring>
#include <sstream>
#include <utility>
#include <vector>

#if defined(MINDWEAVE_HAS_OPENSSL) && !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mindweave::network {

namespace {

[[nodiscard]] std::string hex_encode(std::string_view sv) {
    return sentinel::to_hex(
        {reinterpret_cast<const std::uint8_t*>(sv.data()), sv.size()}
    );
}

[[nodiscard]] core::Result<std::string> hex_decode(std::string_view hex) {
    auto b = sentinel::from_hex(hex);
    if (!b) return core::Result<std::string>::err(b.error());
    return core::Result<std::string>::ok(std::string(b.value().begin(), b.value().end()));
}

[[nodiscard]] std::vector<std::string_view> split_sv(std::string_view sv, char delim) {
    std::vector<std::string_view> out;
    std::size_t start = 0U;
    while (start <= sv.size()) {
        const std::size_t pos = sv.find(delim, start);
        if (pos == std::string_view::npos) {
            out.push_back(sv.substr(start));
            break;
        }
        out.push_back(sv.substr(start, pos - start));
        start = pos + 1U;
    }
    return out;
}

#if defined(MINDWEAVE_HAS_OPENSSL) && !defined(_WIN32)

bool ssl_write_all(SSL* ssl, const void* data, std::size_t len) {
    const auto* ptr = static_cast<const std::uint8_t*>(data);
    std::size_t written = 0U;
    while (written < len) {
        const int n = SSL_write(ssl, ptr + written, static_cast<int>(len - written));
        if (n <= 0) return false;
        written += static_cast<std::size_t>(n);
    }
    return true;
}

bool ssl_read_exact(SSL* ssl, void* data, std::size_t len) {
    auto* ptr = static_cast<std::uint8_t*>(data);
    std::size_t got = 0U;
    while (got < len) {
        const int n = SSL_read(ssl, ptr + got, static_cast<int>(len - got));
        if (n <= 0) return false;
        got += static_cast<std::size_t>(n);
    }
    return true;
}

bool ssl_send_prefixed(SSL* ssl, std::string_view payload) {
    const std::uint32_t net_len = htonl(static_cast<std::uint32_t>(payload.size()));
    if (!ssl_write_all(ssl, &net_len, sizeof(net_len))) return false;
    return payload.empty() || ssl_write_all(ssl, payload.data(), payload.size());
}

core::Result<std::string> ssl_recv_prefixed(SSL* ssl) {
    std::uint32_t net_len = 0U;
    if (!ssl_read_exact(ssl, &net_len, sizeof(net_len))) {
        return core::Result<std::string>::err(
            core::ErrorCode::HandlerFailed, "Failed reading TLS frame length prefix"
        );
    }
    const std::uint32_t len = ntohl(net_len);
    if (len > 4U * 1024U * 1024U) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "TLS frame exceeds 4 MiB limit"
        );
    }
    std::string buf(len, '\0');
    if (len > 0U && !ssl_read_exact(ssl, buf.data(), len)) {
        return core::Result<std::string>::err(
            core::ErrorCode::HandlerFailed, "Failed reading TLS frame payload"
        );
    }
    return core::Result<std::string>::ok(std::move(buf));
}

#endif

} // namespace

std::string serialize_network_envelope(const NetworkEnvelope& env) {
    std::ostringstream oss;
    oss << "MWNET1$"
        << hex_encode(env.message_id) << "$"
        << hex_encode(env.organisation_id.value) << "$"
        << hex_encode(env.source_branch_id) << "$"
        << hex_encode(env.target_branch_id) << "$"
        << hex_encode(env.sender_device_id.value) << "$"
        << env.sequence << "$"
        << hex_encode(env.nonce) << "$"
        << hex_encode(env.key_id) << "$"
        << hex_encode(env.sealed_payload) << "$"
        << env.timestamp_epoch_sec << "$"
        << hex_encode(env.hmac_tag);
    return oss.str();
}

core::Result<NetworkEnvelope> deserialize_network_envelope(std::string_view wire) {
    const auto parts = split_sv(wire, '$');
    if (parts.size() != 12U || parts[0] != "MWNET1") {
        return core::Result<NetworkEnvelope>::err(
            core::ErrorCode::InvalidArgument, "Malformed MWNET1 network envelope"
        );
    }
    auto mid = hex_decode(parts[1]);
    auto org = hex_decode(parts[2]);
    auto src = hex_decode(parts[3]);
    auto dst = hex_decode(parts[4]);
    auto dev = hex_decode(parts[5]);
    auto nonce = hex_decode(parts[7]);
    auto kid = hex_decode(parts[8]);
    auto sealed = hex_decode(parts[9]);
    auto mac = hex_decode(parts[11]);
    if (!mid || !org || !src || !dst || !dev || !nonce || !kid || !sealed || !mac) {
        return core::Result<NetworkEnvelope>::err(
            core::ErrorCode::InvalidArgument, "Failed decoding MWNET1 envelope fields"
        );
    }

    std::uint64_t seq = 0U;
    std::uint64_t ts = 0U;
    const auto r1 = std::from_chars(parts[6].data(), parts[6].data() + parts[6].size(), seq);
    const auto r2 = std::from_chars(parts[10].data(), parts[10].data() + parts[10].size(), ts);
    if (r1.ec != std::errc{} || r2.ec != std::errc{}) {
        return core::Result<NetworkEnvelope>::err(
            core::ErrorCode::InvalidArgument, "Invalid MWNET1 numeric header"
        );
    }

    NetworkEnvelope env;
    env.message_id = std::move(mid).value();
    env.organisation_id = core::OrganisationId{std::move(org).value()};
    env.source_branch_id = std::move(src).value();
    env.target_branch_id = std::move(dst).value();
    env.sender_device_id = core::DeviceId{std::move(dev).value()};
    env.sequence = seq;
    env.nonce = std::move(nonce).value();
    env.key_id = std::move(kid).value();
    env.sealed_payload = std::move(sealed).value();
    env.timestamp_epoch_sec = ts;
    env.hmac_tag = std::move(mac).value();
    return core::Result<NetworkEnvelope>::ok(std::move(env));
}

TlsBranchServer::TlsBranchServer(TlsConfig tls_config)
    : tls_config_(std::move(tls_config)) {}

TlsBranchServer::~TlsBranchServer() {
    stop();
}

core::VoidResult TlsBranchServer::start(
    const std::string& bind_address,
    std::uint16_t port,
    FrameHandler handler
) {
#if !defined(MINDWEAVE_HAS_OPENSSL) || defined(_WIN32)
    (void)bind_address;
    (void)port;
    (void)handler;
    return core::VoidResult::err(
        core::ErrorCode::ServiceUnavailable,
        "OpenSSL POSIX TLS server transport unavailable in this build/platform"
    );
#else
    if (running_.load()) {
        return core::VoidResult::ok(core::Unit{});
    }
    if (auto valid = validate_tls_config(tls_config_); !valid) {
        return valid;
    }
    if (!handler) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "TLS FrameHandler must be set");
    }

    SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
    if (ctx == nullptr) {
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "SSL_CTX_new failed");
    }
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

    if (SSL_CTX_use_certificate_file(ctx, tls_config_.certificate_path.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, tls_config_.private_key_path.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1 ||
        SSL_CTX_load_verify_locations(ctx, tls_config_.ca_bundle_path.c_str(), nullptr) != 1) {
        SSL_CTX_free(ctx);
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Failed loading server TLS cert/key/CA bundle"
        );
    }

    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        SSL_CTX_free(ctx);
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "socket() failed");
    }
    int opt = 1;
    (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, bind_address.c_str(), &addr.sin_addr) != 1) {
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Invalid bind IPv4 address");
    }
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(fd, 16) != 0) {
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::VoidResult::err(core::ErrorCode::ServiceUnavailable, "bind()/listen() failed");
    }

    sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        bound_port_ = ntohs(bound.sin_port);
    } else {
        bound_port_ = port;
    }

    ssl_ctx_ = ctx;
    listen_fd_ = fd;
    handler_ = std::move(handler);
    running_.store(true);

    accept_thread_ = std::thread([this]() {
        auto* ctx_ptr = static_cast<SSL_CTX*>(ssl_ctx_);
        while (running_.load()) {
            pollfd pfd{};
            pfd.fd = listen_fd_;
            pfd.events = POLLIN;
            const int pr = ::poll(&pfd, 1, 100);
            if (pr <= 0) continue;

            sockaddr_in cli{};
            socklen_t clen = sizeof(cli);
            const int cfd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&cli), &clen);
            if (cfd < 0) continue;

            SSL* ssl = SSL_new(ctx_ptr);
            if (ssl == nullptr) {
                ::close(cfd);
                continue;
            }
            SSL_set_fd(ssl, cfd);
            if (SSL_accept(ssl) == 1 && SSL_get_verify_result(ssl) == X509_V_OK) {
                auto incoming = ssl_recv_prefixed(ssl);
                if (incoming) {
                    const auto reply = handler_(incoming.value());
                    if (reply) {
                        (void)ssl_send_prefixed(ssl, "OK:" + reply.value());
                    } else {
                        (void)ssl_send_prefixed(ssl, "ERR:" + reply.error().message);
                    }
                }
            }
            (void)SSL_shutdown(ssl);
            SSL_free(ssl);
            ::close(cfd);
        }
    });

    return core::VoidResult::ok(core::Unit{});
#endif
}

void TlsBranchServer::stop() {
#if defined(MINDWEAVE_HAS_OPENSSL) && !defined(_WIN32)
    if (!running_.exchange(false)) {
        return;
    }
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (ssl_ctx_ != nullptr) {
        SSL_CTX_free(static_cast<SSL_CTX*>(ssl_ctx_));
        ssl_ctx_ = nullptr;
    }
    bound_port_ = 0U;
#endif
}

core::Result<std::string> tls_send_frame(
    const TlsConfig& tls_config,
    const std::string& host,
    std::uint16_t port,
    std::string_view payload
) {
#if !defined(MINDWEAVE_HAS_OPENSSL) || defined(_WIN32)
    (void)tls_config;
    (void)host;
    (void)port;
    (void)payload;
    return core::Result<std::string>::err(
        core::ErrorCode::ServiceUnavailable,
        "OpenSSL POSIX TLS client transport unavailable in this build/platform"
    );
#else
    if (auto valid = validate_tls_config(tls_config); !valid) {
        return core::Result<std::string>::err(valid.error());
    }

    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    if (ctx == nullptr) {
        return core::Result<std::string>::err(core::ErrorCode::ServiceUnavailable, "SSL_CTX_new failed");
    }
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

    if (SSL_CTX_use_certificate_file(ctx, tls_config.certificate_path.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, tls_config.private_key_path.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1 ||
        SSL_CTX_load_verify_locations(ctx, tls_config.ca_bundle_path.c_str(), nullptr) != 1) {
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Failed loading client TLS cert/key/CA bundle"
        );
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(core::ErrorCode::ServiceUnavailable, "socket() failed");
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(core::ErrorCode::InvalidArgument, "Invalid target IPv4 address");
    }
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(core::ErrorCode::ServiceUnavailable, "TCP connect failed");
    }

    SSL* ssl = SSL_new(ctx);
    if (ssl == nullptr) {
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(core::ErrorCode::ServiceUnavailable, "SSL_new failed");
    }
    SSL_set_fd(ssl, fd);
    if (SSL_connect(ssl) != 1 || SSL_get_verify_result(ssl) != X509_V_OK) {
        const long vres = SSL_get_verify_result(ssl);
        SSL_free(ssl);
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(
            core::ErrorCode::PermissionDenied,
            "TLS handshake or peer certificate verification failed (code " + std::to_string(vres) + ")"
        );
    }

    if (!ssl_send_prefixed(ssl, payload)) {
        (void)SSL_shutdown(ssl);
        SSL_free(ssl);
        ::close(fd);
        SSL_CTX_free(ctx);
        return core::Result<std::string>::err(core::ErrorCode::HandlerFailed, "TLS send failed");
    }

    auto resp = ssl_recv_prefixed(ssl);
    (void)SSL_shutdown(ssl);
    SSL_free(ssl);
    ::close(fd);
    SSL_CTX_free(ctx);
    return resp;
#endif
}

} // namespace mindweave::network
