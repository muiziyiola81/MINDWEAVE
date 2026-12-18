#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace mindweave::core {

enum class ConfigScope {
    System,
    Organisation,
    LocalNode
};

[[nodiscard]] constexpr std::string_view to_string(ConfigScope scope) noexcept {
    switch (scope) {
        case ConfigScope::System:
            return "System";
        case ConfigScope::Organisation:
            return "Organisation";
        case ConfigScope::LocalNode:
            return "LocalNode";
    }
    return "Unknown";
}

using ConfigValue = std::variant<std::string, std::int64_t, double, bool>;

struct ConfigEntry {
    ConfigScope scope{ConfigScope::System};
    OrganisationId organisation_id;
    std::string key;
    ConfigValue value;
    bool locked{false};
    RecordMetadata metadata;
};

using ConfigChangeCallback = std::function<void(const ConfigEntry&)>;

class IConfigurationStore {
public:
    virtual ~IConfigurationStore() = default;

    virtual VoidResult set_system(std::string key, ConfigValue value, bool locked = false) = 0;
    virtual VoidResult set_organisation(
        const OrganisationId& organisation_id,
        std::string key,
        ConfigValue value,
        bool locked = false
    ) = 0;
    virtual VoidResult set_local_node(std::string key, ConfigValue value, bool locked = false) = 0;

    [[nodiscard]] virtual std::optional<ConfigEntry> get_system(std::string_view key) const = 0;
    [[nodiscard]] virtual std::optional<ConfigEntry> get_organisation(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const = 0;
    [[nodiscard]] virtual std::optional<ConfigEntry> get_local_node(std::string_view key) const = 0;

    // Precedence: Locked System -> Locked Organisation -> Organisation -> LocalNode -> System.
    [[nodiscard]] virtual std::optional<ConfigEntry> resolve_effective(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const = 0;

    [[nodiscard]] virtual std::vector<ConfigEntry> list_organisation_entries(
        const OrganisationId& organisation_id
    ) const = 0;
};

class ConfigurationStore final : public IConfigurationStore {
public:
    using Snapshot = std::unordered_map<std::string, ConfigEntry>;

    ConfigurationStore() = default;
    ConfigurationStore(const ConfigurationStore&) = delete;
    ConfigurationStore& operator=(const ConfigurationStore&) = delete;
    ConfigurationStore(ConfigurationStore&&) = delete;
    ConfigurationStore& operator=(ConfigurationStore&&) = delete;

    VoidResult set_system(std::string key, ConfigValue value, bool locked = false) override;
    VoidResult set_organisation(
        const OrganisationId& organisation_id,
        std::string key,
        ConfigValue value,
        bool locked = false
    ) override;
    VoidResult set_local_node(std::string key, ConfigValue value, bool locked = false) override;

    [[nodiscard]] std::optional<ConfigEntry> get_system(std::string_view key) const override;
    [[nodiscard]] std::optional<ConfigEntry> get_organisation(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const override;
    [[nodiscard]] std::optional<ConfigEntry> get_local_node(std::string_view key) const override;

    [[nodiscard]] std::optional<ConfigEntry> resolve_effective(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const override;

    [[nodiscard]] std::vector<ConfigEntry> list_organisation_entries(
        const OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] std::optional<std::string> get_effective_string(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const;
    [[nodiscard]] std::optional<std::int64_t> get_effective_int64(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const;
    [[nodiscard]] std::optional<double> get_effective_double(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const;
    [[nodiscard]] std::optional<bool> get_effective_bool(
        const OrganisationId& organisation_id,
        std::string_view key
    ) const;

    std::uint64_t subscribe(ConfigChangeCallback callback);
    void unsubscribe(std::uint64_t subscription_id);

    // Deterministic text serialization for local config persistence (no external dependencies).
    [[nodiscard]] std::string serialize() const;
    VoidResult load_serialized(std::string_view serialized);

    [[nodiscard]] Snapshot snapshot() const;
    void restore(Snapshot snapshot);

private:
    VoidResult upsert_entry(
        const std::string& composite_key,
        ConfigScope scope,
        OrganisationId organisation_id,
        std::string key,
        ConfigValue value,
        bool locked
    );

    void notify_subscribers(const ConfigEntry& entry);

    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, ConfigEntry> entries_;
    std::uint64_t next_subscription_id_{1};
    std::unordered_map<std::uint64_t, ConfigChangeCallback> subscribers_;
};

} // namespace mindweave::core
