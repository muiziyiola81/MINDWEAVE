#include "mindweave/core/configuration.hpp"

#include <charconv>
#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <utility>

namespace mindweave::core {

namespace {

[[nodiscard]] std::string make_composite_key(
    ConfigScope scope,
    const OrganisationId& organisation_id,
    std::string_view key
) {
    std::string prefix;
    switch (scope) {
        case ConfigScope::System:
            prefix = "sys";
            break;
        case ConfigScope::Organisation:
            prefix = "org:" + organisation_id.value;
            break;
        case ConfigScope::LocalNode:
            prefix = "node";
            break;
    }
    prefix.push_back(kScopeDelimiter);
    prefix.append(key);
    return prefix;
}

[[nodiscard]] std::string escape_field(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (const char ch : input) {
        switch (ch) {
            case '\\':
                out.append("\\\\");
                break;
            case '\t':
                out.append("\\t");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

[[nodiscard]] Result<std::string> unescape_field(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\\') {
            if (i + 1 >= input.size()) {
                return Result<std::string>::err(
                    ErrorCode::InvalidArgument,
                    "Trailing escape character in serialized configuration"
                );
            }
            ++i;
            switch (input[i]) {
                case '\\':
                    out.push_back('\\');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                default:
                    return Result<std::string>::err(
                        ErrorCode::InvalidArgument,
                        "Unknown escape sequence in serialized configuration"
                    );
            }
        } else {
            out.push_back(input[i]);
        }
    }
    return Result<std::string>::ok(std::move(out));
}

[[nodiscard]] std::vector<std::string_view> split_tabs(std::string_view line) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const auto pos = line.find('\t', start);
        if (pos == std::string_view::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

[[nodiscard]] std::pair<std::string_view, std::string> encode_value(const ConfigValue& val) {
    if (std::holds_alternative<std::string>(val)) {
        return {"s", escape_field(std::get<std::string>(val))};
    }
    if (std::holds_alternative<std::int64_t>(val)) {
        return {"i", std::to_string(std::get<std::int64_t>(val))};
    }
    if (std::holds_alternative<double>(val)) {
        std::ostringstream oss;
        oss.precision(17);
        oss << std::get<double>(val);
        return {"d", oss.str()};
    }
    return {"b", std::get<bool>(val) ? "1" : "0"};
}

[[nodiscard]] Result<ConfigValue> decode_value(std::string_view type_tag, std::string_view raw) {
    if (type_tag == "s") {
        auto unescaped = unescape_field(raw);
        if (!unescaped) {
            return Result<ConfigValue>::err(unescaped.error());
        }
        return Result<ConfigValue>::ok(std::move(unescaped).value());
    }
    if (type_tag == "i") {
        std::int64_t parsed = 0;
        const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), parsed);
        if (ec != std::errc{} || ptr != raw.data() + raw.size()) {
            return Result<ConfigValue>::err(
                ErrorCode::InvalidArgument,
                "Invalid int64 value in serialized configuration"
            );
        }
        return Result<ConfigValue>::ok(parsed);
    }
    if (type_tag == "d") {
        try {
            std::string str{raw};
            std::size_t consumed = 0;
            const double parsed = std::stod(str, &consumed);
            if (consumed != str.size()) {
                return Result<ConfigValue>::err(
                    ErrorCode::InvalidArgument,
                    "Trailing characters in double value in serialized configuration"
                );
            }
            return Result<ConfigValue>::ok(parsed);
        } catch (...) {
            return Result<ConfigValue>::err(
                ErrorCode::InvalidArgument,
                "Invalid double value in serialized configuration"
            );
        }
    }
    if (type_tag == "b") {
        if (raw == "1") {
            return Result<ConfigValue>::ok(true);
        }
        if (raw == "0") {
            return Result<ConfigValue>::ok(false);
        }
        return Result<ConfigValue>::err(
            ErrorCode::InvalidArgument,
            "Invalid bool value in serialized configuration"
        );
    }
    return Result<ConfigValue>::err(
        ErrorCode::InvalidArgument,
        "Unknown value type tag in serialized configuration"
    );
}

} // namespace

VoidResult ConfigurationStore::set_system(std::string key, ConfigValue value, bool locked) {
    if (!is_valid_key_part(key)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "System configuration key must be non-empty and contain no control delimiters"
        );
    }
    const std::string composite = make_composite_key(ConfigScope::System, OrganisationId{}, key);
    return upsert_entry(
        composite,
        ConfigScope::System,
        OrganisationId{},
        std::move(key),
        std::move(value),
        locked
    );
}

