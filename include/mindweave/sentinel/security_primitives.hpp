#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mindweave::sentinel {

enum class KeyStatus {
    Active,
    Retired,   // Decrypt/verify only; not used for new seals/signatures
    Revoked    // Rejected for all operations
};

struct ManagedKey {
    std::string key_id;
    std::string material_hex;
    KeyStatus status{KeyStatus::Active};
    std::uint64_t version{1};
    core::Timestamp created_at{};
    core::Timestamp rotated_at{};
};

struct AuthTokenClaims {
    core::OrganisationId organisation_id;
    core::AccountId account_id;
    core::DeviceId device_id;
    std::uint64_t issued_at_epoch_sec{0};
    std::uint64_t expires_at_epoch_sec{0};
    std::string key_id;
    std::string token_id;
};

// OS-backed cryptographically secure random bytes (/dev/urandom on Linux, BCryptGenRandom on Windows).
// Fails loudly instead of falling back to weak PRNGs (std::rand / mt19937).
[[nodiscard]] core::Result<std::vector<std::uint8_t>> secure_random_bytes(std::size_t length);
[[nodiscard]] core::Result<std::string> secure_random_hex(std::size_t byte_length);

// Reports whether production external crypto backend (OpenSSL AES-256-GCM / Argon2id) is linked.
[[nodiscard]] bool has_openssl_production_backend() noexcept;
[[nodiscard]] std::string_view active_cipher_suite_label() noexcept;

// Key lifecycle & rotation manager with zero-downtime decrypt of Retired keys
// and hard rejection of Revoked keys.
class KeyManager {
public:
    KeyManager() = default;

    core::Result<std::string> generate_active_key(std::string key_id);
    core::VoidResult import_active_key(std::string key_id, std::string material_hex);
    core::Result<std::string> rotate_key(const std::string& old_key_id, std::string new_key_id);
    core::VoidResult revoke_key(const std::string& key_id);

    [[nodiscard]] core::Result<ManagedKey> active_key() const;
    [[nodiscard]] core::Result<ManagedKey> lookup_for_verify(const std::string& key_id) const;
    [[nodiscard]] std::vector<ManagedKey> list_keys_metadata() const; // Redacts material_hex!

private:
    mutable std::mutex mutex_;
    std::string active_key_id_;
    std::map<std::string, ManagedKey> keys_;
};

// Bounded nonce replay-protection guard for tokens and network frames.
class NonceReplayGuard {
public:
    explicit NonceReplayGuard(std::size_t max_tracked = 4096U);

    // Returns true if nonce is fresh and records it; false if replayed or empty.
    [[nodiscard]] bool check_and_record(std::string_view nonce);
    void clear();

private:
    std::size_t max_tracked_;
    std::mutex mutex_;
    std::set<std::string> seen_;
    std::vector<std::string> order_;
};

// Signed, expiring, tenant- and device-bound authentication tokens using HMAC-SHA256.
// Format: "MWTOK1$<key_id>$<org_hex>$<acct_hex>$<dev_hex>$<iat>$<exp>$<tid_hex>$<sig_hex>"
[[nodiscard]] core::Result<std::string> issue_auth_token(
    const KeyManager& keys,
    const AuthTokenClaims& claims
);
[[nodiscard]] core::Result<AuthTokenClaims> verify_auth_token(
    const KeyManager& keys,
    std::string_view token,
    std::uint64_t now_epoch_sec,
    NonceReplayGuard* replay_guard = nullptr
);

// Production AEAD using OpenSSL EVP AES-256-GCM (requires MINDWEAVE_HAS_OPENSSL=1).
// Format: "MWGCM1$<iv_hex>$<ciphertext_hex>$<tag_hex>"
// Fails loudly with ServiceUnavailable if OpenSSL is not linked.
[[nodiscard]] core::Result<std::string> seal_aead_aes256_gcm(
    std::string_view key_hex_or_passphrase,
    std::string_view plaintext,
    std::string_view aad = {}
);
[[nodiscard]] core::Result<std::string> open_aead_aes256_gcm(
    std::string_view key_hex_or_passphrase,
    std::string_view sealed_envelope,
    std::string_view aad = {}
);

// Production password/secret verifier using OpenSSL PKCS5_PBKDF2_HMAC (SHA-256).
// Format: "MWPBKDF2$<iterations>$<salt_hex>$<derived_key_hex>"
[[nodiscard]] core::Result<std::string> derive_secret_verifier_pbkdf2(
    std::string_view secret,
    std::string_view salt,
    std::uint32_t iterations = 100000U
);
[[nodiscard]] bool verify_secret_verifier_pbkdf2(
    std::string_view secret,
    std::string_view encoded_verifier
) noexcept;

} // namespace mindweave::sentinel
