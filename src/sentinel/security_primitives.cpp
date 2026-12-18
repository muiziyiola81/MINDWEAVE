#include "mindweave/sentinel/security_primitives.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <charconv>
#include <fstream>
#include <sstream>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

#if defined(MINDWEAVE_HAS_OPENSSL)
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace mindweave::sentinel {

namespace {

[[nodiscard]] std::span<const std::uint8_t> as_bytes(std::string_view sv) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(sv.data()), sv.size()};
}

[[nodiscard]] std::string hex_str(std::string_view sv) {
    return to_hex(as_bytes(sv));
}

[[nodiscard]] core::Result<std::string> unhex_str(std::string_view hex) {
    auto bytes = from_hex(hex);
    if (!bytes) {
        return core::Result<std::string>::err(bytes.error());
    }
    return core::Result<std::string>::ok(std::string(bytes.value().begin(), bytes.value().end()));
}

[[nodiscard]] std::vector<std::string_view> split_char(std::string_view sv, char delim) {
    std::vector<std::string_view> parts;
    std::size_t start = 0U;
    while (start <= sv.size()) {
        const std::size_t pos = sv.find(delim, start);
        if (pos == std::string_view::npos) {
            parts.push_back(sv.substr(start));
            break;
        }
        parts.push_back(sv.substr(start, pos - start));
        start = pos + 1U;
    }
    return parts;
}

[[nodiscard]] bool parse_u64_strict(std::string_view sv, std::uint64_t& out) noexcept {
    if (sv.empty()) return false;
    const auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{} && res.ptr == sv.data() + sv.size();
}

} // namespace

core::Result<std::vector<std::uint8_t>> secure_random_bytes(std::size_t length) {
    if (length == 0U || length > 1024U * 1024U) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::InvalidArgument, "Requested random byte length out of range"
        );
    }
    std::vector<std::uint8_t> buf(length, 0U);
#if defined(MINDWEAVE_HAS_OPENSSL)
    if (RAND_bytes(buf.data(), static_cast<int>(buf.size())) != 1) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::ServiceUnavailable, "OpenSSL RAND_bytes failed"
        );
    }
#elif defined(_WIN32)
    const NTSTATUS status = BCryptGenRandom(
        nullptr, buf.data(), static_cast<ULONG>(buf.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG
    );
    if (status != 0) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::ServiceUnavailable, "OS CSPRNG (BCryptGenRandom) failed"
        );
    }
#else
    std::ifstream urandom("/dev/urandom", std::ios::binary);
    if (!urandom) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::ServiceUnavailable, "Failed to open OS CSPRNG (/dev/urandom)"
        );
    }
    urandom.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!urandom || static_cast<std::size_t>(urandom.gcount()) != buf.size()) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::ServiceUnavailable, "Short read from OS CSPRNG (/dev/urandom)"
        );
    }
#endif
    return core::Result<std::vector<std::uint8_t>>::ok(std::move(buf));
}

core::Result<std::string> secure_random_hex(std::size_t byte_length) {
    auto bytes = secure_random_bytes(byte_length);
    if (!bytes) {
        return core::Result<std::string>::err(bytes.error());
    }
    return core::Result<std::string>::ok(to_hex(bytes.value()));
}

bool has_openssl_production_backend() noexcept {
#if defined(MINDWEAVE_HAS_OPENSSL)
    return true;
#else
    return false;
#endif
}

std::string_view active_cipher_suite_label() noexcept {
#if defined(MINDWEAVE_HAS_OPENSSL)
    return "OpenSSL-AES-256-GCM+PBKDF2-HMAC-SHA256+TLS1.3";
#else
    return "Baseline-MWENV1-HMAC-SHA256-CTR (upgrade to OpenSSL AES-256-GCM/Argon2id for production)";
#endif
}

core::Result<std::string> KeyManager::generate_active_key(std::string key_id) {
    if (!core::is_valid_key_part(key_id)) {
        return core::Result<std::string>::err(core::ErrorCode::InvalidArgument, "Invalid key_id");
    }
    auto hex = secure_random_hex(32U);
    if (!hex) {
        return core::Result<std::string>::err(hex.error());
    }
    if (auto res = import_active_key(key_id, hex.value()); !res) {
        return core::Result<std::string>::err(res.error());
    }
    return core::Result<std::string>::ok(std::move(key_id));
}

