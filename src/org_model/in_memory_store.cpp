#include "mindweave/org_model/storage.hpp"

#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <utility>

namespace mindweave::org_model {

namespace {

[[nodiscard]] std::string json_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 2U);
    for (const char ch : input) {
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

void write_attr_value(std::ostringstream& oss, const AttributeValue& val) {
    if (std::holds_alternative<std::string>(val)) {
        oss << "\"" << json_escape(std::get<std::string>(val)) << "\"";
    } else if (std::holds_alternative<std::int64_t>(val)) {
        oss << std::get<std::int64_t>(val);
    } else if (std::holds_alternative<double>(val)) {
        oss << std::get<double>(val);
    } else {
        oss << (std::get<bool>(val) ? "true" : "false");
    }
}

} // namespace

core::VoidResult InMemoryOrganisationalModelStore::save_model(
    const OrganisationalModel& model,
    ModelVersionNumber expected_version
) {
    if (!core::is_valid_key_part(model.organisation_id.value) ||
        !core::is_valid_key_part(model.model_id.value)) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument,
            "Model requires valid organisation_id and model_id"
        );
    }

    SaveHook hook_copy;
    {
        std::shared_lock rlock(mutex_);
        hook_copy = save_hook_;
    }
    if (hook_copy) {
        if (auto hook_res = hook_copy(model, expected_version); !hook_res) {
            return hook_res;
        }
    }

    std::unique_lock lock(mutex_);
    const auto it = latest_.find(model.organisation_id.value);
    if (expected_version == 0U) {
        if (it != latest_.end()) {
            return core::VoidResult::err(
                core::ErrorCode::AlreadyExists,
                "Organisational model already exists for '" + model.organisation_id.value + "'"
            );
        }
    } else {
        if (it == latest_.end()) {
            return core::VoidResult::err(
                core::ErrorCode::NotFound,
                "Cannot update missing organisational model for '" + model.organisation_id.value + "'"
            );
        }
        if (it->second.version != expected_version) {
            return core::VoidResult::err(
                core::ErrorCode::InvalidStateTransition,
                "Optimistic concurrency conflict: expected version " +
                    std::to_string(expected_version) + ", found " +
                    std::to_string(it->second.version)
            );
        }
    }

    latest_[model.organisation_id.value] = model;
    version_history_[model.organisation_id.value][model.version] = model;
    return core::VoidResult::ok(core::Unit{});
}

core::Result<OrganisationalModel> InMemoryOrganisationalModelStore::load_model(
    const core::OrganisationId& organisation_id
) const {
    if (!core::is_valid_key_part(organisation_id.value)) {
        return core::Result<OrganisationalModel>::err(
            core::ErrorCode::InvalidArgument,
            "Invalid organisation_id"
        );
    }
    std::shared_lock lock(mutex_);
    const auto it = latest_.find(organisation_id.value);
    if (it == latest_.end()) {
        return core::Result<OrganisationalModel>::err(
            core::ErrorCode::NotFound,
            "Organisational model not found for '" + organisation_id.value + "'"
        );
    }
    return core::Result<OrganisationalModel>::ok(it->second);
}

bool InMemoryOrganisationalModelStore::exists(const core::OrganisationId& organisation_id) const {
    std::shared_lock lock(mutex_);
    return latest_.contains(organisation_id.value);
}

std::vector<core::OrganisationId> InMemoryOrganisationalModelStore::list_organisations() const {
    std::shared_lock lock(mutex_);
    std::vector<core::OrganisationId> result;
    result.reserve(latest_.size());
    for (const auto& [id, unused_model] : latest_) {
        (void)unused_model;
        result.push_back(core::OrganisationId{id});
    }
    return result;
}

std::vector<ModelVersionNumber> InMemoryOrganisationalModelStore::list_versions(
    const core::OrganisationId& organisation_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<ModelVersionNumber> result;
    const auto it = version_history_.find(organisation_id.value);
    if (it == version_history_.end()) {
        return result;
    }
    result.reserve(it->second.size());
    for (const auto& [ver, unused_model] : it->second) {
        (void)unused_model;
        result.push_back(ver);
    }
    return result;
}

core::Result<OrganisationalModel> InMemoryOrganisationalModelStore::load_version(
    const core::OrganisationId& organisation_id,
    ModelVersionNumber version
) const {
    std::shared_lock lock(mutex_);
    const auto org_it = version_history_.find(organisation_id.value);
    if (org_it == version_history_.end()) {
        return core::Result<OrganisationalModel>::err(
            core::ErrorCode::NotFound,
            "No version history for organisation '" + organisation_id.value + "'"
        );
    }
    const auto ver_it = org_it->second.find(version);
    if (ver_it == org_it->second.end()) {
        return core::Result<OrganisationalModel>::err(
            core::ErrorCode::NotFound,
            "Version " + std::to_string(version) + " not found"
        );
    }
    return core::Result<OrganisationalModel>::ok(ver_it->second);
}

void InMemoryOrganisationalModelStore::set_save_hook(SaveHook hook) {
    std::unique_lock lock(mutex_);
    save_hook_ = std::move(hook);
}

std::string export_model_json(const OrganisationalModel& model) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"model_id\": \"" << json_escape(model.model_id.value) << "\",\n";
    oss << "  \"organisation_id\": \"" << json_escape(model.organisation_id.value) << "\",\n";
    oss << "  \"version\": " << model.version << ",\n";
    oss << "  \"approval_status\": \"" << to_string(model.approval_status) << "\",\n";
    oss << "  \"profile\": {\n";
    oss << "    \"display_name\": \"" << json_escape(model.profile.display_name) << "\",\n";
    oss << "    \"purpose\": \"" << json_escape(model.profile.purpose) << "\",\n";
    oss << "    \"attributes\": {";
    bool first = true;
    for (const auto& [k, v] : model.profile.attributes) {
        if (!first) {
            oss << ", ";
        }
        first = false;
        oss << "\"" << json_escape(k) << "\": ";
        write_attr_value(oss, v);
    }
    oss << "}\n  },\n";

    oss << "  \"counts\": {\n";
    oss << "    \"units\": " << model.units.size() << ",\n";
    oss << "    \"positions\": " << model.positions.size() << ",\n";
    oss << "    \"employee_assignments\": " << model.employee_assignments.size() << ",\n";
    oss << "    \"activities\": " << model.activities.size() << ",\n";
    oss << "    \"capabilities\": " << model.capabilities.size() << ",\n";
    oss << "    \"requirements\": " << model.requirements.size() << ",\n";
    oss << "    \"clarifications\": " << model.clarifications.size() << ",\n";
    oss << "    \"policies\": " << model.policies.size() << ",\n";
    oss << "    \"authority_bindings\": " << model.authority_bindings.size() << ",\n";
    oss << "    \"relationships\": " << model.relationships.size() << ",\n";
    oss << "    \"resources\": " << model.resources.size() << ",\n";
    oss << "    \"data_assets\": " << model.data_assets.size() << "\n";
    oss << "  },\n";

    oss << "  \"capabilities\": [\n";
    first = true;
    for (const auto& [unused_k, cap] : model.capabilities) {
        (void)unused_k;
        if (!first) {
            oss << ",\n";
        }
        first = false;
        oss << "    {\"key\": \"" << json_escape(cap.key)
            << "\", \"status\": \"" << to_string(cap.status)
            << "\", \"origin\": \"" << to_string(cap.origin)
            << "\", \"implementation_available\": "
            << (cap.implementation_available ? "true" : "false") << "}";
    }
    oss << "\n  ]\n";
    oss << "}\n";
    return oss.str();
}

} // namespace mindweave::org_model
