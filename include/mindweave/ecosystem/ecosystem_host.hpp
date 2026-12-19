#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/ecosystem/enterprise_ops.hpp"
#include "mindweave/network/secure_transport.hpp"
#include "mindweave/operations/analytics_engine.hpp"
#include "mindweave/operations/communication_service.hpp"
#include "mindweave/operations/coordination_service.hpp"
#include "mindweave/operations/document_store.hpp"
#include "mindweave/org_model/model_service.hpp"
#include "mindweave/persistence/file_model_store.hpp"
#include "mindweave/runtime/app_registry.hpp"
#include "mindweave/runtime/environment_generator.hpp"
#include "mindweave/runtime/workflow_engine.hpp"
#include "mindweave/sentinel/security_primitives.hpp"
#include "mindweave/sentinel/sentinel_service.hpp"
#include "mindweave/treasury/treasury_engine.hpp"
#include "mindweave/understanding/discovery_engine.hpp"
#include "mindweave/understanding/understanding_engine.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace mindweave::ecosystem {

struct EcosystemHealthReport {
    bool initialized{false};
    bool service_graph_valid{false};
    bool essential_core_operational{false};
    bool audit_chain_valid{false};
    std::string service_bus_health;
    std::string cipher_suite;
    std::size_t registered_services{0};
    std::size_t running_services{0};
    std::size_t model_approved_sync_count{0};
    std::string last_sync_error;
};

// Unified MINDWEAVE Ecosystem Host integrating all core, modelling, understanding,
// runtime, treasury, sentinel, persistence, and operations subsystems under one
// ServiceCoordinator + ServiceBus lifecycle.
class EcosystemHost {
public:
    explicit EcosystemHost(std::filesystem::path data_directory);
    ~EcosystemHost();

    EcosystemHost(const EcosystemHost&) = delete;
    EcosystemHost& operator=(const EcosystemHost&) = delete;

    // Initializes and starts all registered services and wires reactive ServiceBus subscriptions.
    core::VoidResult initialize();

    // Cleanly flushes pending events and stops services in reverse dependency order.
    void shutdown();

    // Explicitly synchronizes an Approved organisational model across all downstream engines.
    // Also invoked automatically when "org_model.approved" fires on ServiceBus.
    core::VoidResult synchronize_approved_model(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    );

    [[nodiscard]] EcosystemHealthReport health_report();

    // Integrated subsystem accessors
    [[nodiscard]] core::UniversalCore& core() noexcept { return core_; }
    [[nodiscard]] persistence::FileOrganisationalModelStore& model_store() noexcept { return model_store_; }
    [[nodiscard]] org_model::OrganisationalModelService& org_models() noexcept { return org_models_; }
    [[nodiscard]] understanding::OrganisationUnderstandingEngine& understanding() noexcept { return understanding_; }
    [[nodiscard]] understanding::AdaptiveDiscoveryEngine& discovery() noexcept { return discovery_; }
    [[nodiscard]] runtime::EnvironmentGenerator& environments() noexcept { return environments_; }
    [[nodiscard]] runtime::AppRegistry& apps() noexcept { return apps_; }
    [[nodiscard]] runtime::WorkflowEngine& workflows() noexcept { return workflows_; }
    [[nodiscard]] sentinel::KeyManager& key_manager() noexcept { return key_manager_; }
    [[nodiscard]] sentinel::SentinelService& sentinel() noexcept { return sentinel_; }
    [[nodiscard]] treasury::TreasuryEngine& treasury() noexcept { return treasury_; }
    [[nodiscard]] operations::CoordinationService& coordination() noexcept { return coordination_; }
    [[nodiscard]] operations::CommunicationService& comms() noexcept { return comms_; }
    [[nodiscard]] operations::DocumentStore& documents() noexcept { return documents_; }
    [[nodiscard]] network::AuthenticatedBranchRouter& branch_router() noexcept { return branch_router_; }
    [[nodiscard]] EnterpriseManager& enterprise() noexcept { return enterprise_; }

    [[nodiscard]] core::Result<operations::ExecutiveReport> executive_report(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    );

private:
    core::UniversalCore core_;
    persistence::FileOrganisationalModelStore model_store_;
    org_model::OrganisationalModelService org_models_;
    understanding::OrganisationUnderstandingEngine understanding_;
    understanding::AdaptiveDiscoveryEngine discovery_;
    runtime::EnvironmentGenerator environments_;
    runtime::AppRegistry apps_;
    runtime::WorkflowEngine workflows_;
    sentinel::KeyManager key_manager_;
    sentinel::SentinelService sentinel_;
    treasury::TreasuryEngine treasury_;
    operations::CoordinationService coordination_;
    operations::CommunicationService comms_;
    operations::DocumentStore documents_;
    network::AuthenticatedBranchRouter branch_router_;
    EnterpriseManager enterprise_;

    bool initialized_{false};
    std::uint64_t approved_sub_id_{0};
    std::size_t approved_sync_count_{0};
    std::string last_sync_error_;
};

} // namespace mindweave::ecosystem