core::VoidResult KeyManager::import_active_key(std::string key_id, std::string material_hex) {
    if (!core::is_valid_key_part(key_id) || material_hex.size() < 32U) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Key ID must be valid and material at least 16 bytes hex"
        );
    }
    if (!from_hex(material_hex)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Key material is not valid hex");
    }
    std::lock_guard lock(mutex_);
    if (keys_.contains(key_id)) {
        return core::VoidResult::err(core::ErrorCode::AlreadyExists, "Key ID already exists");
    }
    if (!active_key_id_.empty() && keys_.contains(active_key_id_)) {
        auto& prev = keys_.at(active_key_id_);
        if (prev.status == KeyStatus::Active) {
            prev.status = KeyStatus::Retired;
            prev.rotated_at = core::now_utc();
        }
    }
    ManagedKey k;
    k.key_id = key_id;
    k.material_hex = std::move(material_hex);
    k.status = KeyStatus::Active;
    k.version = static_cast<std::uint64_t>(keys_.size() + 1U);
    k.created_at = core::now_utc();
    active_key_id_ = key_id;
    keys_.emplace(std::move(key_id), std::move(k));
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::string> KeyManager::rotate_key(const std::string& old_key_id, std::string new_key_id) {
    {
        std::lock_guard lock(mutex_);
        if (!keys_.contains(old_key_id)) {
            return core::Result<std::string>::err(core::ErrorCode::NotFound, "Old key not found");
        }
        keys_.at(old_key_id).status = KeyStatus::Retired;
        keys_.at(old_key_id).rotated_at = core::now_utc();
    }
    return generate_active_key(std::move(new_key_id));
}

core::VoidResult KeyManager::revoke_key(const std::string& key_id) {
    std::lock_guard lock(mutex_);
    auto it = keys_.find(key_id);
    if (it == keys_.end()) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Key not found");
    }
    it->second.status = KeyStatus::Revoked;
    it->second.rotated_at = core::now_utc();
#if defined(MINDWEAVE_HAS_OPENSSL)
    if (!it->second.material_hex.empty()) {
        OPENSSL_cleanse(it->second.material_hex.data(), it->second.material_hex.size());
    }
#endif
    it->second.material_hex.clear();
    if (active_key_id_ == key_id) {
        active_key_id_.clear();
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<ManagedKey> KeyManager::active_key() const {
    std::lock_guard lock(mutex_);
    if (active_key_id_.empty() || !keys_.contains(active_key_id_)) {
        return core::Result<ManagedKey>::err(core::ErrorCode::NotFound, "No active key configured");
    }
    const auto& k = keys_.at(active_key_id_);
    if (k.status != KeyStatus::Active) {
        return core::Result<ManagedKey>::err(core::ErrorCode::PermissionDenied, "Active key is not usable");
    }
    return core::Result<ManagedKey>::ok(k);
}

core::Result<ManagedKey> KeyManager::lookup_for_verify(const std::string& key_id) const {
    std::lock_guard lock(mutex_);
    const auto it = keys_.find(key_id);
    if (it == keys_.end()) {
        return core::Result<ManagedKey>::err(core::ErrorCode::NotFound, "Signing key not found");
    }
    if (it->second.status == KeyStatus::Revoked) {
        return core::Result<ManagedKey>::err(core::ErrorCode::PermissionDenied, "Signing key is revoked");
    }
    return core::Result<ManagedKey>::ok(it->second);
}

std::vector<ManagedKey> KeyManager::list_keys_metadata() const {
    std::vector<ManagedKey> out;
    std::lock_guard lock(mutex_);
    for (const auto& [id, k] : keys_) {
        (void)id;
        ManagedKey redacted = k;
        redacted.material_hex = "[REDACTED]";
        out.push_back(std::move(redacted));
    }
    return out;
}

NonceReplayGuard::NonceReplayGuard(std::size_t max_tracked)
    : max_tracked_(max_tracked > 0U ? max_tracked : 1U) {}

bool NonceReplayGuard::check_and_record(std::string_view nonce) {
    if (nonce.empty()) {
        return false;
    }
    std::lock_guard lock(mutex_);
    std::string key(nonce);
    if (seen_.contains(key)) {
        return false;
    }
    if (order_.size() >= max_tracked_) {
        const std::string oldest = order_.front();
        order_.erase(order_.begin());
        seen_.erase(oldest);
    }
    seen_.insert(key);
    order_.push_back(std::move(key));
    return true;
}

void NonceReplayGuard::clear() {
    std::lock_guard lock(mutex_);
    seen_.clear();
    order_.clear();
}

core::Result<std::string> issue_auth_token(const KeyManager& keys, const AuthTokenClaims& claims) {
    auto key_res = keys.active_key();
    if (!key_res) {
        return core::Result<std::string>::err(key_res.error());
    }
    if (!core::is_valid_key_part(claims.organisation_id.value) ||
        !core::is_valid_key_part(claims.account_id.value) ||
        claims.expires_at_epoch_sec <= claims.issued_at_epoch_sec) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Invalid auth token claims or expiry window"
        );
    }
    std::string tid = claims.token_id;
    if (tid.empty()) {
        auto rand_tid = secure_random_hex(16U);
        if (!rand_tid) {
            return core::Result<std::string>::err(rand_tid.error());
        }
        tid = rand_tid.value();
    }
    std::ostringstream payload;
    payload << "MWTOK1$" << key_res.value().key_id
            << "$" << hex_str(claims.organisation_id.value)
            << "$" << hex_str(claims.account_id.value)
            << "$" << hex_str(claims.device_id.value)
            << "$" << claims.issued_at_epoch_sec
            << "$" << claims.expires_at_epoch_sec
            << "$" << hex_str(tid);
    const std::string body = payload.str();
    const std::string sig = hmac_sha256_hex(key_res.value().material_hex, body);
    return core::Result<std::string>::ok(body + "$" + sig);
}

