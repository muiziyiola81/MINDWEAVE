#include "mindweave/sentinel/crypto.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <sstream>

namespace mindweave::sentinel {

namespace {

constexpr std::array<std::uint32_t, 64> kSha256RoundConstants{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

[[nodiscard]] constexpr std::uint32_t rotr(std::uint32_t x, std::uint32_t n) noexcept {
    return (x >> n) | (x << (32U - n));
}

[[nodiscard]] std::span<const std::uint8_t> as_bytes(std::string_view sv) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(sv.data()), sv.size()};
}

[[nodiscard]] std::vector<std::uint8_t> keystream_xor(
    std::span<const std::uint8_t> enc_key,
    std::span<const std::uint8_t> nonce,
    std::span<const std::uint8_t> input
) {
    std::vector<std::uint8_t> out(input.size());
    std::uint64_t counter = 0U;
    std::size_t offset = 0U;
    while (offset < input.size()) {
        std::vector<std::uint8_t> block_input;
        block_input.reserve(nonce.size() + 8U);
        block_input.insert(block_input.end(), nonce.begin(), nonce.end());
        for (int i = 7; i >= 0; --i) {
            block_input.push_back(static_cast<std::uint8_t>((counter >> (i * 8)) & 0xffU));
        }
        const Digest256 ks = hmac_sha256(enc_key, block_input);
        const std::size_t chunk = std::min<std::size_t>(ks.size(), input.size() - offset);
        for (std::size_t i = 0U; i < chunk; ++i) {
            out[offset + i] = static_cast<std::uint8_t>(input[offset + i] ^ ks[i]);
        }
        offset += chunk;
        ++counter;
    }
    return out;
}

} // namespace

Digest256 sha256(std::span<const std::uint8_t> data) {
    std::array<std::uint32_t, 8> h{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
    };

    const std::uint64_t bit_len = static_cast<std::uint64_t>(data.size()) * 8U;
    std::vector<std::uint8_t> padded(data.begin(), data.end());
    padded.push_back(0x80U);
    while ((padded.size() % 64U) != 56U) {
        padded.push_back(0x00U);
    }
    for (int i = 7; i >= 0; --i) {
        padded.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xffU));
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t chunk = 0U; chunk < padded.size(); chunk += 64U) {
        for (std::size_t i = 0U; i < 16U; ++i) {
            const std::size_t base = chunk + (i * 4U);
            w[i] = (static_cast<std::uint32_t>(padded[base]) << 24U) |
                   (static_cast<std::uint32_t>(padded[base + 1U]) << 16U) |
                   (static_cast<std::uint32_t>(padded[base + 2U]) << 8U) |
                   static_cast<std::uint32_t>(padded[base + 3U]);
        }
        for (std::size_t i = 16U; i < 64U; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15U], 7U) ^ rotr(w[i - 15U], 18U) ^ (w[i - 15U] >> 3U);
            const std::uint32_t s1 = rotr(w[i - 2U], 17U) ^ rotr(w[i - 2U], 19U) ^ (w[i - 2U] >> 10U);
            w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
        }

        std::uint32_t a = h[0];
        std::uint32_t b = h[1];
        std::uint32_t c = h[2];
        std::uint32_t d = h[3];
        std::uint32_t e = h[4];
        std::uint32_t f = h[5];
        std::uint32_t g = h[6];
        std::uint32_t hh = h[7];

        for (std::size_t i = 0U; i < 64U; ++i) {
            const std::uint32_t S1 = rotr(e, 6U) ^ rotr(e, 11U) ^ rotr(e, 25U);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + S1 + ch + kSha256RoundConstants[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2U) ^ rotr(a, 13U) ^ rotr(a, 22U);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;

            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    Digest256 digest{};
    for (std::size_t i = 0U; i < 8U; ++i) {
        digest[i * 4U] = static_cast<std::uint8_t>((h[i] >> 24U) & 0xffU);
        digest[i * 4U + 1U] = static_cast<std::uint8_t>((h[i] >> 16U) & 0xffU);
        digest[i * 4U + 2U] = static_cast<std::uint8_t>((h[i] >> 8U) & 0xffU);
        digest[i * 4U + 3U] = static_cast<std::uint8_t>(h[i] & 0xffU);
    }
    return digest;
}

