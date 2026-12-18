#include "mindweave/ecosystem/ecosystem_host.hpp"

#include <utility>
#include <vector>

namespace mindweave::ecosystem {

namespace {

const std::vector<core::ServiceDescriptor>& ecosystem_service_descriptors() {
    static const std::vector<core::ServiceDescriptor> kDescriptors{
        {core::ServiceId{"svc.org_model"}, "Universal Organisational Model", true,
         core::AiDependency::None, {core::ServiceId{"core.identity"}, core::ServiceId{"core.access"}}},
        {core::ServiceId{"svc.sentinel"}, "MINDWEAVE Sentinel Security", true,
         core::AiDependency::None, {core::ServiceId{"core.audit"}, core::ServiceId{"svc.org_model"}}},
        {core::ServiceId{"svc.env_gen"}, "Dynamic Environment Generator", true,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}}},
        {core::ServiceId{"svc.app_registry"}, "Declarative Application Registry", true,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}, core::ServiceId{"svc.env_gen"}}},
        {core::ServiceId{"svc.workflows"}, "Workflow Execution Engine", true,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}}},
        {core::ServiceId{"svc.treasury"}, "MINDWEAVE Treasury Engine", true,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}, core::ServiceId{"svc.sentinel"}}},
        {core::ServiceId{"svc.coordination"}, "Multi-Branch Coordination", true,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}}},
        {core::ServiceId{"svc.comms"}, "Internal Communication Service", true,
         core::AiDependency::None, {core::ServiceId{"core.service_bus"}}},
        {core::ServiceId{"svc.documents"}, "Document & Records Store", true,
         core::AiDependency::None, {core::ServiceId{"core.access"}, core::ServiceId{"svc.sentinel"}}},
        {core::ServiceId{"svc.analytics"}, "Business Intelligence Analytics", false,
         core::AiDependency::None, {core::ServiceId{"svc.org_model"}}},
        {core::ServiceId{"svc.understanding"}, "Organisation Understanding Engine", false,
         core::AiDependency::Optional, {core::ServiceId{"svc.org_model"}}},
    };
    return kDescriptors;
}

} // namespace

EcosystemHost::EcosystemHost(std::filesystem::path data_directory)
    : model_store_(data_directory)
    , org_models_(core_, model_store_)
    , apps_(core_)
    , workflows_(core_)
    , sentinel_(core_)
    , treasury_(core_, sentinel_)
    , coordination_(core_)
    , comms_(core_)
    , documents_(core_)
    , branch_router_(core_, key_manager_)
    , enterprise_(core_, sentinel_, key_manager_, std::move(data_directory) / "backups") {}

EcosystemHost::~EcosystemHost() {
    shutdown();
}

core::VoidResult EcosystemHost::initialize() {
    if (initialized_) {
        return core::VoidResult::ok(core::Unit{});
    }

    for (const auto& desc : ecosystem_service_descriptors()) {
        if (auto res = core_.register_service(desc); !res) {
            return res;
        }
    }
    if (auto graph = core_.services().validate_graph(); !graph) {
        return graph;
    }
    for (const auto& desc : ecosystem_service_descriptors()) {
        if (auto res = core_.start_service(desc.id); !res) {
            return res;
        }
    }

    // Reactive orchestration: approving an organisational model automatically propagates
    // to environment generation, declarative apps, workflows, treasury, sentinel, and branches.
    auto sub = core_.subscribe_service_event(
        core::ServiceId{"svc.env_gen"},
        "org_model.approved",
        [this](const core::ServiceMessage& msg) -> core::VoidResult {
            if (!msg.actor_account_id.has_value()) {
                return core::VoidResult::err(
                    core::ErrorCode::InvalidArgument,
                    "org_model.approved event missing approving actor_account_id"
                );
            }
            return synchronize_approved_model(msg.organisation_id, *msg.actor_account_id);
        }
    );
    if (!sub) {
        return core::VoidResult::err(sub.error());
    }
    approved_sub_id_ = sub.value();

    // Generate active local signing key if none exists yet.
    if (!key_manager_.active_key()) {
        if (auto kres = key_manager_.generate_active_key("mw-host-k1"); !kres) {
            return core::VoidResult::err(kres.error());
        }
    }

    initialized_ = true;
    return core::VoidResult::ok(core::Unit{});
}