core::Result<AuthTokenClaims> verify_auth_token(
    const KeyManager& keys,
    std::string_view token,
    std::uint64_t now_epoch_sec,
    NonceReplayGuard* replay_guard
) {
    const auto parts = split_char(token, '$');
    if (parts.size() != 9U || parts[0] != "MWTOK1") {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::InvalidArgument, "Malformed authentication token"
        );
    }
    const std::string key_id(parts[1]);
    const auto key_res = keys.lookup_for_verify(key_id);
    if (!key_res) {
        return core::Result<AuthTokenClaims>::err(key_res.error());
    }
    const std::size_t last_sep = token.rfind('$');
    const std::string_view body = token.substr(0U, last_sep);
    const std::string_view sig = parts[8];
    const std::string expected_sig = hmac_sha256_hex(key_res.value().material_hex, body);
    if (!constant_time_equal(sig, expected_sig)) {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::PermissionDenied, "Token signature verification failed"
        );
    }

    std::uint64_t iat = 0U;
    std::uint64_t exp = 0U;
    if (!parse_u64_strict(parts[5], iat) || !parse_u64_strict(parts[6], exp)) {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::InvalidArgument, "Token timestamps invalid"
        );
    }
    if (now_epoch_sec > exp || now_epoch_sec + 30U < iat) {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::PermissionDenied, "Token expired or not yet valid"
        );
    }

    const auto org = unhex_str(parts[2]);
    const auto acct = unhex_str(parts[3]);
    const auto dev = unhex_str(parts[4]);
    const auto tid = unhex_str(parts[7]);
    if (!org || !acct || !dev || !tid) {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::InvalidArgument, "Token claim decoding failed"
        );
    }
    if (replay_guard != nullptr && !replay_guard->check_and_record(tid.value())) {
        return core::Result<AuthTokenClaims>::err(
            core::ErrorCode::PermissionDenied, "Token replay detected"
        );
    }

    AuthTokenClaims out;
    out.organisation_id = core::OrganisationId{org.value()};
    out.account_id = core::AccountId{acct.value()};
    out.device_id = core::DeviceId{dev.value()};
    out.issued_at_epoch_sec = iat;
    out.expires_at_epoch_sec = exp;
    out.key_id = key_id;
    out.token_id = tid.value();
    return core::Result<AuthTokenClaims>::ok(std::move(out));
}

