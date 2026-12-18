#pragma once

#include "mindweave/core/types.hpp"
#include "mindweave/operations/communication_service.hpp"
#include "mindweave/operations/coordination_service.hpp"
#include "mindweave/operations/document_store.hpp"
#include "mindweave/org_model/entities.hpp"
#include "mindweave/runtime/environment_generator.hpp"
#include "mindweave/runtime/workflow_engine.hpp"
#include "mindweave/sentinel/sentinel_service.hpp"
#include "mindweave/treasury/treasury_engine.hpp"

#include <cstdint>
#include <string>

namespace mindweave::operations {

struct ExecutiveReport {
    core::OrganisationId organisation_id;
    org_model::ModelVersionNumber model_version{0};
    std::size_t unit_count{0};
    std::size_t enabled_modules{0};
    std::size_t excluded_modules{0};
    std::size_t workflow_runs_total{0};
    std::size_t workflow_runs_completed{0};
    std::size_t workflow_runs_waiting_human{0};
    std::size_t active_documents{0};
    std::size_t communication_messages{0};
    std::size_t branch_conflicts{0};
    std::size_t treasury_approved_payments{0};
    bool treasury_ledger_valid{false};
    bool audit_chain_valid{false};
    std::size_t sentinel_open_alerts{0};
};

// Business Intelligence & Analytics Engine (Phase 21).
// Aggregates real operational metrics across all integrated MINDWEAVE subsystems.
[[nodiscard]] ExecutiveReport build_executive_report(
    const org_model::OrganisationalModel& model,
    const runtime::EnvironmentGenerator& env_gen,
    const runtime::WorkflowEngine& workflows,
    const DocumentStore& documents,
    const CommunicationService& comms,
    const CoordinationService& coordination,
    const treasury::TreasuryEngine& treasury,
    const sentinel::SentinelService& sentinel,
    const core::AuditLog& audit_log
);

[[nodiscard]] std::string format_executive_report_json(const ExecutiveReport& report);

} // namespace mindweave::operations