void EcosystemHost::shutdown() {
    if (!initialized_) {
        return;
    }
    (void)core_.flush_service_events();
    if (approved_sub_id_ != 0U) {
        core_.unsubscribe_service_event(approved_sub_id_);
        approved_sub_id_ = 0U;
    }
    const auto& descs = ecosystem_service_descriptors();
    for (auto it = descs.rbegin(); it != descs.rend(); ++it) {
        (void)core_.stop_service(it->id);
    }
    initialized_ = false;
}

core::VoidResult EcosystemHost::synchronize_approved_model(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) {
    auto model_res = org_models_.get_model(organisation_id, actor_account_id);
    if (!model_res) {
        last_sync_error_ = model_res.error().message;
        return core::VoidResult::err(model_res.error());
    }
    const auto& model = model_res.value();
    if (model.approval_status != org_model::ApprovalStatus::Approved) {
        last_sync_error_ = "Model is not Approved";
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Cannot synchronize non-approved organisational model"
        );
    }

    const auto readiness = org_model::summarize_capability_readiness(model);
    const auto validation = org_model::validate_organisational_model(model);

    if (auto res = environments_.plan_environment(model, readiness); !res) {
        last_sync_error_ = res.error().message;
        return res;
    }
    if (auto res = apps_.plan_custom_applications(model); !res) {
        last_sync_error_ = res.error().message;
        return res;
    }
    if (auto res = workflows_.sync_activities_and_policies(model); !res) {
        last_sync_error_ = res.error().message;
        return res;
    }
    if (auto res = sentinel_.apply_governance_policies(model, validation); !res) {
        last_sync_error_ = res.error().message;
        return res;
    }
    if (model.financial_model.has_value()) {
        if (auto res = treasury_.configure_financial_model(organisation_id, *model.financial_model);
            !res) {
            last_sync_error_ = res.error().message;
            return res;
        }
    }
    std::vector<org_model::OrganisationalUnit> units;
    units.reserve(model.units.size());
    for (const auto& [k, u] : model.units) {
        (void)k;
        units.push_back(u);
    }
    if (auto res = coordination_.sync_branch_topology(organisation_id, units); !res) {
        last_sync_error_ = res.error().message;
        return res;
    }

    ++approved_sync_count_;
    last_sync_error_.clear();
    return core::VoidResult::ok(core::Unit{});
}

EcosystemHealthReport EcosystemHost::health_report() {
    EcosystemHealthReport report;
    report.initialized = initialized_;
    report.service_graph_valid = core_.services().validate_graph().has_value();
    report.essential_core_operational = core_.services().is_essential_core_operational();
    report.audit_chain_valid = core_.audit_log().verify_integrity_chain();
    report.cipher_suite = std::string{sentinel::active_cipher_suite_label()};

    const auto services = core_.services().list_services();
    report.registered_services = services.size();
    for (const auto& s : services) {
        if (s.state == core::ServiceState::Running) {
            ++report.running_services;
        }
    }

    const auto health = core_.send_service_request(core::ServiceMessage{
        .id = {},
        .correlation_id = {},
        .source_service = core::ServiceId{"core.configuration"},
        .target_service = core::ServiceId{"core.service_bus"},
        .organisation_id = core::OrganisationId{"system"},
        .actor_account_id = std::nullopt,
        .topic = "core.health",
        .payload = "",
        .timestamp = {},
    });
    report.service_bus_health = health.has_value() ? health.value().payload : health.error().message;
    report.model_approved_sync_count = approved_sync_count_;
    report.last_sync_error = last_sync_error_;
    return report;
}

core::Result<operations::ExecutiveReport> EcosystemHost::executive_report(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) {
    auto model = org_models_.get_model(organisation_id, actor_account_id);
    if (!model) {
        return core::Result<operations::ExecutiveReport>::err(model.error());
    }
    return core::Result<operations::ExecutiveReport>::ok(operations::build_executive_report(
        model.value(), environments_, workflows_, documents_, comms_, coordination_,
        treasury_, sentinel_, core_.audit_log()
    ));
}

} // namespace mindweave::ecosystem