Digest256 sha256(std::string_view text) {
    return sha256(as_bytes(text));
}

std::string sha256_hex(std::span<const std::uint8_t> data) {
    const Digest256 d = sha256(data);
    return to_hex(d);
}

std::string sha256_hex(std::string_view text) {
    return sha256_hex(as_bytes(text));
}

Digest256 hmac_sha256(
    std::span<const std::uint8_t> key,
    std::span<const std::uint8_t> message
) {
    constexpr std::size_t kBlockSize = 64U;
    std::array<std::uint8_t, kBlockSize> key_block{};
    if (key.size() > kBlockSize) {
        const Digest256 hashed = sha256(key);
        std::copy(hashed.begin(), hashed.end(), key_block.begin());
    } else {
        std::copy(key.begin(), key.end(), key_block.begin());
    }

    std::vector<std::uint8_t> inner;
    inner.reserve(kBlockSize + message.size());
    for (std::size_t i = 0U; i < kBlockSize; ++i) {
        inner.push_back(static_cast<std::uint8_t>(key_block[i] ^ 0x36U));
    }
    inner.insert(inner.end(), message.begin(), message.end());
    const Digest256 inner_hash = sha256(inner);

    std::array<std::uint8_t, kBlockSize + 32U> outer{};
    for (std::size_t i = 0U; i < kBlockSize; ++i) {
        outer[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x5cU);
    }
    std::copy(inner_hash.begin(), inner_hash.end(), outer.begin() + static_cast<std::ptrdiff_t>(kBlockSize));
    return sha256(outer);
}

std::string hmac_sha256_hex(std::string_view key, std::string_view message) {
    const Digest256 mac = hmac_sha256(as_bytes(key), as_bytes(message));
    return to_hex(mac);
}

std::string to_hex(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2U);
    for (const std::uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4U) & 0x0fU]);
        out.push_back(kHex[b & 0x0fU]);
    }
    return out;
}

core::Result<std::vector<std::uint8_t>> from_hex(std::string_view hex) {
    if ((hex.size() % 2U) != 0U) {
        return core::Result<std::vector<std::uint8_t>>::err(
            core::ErrorCode::InvalidArgument, "Hex string length must be even"
        );
    }
    auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2U);
    for (std::size_t i = 0U; i < hex.size(); i += 2U) {
        const int hi = nibble(hex[i]);
        const int lo = nibble(hex[i + 1U]);
        if (hi < 0 || lo < 0) {
            return core::Result<std::vector<std::uint8_t>>::err(
                core::ErrorCode::InvalidArgument, "Invalid hex character"
            );
        }
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return core::Result<std::vector<std::uint8_t>>::ok(std::move(out));
}

bool constant_time_equal(
    std::span<const std::uint8_t> lhs,
    std::span<const std::uint8_t> rhs
) noexcept {
    const std::size_t max_len = std::max(lhs.size(), rhs.size());
    std::uint8_t diff = (lhs.size() == rhs.size()) ? 0U : 1U;
    for (std::size_t i = 0U; i < max_len; ++i) {
        const std::uint8_t a = i < lhs.size() ? lhs[i] : 0U;
        const std::uint8_t b = i < rhs.size() ? rhs[i] : 0U;
        diff = static_cast<std::uint8_t>(diff | static_cast<std::uint8_t>(a ^ b));
    }
    return diff == 0U;
}

bool constant_time_equal(std::string_view lhs, std::string_view rhs) noexcept {
    return constant_time_equal(as_bytes(lhs), as_bytes(rhs));
}

std::string derive_secret_verifier(
    std::string_view secret,
    std::string_view salt,
    std::uint32_t iterations
) {
    const std::uint32_t safe_iters = std::max<std::uint32_t>(1U, iterations);
    Digest256 dk = hmac_sha256(as_bytes(secret), as_bytes(salt));
    for (std::uint32_t i = 1U; i < safe_iters; ++i) {
        dk = hmac_sha256(as_bytes(secret), dk);
    }
    std::ostringstream oss;
    oss << "MWKDF1$" << safe_iters << "$" << to_hex(as_bytes(salt)) << "$" << to_hex(dk);
    return oss.str();
}

