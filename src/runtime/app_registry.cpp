#include "mindweave/runtime/app_registry.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace mindweave::runtime {

namespace {

[[nodiscard]] bool contains_forbidden_code_pattern(std::string_view input) {
    std::string lower(input);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    static constexpr std::array<std::string_view, 9> kForbidden{
        "<script", "javascript:", "eval(", "system(", "popen(",
        "os.exec", "child_process", "require(", "powershell"
    };
    for (const auto pat : kForbidden) {
        if (lower.find(pat) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

AppRegistry::AppRegistry(core::UniversalCore& core)
    : core_(core) {}

core::VoidResult AppRegistry::validate_manifest(const DeclarativeAppManifest& manifest) {
    if (!core::is_valid_key_part(manifest.app_id) ||
        !core::is_valid_key_part(manifest.organisation_id.value) ||
        manifest.name.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument,
            "App manifest requires valid app_id, organisation_id, and name"
        );
    }
    if (contains_forbidden_code_pattern(manifest.name) ||
        contains_forbidden_code_pattern(manifest.description)) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied,
            "Declarative app rejected: forbidden executable/script pattern detected"
        );
    }
    if (manifest.screens.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Declarative app must define at least one screen"
        );
    }
    for (const auto& screen : manifest.screens) {
        if (!core::is_valid_key_part(screen.screen_id) || screen.title.empty()) {
            return core::VoidResult::err(
                core::ErrorCode::InvalidArgument, "Screen requires valid screen_id and title"
            );
        }
        if (screen.layout_kind != "form" && screen.layout_kind != "table" &&
            screen.layout_kind != "dashboard") {
            return core::VoidResult::err(
                core::ErrorCode::InvalidArgument,
                "Unsupported declarative layout_kind '" + screen.layout_kind + "'"
            );
        }
        if (contains_forbidden_code_pattern(screen.title)) {
            return core::VoidResult::err(
                core::ErrorCode::PermissionDenied,
                "Screen title contains forbidden executable/script pattern"
            );
        }
        for (const auto& field : screen.fields) {
            if (!core::is_valid_key_part(field.field_key) || field.label.empty()) {
                return core::VoidResult::err(
                    core::ErrorCode::InvalidArgument, "Field requires valid field_key and label"
                );
            }
            if (contains_forbidden_code_pattern(field.label)) {
                return core::VoidResult::err(
                    core::ErrorCode::PermissionDenied,
                    "Field label contains forbidden executable/script pattern"
                );
            }
            if (field.type == FieldType::Select && field.allowed_options.empty()) {
                return core::VoidResult::err(
                    core::ErrorCode::InvalidArgument,
                    "Select field '" + field.field_key + "' must specify allowed_options"
                );
            }
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult AppRegistry::plan_custom_applications(
    const org_model::OrganisationalModel& approved_model
) {
    if (approved_model.approval_status != org_model::ApprovalStatus::Approved) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Cannot plan custom applications from an unapproved model"
        );
    }

    std::lock_guard lock(mutex_);
    auto& org_apps = apps_[approved_model.organisation_id.value];
    for (const auto& [cid, cap] : approved_model.capabilities) {
        (void)cid;
        if (cap.status != org_model::CapabilityStatus::RequiredConfirmed ||
            !cap.implementation_available) {
            continue;
        }
        DeclarativeAppManifest manifest;
        manifest.app_id = "app-" + cap.id.value;
        manifest.organisation_id = approved_model.organisation_id;
        manifest.name = cap.name + " Workspace";
        manifest.description = "Generated declarative interface for capability " + cap.key;
        manifest.capability_key = cap.key;
        manifest.origin = org_model::InformationOrigin::SystemDerived;
        manifest.status = AppLifecycleStatus::ValidatedPendingApproval;

        AppScreenDefinition screen;
        screen.screen_id = "main";
        screen.title = cap.name + " Records";
        screen.layout_kind = "form";
        screen.required_permission = core::Permission::WorkspaceAccess;
        screen.fields.push_back(AppFieldDefinition{
            .field_key = "record_title",
            .label = "Title",
            .type = FieldType::Text,
            .required = true,
            .allowed_options = {},
        });
        screen.fields.push_back(AppFieldDefinition{
            .field_key = "status",
            .label = "Status",
            .type = FieldType::Select,
            .required = true,
            .allowed_options = {"open", "in_review", "closed"},
        });
        manifest.screens.push_back(std::move(screen));

        if (!validate_manifest(manifest)) {
            continue;
        }
        org_apps.insert_or_assign(manifest.app_id, std::move(manifest));
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult AppRegistry::register_app_proposal(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    DeclarativeAppManifest manifest
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, manifest.app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "RecordsWrite required to propose a custom application"
        );
    }
    if (manifest.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "App manifest tenant mismatch"
        );
    }
    if (auto vres = validate_manifest(manifest); !vres) {
        return vres;
    }
    manifest.status = AppLifecycleStatus::ValidatedPendingApproval;
    manifest.approved_by = std::nullopt;
    std::lock_guard lock(mutex_);
    apps_[organisation_id.value].insert_or_assign(manifest.app_id, std::move(manifest));
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult AppRegistry::approve_app(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& app_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "OrganisationConfigure required to approve custom application"
        );
    }
    const auto account = core_.identities().find_account(organisation_id, actor_account_id);
    if (!account.has_value() || account->actor_kind != core::ActorKind::Human) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only verified human actors may approve custom applications"
        );
    }
    std::lock_guard lock(mutex_);
    auto org_it = apps_.find(organisation_id.value);
    if (org_it == apps_.end()) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "No apps for organisation");
    }
    auto app_it = org_it->second.find(app_id);
    if (app_it == org_it->second.end()) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "App not found");
    }
    app_it->second.status = AppLifecycleStatus::Active;
    app_it->second.approved_by = actor_account_id;
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult AppRegistry::suspend_app(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& app_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "OrganisationConfigure required to suspend custom application"
        );
    }
    std::lock_guard lock(mutex_);
    auto org_it = apps_.find(organisation_id.value);
    if (org_it == apps_.end() || !org_it->second.contains(app_id)) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "App not found");
    }
    org_it->second.at(app_id).status = AppLifecycleStatus::Suspended;
    return core::VoidResult::ok(core::Unit{});
}