core::Result<std::string> seal_aead_aes256_gcm(
    std::string_view key_hex_or_passphrase,
    std::string_view plaintext,
    std::string_view aad
) {
#if !defined(MINDWEAVE_HAS_OPENSSL)
    (void)key_hex_or_passphrase;
    (void)plaintext;
    (void)aad;
    return core::Result<std::string>::err(
        core::ErrorCode::ServiceUnavailable,
        "OpenSSL (MINDWEAVE_HAS_OPENSSL) is not linked; AES-256-GCM unavailable"
    );
#else
    if (key_hex_or_passphrase.empty()) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "AES-256-GCM key must not be empty"
        );
    }
    // Derive a uniform 32-byte key via SHA-256 (or use decoded 32-byte hex key directly).
    Digest256 key_bytes{};
    auto maybe_hex = from_hex(key_hex_or_passphrase);
    if (maybe_hex && maybe_hex.value().size() == 32U) {
        std::copy(maybe_hex.value().begin(), maybe_hex.value().end(), key_bytes.begin());
    } else {
        key_bytes = sha256(key_hex_or_passphrase);
    }

    auto iv_res = secure_random_bytes(12U);
    if (!iv_res) {
        OPENSSL_cleanse(key_bytes.data(), key_bytes.size());
        return core::Result<std::string>::err(iv_res.error());
    }
    const auto& iv = iv_res.value();

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        OPENSSL_cleanse(key_bytes.data(), key_bytes.size());
        return core::Result<std::string>::err(
            core::ErrorCode::ServiceUnavailable, "EVP_CIPHER_CTX_new failed"
        );
    }

    std::vector<std::uint8_t> ciphertext(plaintext.size());
    std::array<std::uint8_t, 16> tag{};
    int len = 0;
    int total_len = 0;
    bool ok = (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1) &&
              (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(iv.size()), nullptr) == 1) &&
              (EVP_EncryptInit_ex(ctx, nullptr, nullptr, key_bytes.data(), iv.data()) == 1);
    if (ok && !aad.empty()) {
        ok = (EVP_EncryptUpdate(ctx, nullptr, &len, as_bytes(aad).data(), static_cast<int>(aad.size())) == 1);
    }
    if (ok && !plaintext.empty()) {
        ok = (EVP_EncryptUpdate(
                  ctx, ciphertext.data(), &len, as_bytes(plaintext).data(), static_cast<int>(plaintext.size())
              ) == 1);
        total_len = len;
    }
    if (ok) {
        ok = (EVP_EncryptFinal_ex(ctx, ciphertext.data() + total_len, &len) == 1);
        total_len += len;
    }
    if (ok) {
        ok = (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, static_cast<int>(tag.size()), tag.data()) == 1);
    }

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key_bytes.data(), key_bytes.size());
    if (!ok) {
        return core::Result<std::string>::err(
            core::ErrorCode::HandlerFailed, "OpenSSL AES-256-GCM encryption failed"
        );
    }
    ciphertext.resize(static_cast<std::size_t>(total_len));
    return core::Result<std::string>::ok(
        "MWGCM1$" + to_hex(iv) + "$" + to_hex(ciphertext) + "$" + to_hex(tag)
    );
#endif
}