bool verify_secret_verifier(std::string_view secret, std::string_view encoded_verifier) noexcept {
    if (!encoded_verifier.starts_with("MWKDF1$")) {
        return false;
    }
    const std::string_view rest = encoded_verifier.substr(7U);
    const std::size_t d1 = rest.find('$');
    if (d1 == std::string_view::npos) {
        return false;
    }
    const std::size_t d2 = rest.find('$', d1 + 1U);
    if (d2 == std::string_view::npos) {
        return false;
    }
    std::uint32_t iterations = 0U;
    const std::string_view iter_sv = rest.substr(0U, d1);
    const auto parsed = std::from_chars(iter_sv.data(), iter_sv.data() + iter_sv.size(), iterations);
    if (parsed.ec != std::errc{} || parsed.ptr != iter_sv.data() + iter_sv.size() || iterations == 0U) {
        return false;
    }
    const auto salt_bytes = from_hex(rest.substr(d1 + 1U, d2 - d1 - 1U));
    if (!salt_bytes) {
        return false;
    }
    const std::string_view salt_sv(
        reinterpret_cast<const char*>(salt_bytes.value().data()),
        salt_bytes.value().size()
    );
    const std::string computed = derive_secret_verifier(secret, salt_sv, iterations);
    return constant_time_equal(computed, encoded_verifier);
}

core::Result<std::string> seal_authenticated_envelope(
    std::string_view key,
    std::string_view nonce,
    std::string_view plaintext
) {
    if (key.empty() || nonce.empty()) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Envelope key and nonce must be non-empty"
        );
    }
    const Digest256 enc_key = hmac_sha256(as_bytes(key), as_bytes("mw-env-enc"));
    const Digest256 mac_key = hmac_sha256(as_bytes(key), as_bytes("mw-env-mac"));
    const auto ct = keystream_xor(enc_key, as_bytes(nonce), as_bytes(plaintext));

    std::string header = "MWENV1$" + to_hex(as_bytes(nonce)) + "$" + to_hex(ct);
    const std::string tag = hmac_sha256_hex(
        std::string_view(reinterpret_cast<const char*>(mac_key.data()), mac_key.size()),
        header
    );
    return core::Result<std::string>::ok(header + "$" + tag);
}

core::Result<std::string> open_authenticated_envelope(
    std::string_view key,
    std::string_view sealed_envelope
) {
    if (key.empty() || !sealed_envelope.starts_with("MWENV1$")) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Malformed envelope or empty key"
        );
    }
    const std::size_t last_sep = sealed_envelope.rfind('$');
    if (last_sep == std::string_view::npos || last_sep <= 7U) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Envelope missing authentication tag"
        );
    }
    const std::string_view header = sealed_envelope.substr(0U, last_sep);
    const std::string_view tag_hex = sealed_envelope.substr(last_sep + 1U);

    const Digest256 enc_key = hmac_sha256(as_bytes(key), as_bytes("mw-env-enc"));
    const Digest256 mac_key = hmac_sha256(as_bytes(key), as_bytes("mw-env-mac"));
    const std::string expected_tag = hmac_sha256_hex(
        std::string_view(reinterpret_cast<const char*>(mac_key.data()), mac_key.size()),
        header
    );
    if (!constant_time_equal(tag_hex, expected_tag)) {
        return core::Result<std::string>::err(
            core::ErrorCode::PermissionDenied, "Envelope authentication tag verification failed"
        );
    }

    const std::string_view body = header.substr(7U);
    const std::size_t mid_sep = body.find('$');
    if (mid_sep == std::string_view::npos) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Envelope body missing ciphertext separator"
        );
    }
    const auto nonce_bytes = from_hex(body.substr(0U, mid_sep));
    const auto ct_bytes = from_hex(body.substr(mid_sep + 1U));
    if (!nonce_bytes || !ct_bytes) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidArgument, "Envelope contains invalid hex encoding"
        );
    }
    const auto pt = keystream_xor(enc_key, nonce_bytes.value(), ct_bytes.value());
    return core::Result<std::string>::ok(std::string(pt.begin(), pt.end()));
}

} // namespace mindweave::sentinel
