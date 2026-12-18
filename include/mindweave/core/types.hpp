#pragma once

#include <chrono>
#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

namespace mindweave::core {

inline constexpr char kScopeDelimiter = '\x1F';

template <typename Tag>
struct StrongId {
    std::string value;

    [[nodiscard]] bool empty() const noexcept {
        return value.empty();
    }

    [[nodiscard]] std::string_view view() const noexcept {
        return value;
    }

    [[nodiscard]] auto operator<=>(const StrongId&) const noexcept = default;
};

struct OrganisationTag {};
struct AccountTag {};
struct RoleTag {};
struct DeviceTag {};
struct ServiceTag {};
struct MessageTag {};
struct CorrelationTag {};

using OrganisationId = StrongId<OrganisationTag>;
using AccountId = StrongId<AccountTag>;
using RoleId = StrongId<RoleTag>;
using DeviceId = StrongId<DeviceTag>;
using ServiceId = StrongId<ServiceTag>;
using MessageId = StrongId<MessageTag>;
using CorrelationId = StrongId<CorrelationTag>;

using Timestamp = std::chrono::system_clock::time_point;

[[nodiscard]] inline Timestamp now_utc() noexcept {
    return std::chrono::system_clock::now();
}

// Version and timestamp metadata supporting future PostgreSQL/SQLite optimistic concurrency
// and synchronisation adapters.
struct RecordMetadata {
    std::uint64_t version{1};
    Timestamp updated_at{};
};

[[nodiscard]] constexpr bool is_valid_key_part(std::string_view part) noexcept {
    return !part.empty() && part.find(kScopeDelimiter) == std::string_view::npos &&
           part.find('\0') == std::string_view::npos;
}

[[nodiscard]] inline std::string make_scoped_key(
    const OrganisationId& organisation_id,
    std::string_view entity_id
) {
    std::string key = organisation_id.value;
    key.push_back(kScopeDelimiter);
    key.append(entity_id);
    return key;
}

} // namespace mindweave::core