core::Result<std::string> open_aead_aes256_gcm(
    std::string_view key_hex_or_passphrase,
    std::string_view sealed_envelope,
    std::string_view aad
) {
#if !defined(MINDWEAVE_HAS_OPENSSL)
    (void)key_hex_or_passphrase;
    (void)sealed_envelope;
    (void)aad;
    return core::Result<std::string>::err(
        core::ErrorCode::ServiceUnavailable,
        "OpenSSL (MINDWEAVE_HAS_OPENSSL) is not linked; AES-256-GCM unavailable"
    );
#else
    const auto parts = split_char(sealed_envelope, '$');
    if (key_hex_or_passphrase.empty() || parts.size() != 4U || parts[0] != "MWGCM1") {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Malformed MWGCM1 envelope or empty key"
        );
    }
    auto iv = from_hex(parts[1]);
    auto ct = from_hex(parts[2]);
    auto tag = from_hex(parts[3]);
    if (!iv || !ct || !tag || iv.value().size() != 12U || tag.value().size() != 16U) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Invalid MWGCM1 iv/ciphertext/tag encoding"
        );
    }

    Digest256 key_bytes{};
    auto maybe_hex = from_hex(key_hex_or_passphrase);
    if (maybe_hex && maybe_hex.value().size() == 32U) {
        std::copy(maybe_hex.value().begin(), maybe_hex.value().end(), key_bytes.begin());
    } else {
        key_bytes = sha256(key_hex_or_passphrase);
    }

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        OPENSSL_cleanse(key_bytes.data(), key_bytes.size());
        return core::Result<std::string>::err(
            core::ErrorCode::ServiceUnavailable, "EVP_CIPHER_CTX_new failed"
        );
    }

    std::vector<std::uint8_t> pt(ct.value().size());
    int len = 0;
    int total_len = 0;
    bool ok = (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1) &&
              (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(iv.value().size()), nullptr) == 1) &&
              (EVP_DecryptInit_ex(ctx, nullptr, nullptr, key_bytes.data(), iv.value().data()) == 1);
    if (ok && !aad.empty()) {
        ok = (EVP_DecryptUpdate(ctx, nullptr, &len, as_bytes(aad).data(), static_cast<int>(aad.size())) == 1);
    }
    if (ok && !ct.value().empty()) {
        ok = (EVP_DecryptUpdate(
                  ctx, pt.data(), &len, ct.value().data(), static_cast<int>(ct.value().size())
              ) == 1);
        total_len = len;
    }
    if (ok) {
        ok = (EVP_CIPHER_CTX_ctrl(
                  ctx, EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.value().size()), tag.value().data()
              ) == 1);
    }
    if (ok) {
        ok = (EVP_DecryptFinal_ex(ctx, pt.data() + total_len, &len) == 1);
        total_len += len;
    }

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key_bytes.data(), key_bytes.size());
    if (!ok) {
        return core::Result<std::string>::err(
            core::ErrorCode::PermissionDenied,
            "OpenSSL AES-256-GCM authentication or decryption failed"
        );
    }
    pt.resize(static_cast<std::size_t>(total_len));
    return core::Result<std::string>::ok(std::string(pt.begin(), pt.end()));
#endif
}

core::Result<std::string> derive_secret_verifier_pbkdf2(
    std::string_view secret,
    std::string_view salt,
    std::uint32_t iterations
) {
#if !defined(MINDWEAVE_HAS_OPENSSL)
    (void)secret;
    (void)salt;
    (void)iterations;
    return core::Result<std::string>::err(
        core::ErrorCode::ServiceUnavailable,
        "OpenSSL (MINDWEAVE_HAS_OPENSSL) is not linked; PBKDF2-HMAC-SHA256 unavailable"
    );
#else
    if (secret.empty() || salt.empty() || iterations < 1000U) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument,
            "PBKDF2 requires non-empty secret/salt and at least 1000 iterations"
        );
    }
    std::array<std::uint8_t, 32> dk{};
    const int rc = PKCS5_PBKDF2_HMAC(
        secret.data(),
        static_cast<int>(secret.size()),
        as_bytes(salt).data(),
        static_cast<int>(salt.size()),
        static_cast<int>(iterations),
        EVP_sha256(),
        static_cast<int>(dk.size()),
        dk.data()
    );
    if (rc != 1) {
        return core::Result<std::string>::err(
            core::ErrorCode::HandlerFailed, "OpenSSL PKCS5_PBKDF2_HMAC failed"
        );
    }
    std::ostringstream oss;
    oss << "MWPBKDF2$" << iterations << "$" << hex_str(salt) << "$" << to_hex(dk);
    OPENSSL_cleanse(dk.data(), dk.size());
    return core::Result<std::string>::ok(oss.str());
#endif
}

bool verify_secret_verifier_pbkdf2(
    std::string_view secret,
    std::string_view encoded_verifier
) noexcept {
#if !defined(MINDWEAVE_HAS_OPENSSL)
    (void)secret;
    (void)encoded_verifier;
    return false;
#else
    const auto parts = split_char(encoded_verifier, '$');
    if (parts.size() != 4U || parts[0] != "MWPBKDF2") {
        return false;
    }
    std::uint64_t iters_u64 = 0U;
    if (!parse_u64_strict(parts[1], iters_u64) || iters_u64 < 1000U || iters_u64 > 10000000U) {
        return false;
    }
    auto salt = unhex_str(parts[2]);
    if (!salt) {
        return false;
    }
    auto computed = derive_secret_verifier_pbkdf2(
        secret, salt.value(), static_cast<std::uint32_t>(iters_u64)
    );
    if (!computed) {
        return false;
    }
    return constant_time_equal(computed.value(), encoded_verifier);
#endif
}

} // namespace mindweave::sentinel