VoidResult ConfigurationStore::set_organisation(
    const OrganisationId& organisation_id,
    std::string key,
    ConfigValue value,
    bool locked
) {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(key)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Organisation ID and configuration key must be valid non-empty identifiers"
        );
    }
    const std::string composite =
        make_composite_key(ConfigScope::Organisation, organisation_id, key);
    return upsert_entry(
        composite,
        ConfigScope::Organisation,
        organisation_id,
        std::move(key),
        std::move(value),
        locked
    );
}

VoidResult ConfigurationStore::set_local_node(std::string key, ConfigValue value, bool locked) {
    if (!is_valid_key_part(key)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Local node configuration key must be non-empty and contain no control delimiters"
        );
    }
    const std::string composite = make_composite_key(ConfigScope::LocalNode, OrganisationId{}, key);
    return upsert_entry(
        composite,
        ConfigScope::LocalNode,
        OrganisationId{},
        std::move(key),
        std::move(value),
        locked
    );
}

std::optional<ConfigEntry> ConfigurationStore::get_system(std::string_view key) const {
    if (!is_valid_key_part(key)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it = entries_.find(make_composite_key(ConfigScope::System, OrganisationId{}, key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<ConfigEntry> ConfigurationStore::get_organisation(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    if (!is_valid_key_part(organisation_id.value) || !is_valid_key_part(key)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it =
        entries_.find(make_composite_key(ConfigScope::Organisation, organisation_id, key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<ConfigEntry> ConfigurationStore::get_local_node(std::string_view key) const {
    if (!is_valid_key_part(key)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const auto it =
        entries_.find(make_composite_key(ConfigScope::LocalNode, OrganisationId{}, key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<ConfigEntry> ConfigurationStore::resolve_effective(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    if (!is_valid_key_part(key)) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);

    const auto sys_it =
        entries_.find(make_composite_key(ConfigScope::System, OrganisationId{}, key));
    if (sys_it != entries_.end() && sys_it->second.locked) {
        return sys_it->second;
    }

    if (is_valid_key_part(organisation_id.value)) {
        const auto org_it =
            entries_.find(make_composite_key(ConfigScope::Organisation, organisation_id, key));
        if (org_it != entries_.end()) {
            return org_it->second;
        }
    }

    const auto node_it =
        entries_.find(make_composite_key(ConfigScope::LocalNode, OrganisationId{}, key));
    if (node_it != entries_.end()) {
        return node_it->second;
    }

    if (sys_it != entries_.end()) {
        return sys_it->second;
    }

    return std::nullopt;
}

std::vector<ConfigEntry> ConfigurationStore::list_organisation_entries(
    const OrganisationId& organisation_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<ConfigEntry> result;
    for (const auto& [unused_key, entry] : entries_) {
        (void)unused_key;
        if (entry.scope == ConfigScope::Organisation && entry.organisation_id == organisation_id) {
            result.push_back(entry);
        }
    }
    return result;
}

std::optional<std::string> ConfigurationStore::get_effective_string(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    const auto entry = resolve_effective(organisation_id, key);
    if (!entry.has_value() || !std::holds_alternative<std::string>(entry->value)) {
        return std::nullopt;
    }
    return std::get<std::string>(entry->value);
}

std::optional<std::int64_t> ConfigurationStore::get_effective_int64(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    const auto entry = resolve_effective(organisation_id, key);
    if (!entry.has_value() || !std::holds_alternative<std::int64_t>(entry->value)) {
        return std::nullopt;
    }
    return std::get<std::int64_t>(entry->value);
}

std::optional<double> ConfigurationStore::get_effective_double(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    const auto entry = resolve_effective(organisation_id, key);
    if (!entry.has_value() || !std::holds_alternative<double>(entry->value)) {
        return std::nullopt;
    }
    return std::get<double>(entry->value);
}

std::optional<bool> ConfigurationStore::get_effective_bool(
    const OrganisationId& organisation_id,
    std::string_view key
) const {
    const auto entry = resolve_effective(organisation_id, key);
    if (!entry.has_value() || !std::holds_alternative<bool>(entry->value)) {
        return std::nullopt;
    }
    return std::get<bool>(entry->value);
}

std::uint64_t ConfigurationStore::subscribe(ConfigChangeCallback callback) {
    std::unique_lock lock(mutex_);
    const std::uint64_t id = next_subscription_id_++;
    subscribers_.emplace(id, std::move(callback));
    return id;
}

void ConfigurationStore::unsubscribe(std::uint64_t subscription_id) {
    std::unique_lock lock(mutex_);
    subscribers_.erase(subscription_id);
}

std::string ConfigurationStore::serialize() const {
    std::shared_lock lock(mutex_);
    std::string out = "MWCFG1\n";
    for (const auto& [unused_key, entry] : entries_) {
        (void)unused_key;
        std::string scope_code;
        switch (entry.scope) {
            case ConfigScope::System:
                scope_code = "sys";
                break;
            case ConfigScope::Organisation:
                scope_code = "org";
                break;
            case ConfigScope::LocalNode:
                scope_code = "node";
                break;
        }
        const auto [type_tag, encoded_val] = encode_value(entry.value);
        out.append(scope_code)
            .push_back('\t');
        out.append(escape_field(entry.organisation_id.value))
            .push_back('\t');
        out.append(escape_field(entry.key))
            .push_back('\t');
        out.append(entry.locked ? "1" : "0")
            .push_back('\t');
        out.append(std::to_string(entry.metadata.version))
            .push_back('\t');
        out.append(type_tag)
            .push_back('\t');
        out.append(encoded_val)
            .push_back('\n');
    }
    return out;
}

VoidResult ConfigurationStore::load_serialized(std::string_view serialized) {
    const auto header_end = serialized.find('\n');
    if (header_end == std::string_view::npos || serialized.substr(0, header_end) != "MWCFG1") {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Invalid configuration snapshot header (expected MWCFG1)"
        );
    }

    std::vector<ConfigEntry> parsed_entries;
    std::size_t pos = header_end + 1;
    while (pos < serialized.size()) {
        const auto line_end = serialized.find('\n', pos);
        const std::string_view line = (line_end == std::string_view::npos)
            ? serialized.substr(pos)
            : serialized.substr(pos, line_end - pos);
        pos = (line_end == std::string_view::npos) ? serialized.size() : line_end + 1;

        if (line.empty()) {
            continue;
        }

        const auto fields = split_tabs(line);
        if (fields.size() != 7U) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Malformed line in serialized configuration snapshot"
            );
        }

        ConfigScope scope = ConfigScope::System;
        if (fields[0] == "sys") {
            scope = ConfigScope::System;
        } else if (fields[0] == "org") {
            scope = ConfigScope::Organisation;
        } else if (fields[0] == "node") {
            scope = ConfigScope::LocalNode;
        } else {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Unknown configuration scope in snapshot"
            );
        }

        auto org_res = unescape_field(fields[1]);
        auto key_res = unescape_field(fields[2]);
        if (!org_res || !key_res) {
            return VoidResult::err(ErrorCode::InvalidArgument, "Invalid escaped field in snapshot");
        }
        if (!is_valid_key_part(key_res.value())) {
            return VoidResult::err(ErrorCode::InvalidArgument, "Invalid configuration key in snapshot");
        }
        if (scope == ConfigScope::Organisation && !is_valid_key_part(org_res.value())) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Organisation-scoped entry missing valid organisation ID"
            );
        }

        bool locked = false;
        if (fields[3] == "1") {
            locked = true;
        } else if (fields[3] != "0") {
            return VoidResult::err(ErrorCode::InvalidArgument, "Invalid lock flag in snapshot");
        }

        std::uint64_t version = 1;
        const auto [vptr, vec] =
            std::from_chars(fields[4].data(), fields[4].data() + fields[4].size(), version);
        if (vec != std::errc{} || vptr != fields[4].data() + fields[4].size() || version == 0U) {
            return VoidResult::err(ErrorCode::InvalidArgument, "Invalid version in snapshot");
        }

        auto val_res = decode_value(fields[5], fields[6]);
        if (!val_res) {
            return VoidResult::err(val_res.error());
        }

        parsed_entries.push_back(ConfigEntry{
            .scope = scope,
            .organisation_id = OrganisationId{std::move(org_res).value()},
            .key = std::move(key_res).value(),
            .value = std::move(val_res).value(),
            .locked = locked,
            .metadata = RecordMetadata{.version = version, .updated_at = now_utc()},
        });
    }

    // Apply atomically only after the entire snapshot validates cleanly.
    std::vector<ConfigEntry> changed;
    {
        std::unique_lock lock(mutex_);
        // Reject if any incoming entry attempts to overwrite an existing locked entry.
        for (const auto& entry : parsed_entries) {
            const std::string composite =
                make_composite_key(entry.scope, entry.organisation_id, entry.key);
            const auto existing = entries_.find(composite);
            if (existing != entries_.end() && existing->second.locked) {
                return VoidResult::err(
                    ErrorCode::ConfigurationLocked,
                    "Snapshot cannot overwrite locked configuration entry '" + entry.key + "'"
                );
            }
        }
        for (auto& entry : parsed_entries) {
            const std::string composite =
                make_composite_key(entry.scope, entry.organisation_id, entry.key);
            entries_.insert_or_assign(composite, entry);
            changed.push_back(std::move(entry));
        }
    }

    for (const auto& entry : changed) {
        notify_subscribers(entry);
    }
    return VoidResult::ok(Unit{});
}

ConfigurationStore::Snapshot ConfigurationStore::snapshot() const {
    std::shared_lock lock(mutex_);
    return entries_;
}

void ConfigurationStore::restore(Snapshot snapshot) {
    std::unique_lock lock(mutex_);
    entries_ = std::move(snapshot);
}

VoidResult ConfigurationStore::upsert_entry(
    const std::string& composite_key,
    ConfigScope scope,
    OrganisationId organisation_id,
    std::string key,
    ConfigValue value,
    bool locked
) {
    ConfigEntry saved_entry;
    {
        std::unique_lock lock(mutex_);
        const auto existing = entries_.find(composite_key);
        if (existing != entries_.end() && existing->second.locked) {
            return VoidResult::err(
                ErrorCode::ConfigurationLocked,
                "Configuration entry '" + key + "' is locked and cannot be overwritten"
            );
        }

        const std::uint64_t next_version =
            (existing != entries_.end()) ? existing->second.metadata.version + 1U : 1U;

        saved_entry = ConfigEntry{
            .scope = scope,
            .organisation_id = std::move(organisation_id),
            .key = std::move(key),
            .value = std::move(value),
            .locked = locked,
            .metadata = RecordMetadata{.version = next_version, .updated_at = now_utc()},
        };
        entries_.insert_or_assign(composite_key, saved_entry);
    }

    notify_subscribers(saved_entry);
    return VoidResult::ok(Unit{});
}

void ConfigurationStore::notify_subscribers(const ConfigEntry& entry) {
    std::vector<ConfigChangeCallback> callbacks;
    {
        std::shared_lock lock(mutex_);
        callbacks.reserve(subscribers_.size());
        for (const auto& [unused_id, cb] : subscribers_) {
            (void)unused_id;
            if (cb) {
                callbacks.push_back(cb);
            }
        }
    }
    for (const auto& cb : callbacks) {
        cb(entry);
    }
}

} // namespace mindweave::core
