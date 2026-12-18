#pragma once

#include "mindweave/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mindweave::sentinel {

using Digest256 = std::array<std::uint8_t, 32>;

// Zero-dependency SHA-256 implementation matching the FIPS 180-4 specification.
// NOTE: Not a FIPS 140-2/140-3 validated cryptographic module.
[[nodiscard]] Digest256 sha256(std::span<const std::uint8_t> data);
[[nodiscard]] Digest256 sha256(std::string_view text);
[[nodiscard]] std::string sha256_hex(std::span<const std::uint8_t> data);
[[nodiscard]] std::string sha256_hex(std::string_view text);

// RFC 2104 HMAC-SHA256 implementation.
[[nodiscard]] Digest256 hmac_sha256(
    std::span<const std::uint8_t> key,
    std::span<const std::uint8_t> message
);
[[nodiscard]] std::string hmac_sha256_hex(std::string_view key, std::string_view message);

// Hex encoding / decoding helpers.
[[nodiscard]] std::string to_hex(std::span<const std::uint8_t> bytes);
[[nodiscard]] core::Result<std::vector<std::uint8_t>> from_hex(std::string_view hex);

// Constant-time comparison preventing timing side-channel leaks.
[[nodiscard]] bool constant_time_equal(
    std::span<const std::uint8_t> lhs,
    std::span<const std::uint8_t> rhs
) noexcept;
[[nodiscard]] bool constant_time_equal(std::string_view lhs, std::string_view rhs) noexcept;

// Salted iterated HMAC-SHA256 password/PIN derivation ("MWKDF1$<rounds>$<salt_hex>$<hash_hex>").
// NOTE: Zero-dependency baseline verifier for environments without OpenSSL/libsodium;
// production builds should replace or layer Argon2id/scrypt when external crypto SDKs are linked.
[[nodiscard]] std::string derive_secret_verifier(
    std::string_view secret,
    std::string_view salt,
    std::uint32_t iterations = 2000U
);
[[nodiscard]] bool verify_secret_verifier(
    std::string_view secret,
    std::string_view encoded_verifier
) noexcept;

// Authenticated envelope for local backup/record confidentiality + integrity protection.
// Uses HMAC-SHA256 counter-mode keystream + Encrypt-then-MAC authentication tag.
// NOTE: Zero-dependency baseline envelope; replace stream cipher with AES-256-GCM or
// ChaCha20-Poly1305 when OpenSSL/libsodium is linked in production deployments.
[[nodiscard]] core::Result<std::string> seal_authenticated_envelope(
    std::string_view key,
    std::string_view nonce,
    std::string_view plaintext
);
[[nodiscard]] core::Result<std::string> open_authenticated_envelope(
    std::string_view key,
    std::string_view sealed_envelope
);

} // namespace mindweave::sentinel
