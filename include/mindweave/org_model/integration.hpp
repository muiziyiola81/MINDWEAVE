#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/entities.hpp"
#include "mindweave/org_model/validation.hpp"

#include <string>
#include <vector>

namespace mindweave::org_model {

// Integration contracts for downstream MINDWEAVE subsystems.
// These define clean architectural boundaries; full subsystem implementations belong
// to later roadmap phases and are intentionally NOT claimed as implemented here.

struct CapabilityReadinessSummary {
    std::vector<CapabilityId> required_confirmed;
    std::vector<CapabilityId> required_unconfirmed;
    std::vector<CapabilityId> explicitly_excluded;
    std::vector<CapabilityId> supported_not_implemented;
    std::vector<CapabilityId> optional_capabilities;
    std::vector<CapabilityId> undetermined;
    std::vector<ClarificationId> open_clarifications;
};

[[nodiscard]] CapabilityReadinessSummary summarize_capability_readiness(
    const OrganisationalModel& model
);

struct ModelProposal {
    core::OrganisationId organisation_id;
    core::AccountId proposing_actor_id;
    std::vector<CapabilityEntry> suggested_capabilities;
    std::vector<RequirementEntry> suggested_requirements;
    std::vector<ClarificationRequest> clarification_requests;
    std::string rationale;
};

// 1. Organisation Understanding Engine contract (outputs proposals, never auto-approves).
class IOrganisationUnderstandingConsumer {
public:
    virtual ~IOrganisationUnderstandingConsumer() = default;
    virtual core::VoidResult apply_proposal(const ModelProposal& proposal) = 0;
};

// 2. Dynamic Environment Generation contract.
class IEnvironmentGenerationConsumer {
public:
    virtual ~IEnvironmentGenerationConsumer() = default;
    virtual core::VoidResult plan_environment(
        const OrganisationalModel& approved_model,
        const CapabilityReadinessSummary& readiness
    ) = 0;
};

// 3. Custom Application Generation contract.
class IApplicationGenerationConsumer {
public:
    virtual ~IApplicationGenerationConsumer() = default;
    virtual core::VoidResult plan_custom_applications(
        const OrganisationalModel& approved_model
    ) = 0;
};

// 4. Workflow Execution contract.
class IWorkflowExecutionConsumer {
public:
    virtual ~IWorkflowExecutionConsumer() = default;
    virtual core::VoidResult sync_activities_and_policies(
        const OrganisationalModel& approved_model
    ) = 0;
};

// 5. Employee Management contract.
class IEmployeeManagementBridge {
public:
    virtual ~IEmployeeManagementBridge() = default;
    virtual core::VoidResult sync_positions_and_assignments(
        const OrganisationalModel& approved_model
    ) = 0;
};

// 6. Financial Management & MINDWEAVE Treasury contract.
class ITreasuryModelConsumer {
public:
    virtual ~ITreasuryModelConsumer() = default;
    virtual core::VoidResult configure_financial_model(
        const core::OrganisationId& organisation_id,
        const FinancialOperatingModel& financial_model
    ) = 0;
};

// 7. Security, Governance & MINDWEAVE Sentinel contract.
class ISentinelGovernanceConsumer {
public:
    virtual ~ISentinelGovernanceConsumer() = default;
    virtual core::VoidResult apply_governance_policies(
        const OrganisationalModel& approved_model,
        const ValidationReport& validation
    ) = 0;
};

// 8. Multi-Device & Multi-Branch Coordination contract.
class IMultiBranchCoordinationConsumer {
public:
    virtual ~IMultiBranchCoordinationConsumer() = default;
    virtual core::VoidResult sync_branch_topology(
        const core::OrganisationId& organisation_id,
        const std::vector<OrganisationalUnit>& units
    ) = 0;
};

} // namespace mindweave::org_model