core::Result<AppRecord> AppRegistry::submit_record(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& app_id,
    const std::string& screen_id,
    std::string record_id,
    std::map<std::string, std::string> field_values
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<AppRecord>::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required"
        );
    }
    if (!core::is_valid_key_part(record_id)) {
        return core::Result<AppRecord>::err(core::ErrorCode::InvalidArgument, "Invalid record_id");
    }

    std::lock_guard lock(mutex_);
    const auto org_it = apps_.find(organisation_id.value);
    if (org_it == apps_.end() || !org_it->second.contains(app_id)) {
        return core::Result<AppRecord>::err(core::ErrorCode::NotFound, "App not found");
    }
    const auto& app = org_it->second.at(app_id);
    if (app.status != AppLifecycleStatus::Active) {
        return core::Result<AppRecord>::err(
            core::ErrorCode::InvalidStateTransition,
            "Custom app must be Active (human-approved) before accepting records"
        );
    }
    const AppScreenDefinition* screen_ptr = nullptr;
    for (const auto& s : app.screens) {
        if (s.screen_id == screen_id) {
            screen_ptr = &s;
            break;
        }
    }
    if (screen_ptr == nullptr) {
        return core::Result<AppRecord>::err(core::ErrorCode::NotFound, "Screen not found");
    }
    for (const auto& f : screen_ptr->fields) {
        const auto vit = field_values.find(f.field_key);
        const bool present = vit != field_values.end() && !vit->second.empty();
        if (f.required && !present) {
            return core::Result<AppRecord>::err(
                core::ErrorCode::InvalidArgument,
                "Required field missing: '" + f.field_key + "'"
            );
        }
        if (!present) continue;
        if (contains_forbidden_code_pattern(vit->second)) {
            return core::Result<AppRecord>::err(
                core::ErrorCode::PermissionDenied,
                "Record field rejected: forbidden script/command pattern"
            );
        }
        if (f.type == FieldType::Select) {
            if (std::find(f.allowed_options.begin(), f.allowed_options.end(), vit->second) ==
                f.allowed_options.end()) {
                return core::Result<AppRecord>::err(
                    core::ErrorCode::InvalidArgument,
                    "Invalid option for select field '" + f.field_key + "'"
                );
            }
        } else if (f.type == FieldType::Boolean) {
            if (vit->second != "true" && vit->second != "false") {
                return core::Result<AppRecord>::err(
                    core::ErrorCode::InvalidArgument,
                    "Boolean field '" + f.field_key + "' must be 'true' or 'false'"
                );
            }
        } else if (f.type == FieldType::Integer) {
            try {
                std::size_t idx = 0U;
                (void)std::stoll(vit->second, &idx);
                if (idx != vit->second.size()) {
                    throw std::invalid_argument("trailing chars");
                }
            } catch (...) {
                return core::Result<AppRecord>::err(
                    core::ErrorCode::InvalidArgument,
                    "Integer field '" + f.field_key + "' contains non-integer value"
                );
            }
        }
    }

    AppRecord rec;
    rec.record_id = std::move(record_id);
    rec.app_id = app_id;
    rec.organisation_id = organisation_id;
    rec.field_values = std::move(field_values);
    rec.created_by = actor_account_id;
    rec.created_at = core::now_utc();
    records_[organisation_id.value][app_id].push_back(rec);
    return core::Result<AppRecord>::ok(std::move(rec));
}

core::Result<std::vector<AppRecord>> AppRegistry::query_records(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& app_id
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsRead, app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::vector<AppRecord>>::err(
            core::access_decision_to_error_code(decision), "RecordsRead required"
        );
    }
    std::lock_guard lock(mutex_);
    const auto oit = records_.find(organisation_id.value);
    if (oit == records_.end() || !oit->second.contains(app_id)) {
        return core::Result<std::vector<AppRecord>>::ok({});
    }
    return core::Result<std::vector<AppRecord>>::ok(oit->second.at(app_id));
}

core::Result<DeclarativeAppManifest> AppRegistry::get_app(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& app_id
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkspaceAccess, app_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<DeclarativeAppManifest>::err(
            core::access_decision_to_error_code(decision), "WorkspaceAccess required"
        );
    }
    std::lock_guard lock(mutex_);
    const auto org_it = apps_.find(organisation_id.value);
    if (org_it == apps_.end()) {
        return core::Result<DeclarativeAppManifest>::err(core::ErrorCode::NotFound, "App not found");
    }
    const auto app_it = org_it->second.find(app_id);
    if (app_it == org_it->second.end()) {
        return core::Result<DeclarativeAppManifest>::err(core::ErrorCode::NotFound, "App not found");
    }
    return core::Result<DeclarativeAppManifest>::ok(app_it->second);
}

std::vector<DeclarativeAppManifest> AppRegistry::list_apps(
    const core::OrganisationId& organisation_id
) const {
    std::vector<DeclarativeAppManifest> out;
    std::lock_guard lock(mutex_);
    const auto it = apps_.find(organisation_id.value);
    if (it == apps_.end()) {
        return out;
    }
    for (const auto& [k, app] : it->second) {
        (void)k;
        out.push_back(app);
    }
    return out;
}

} // namespace mindweave::runtime
