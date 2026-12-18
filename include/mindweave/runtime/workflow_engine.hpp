#pragma once

#include "mindweave/core/permissions.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/integration.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mindweave::runtime {

enum class WorkflowStepKind {
    AutomatedTask,
    HumanApproval,
    PolicyCheck,
    Notification
};

struct WorkflowStepDefinition {
    std::string step_id;
    std::string name;
    WorkflowStepKind kind{WorkflowStepKind::AutomatedTask};
    std::vector<std::string> depends_on;
    core::Permission required_permission{core::Permission::WorkflowExecute};
    std::uint32_t max_retries{1};
    // Optional conditional execution: when condition_key is non-empty, step runs only if
    // WorkflowRun::context[condition_key] == condition_value; otherwise it is marked skipped.
    std::string condition_key;
    std::string condition_value;
    std::optional<core::AccountId> assigned_account_id;
    std::uint64_t deadline_epoch_sec{0};
};

struct WorkflowDefinition {
    std::string workflow_id;
    core::OrganisationId organisation_id;
    std::string name;
    bool active{true};
    std::vector<WorkflowStepDefinition> steps;
};

enum class WorkflowRunStatus {
    Pending,
    Running,
    WaitingHumanApproval,
    Completed,
    Failed,
    Cancelled
};

struct WorkflowStepState {
    std::string step_id;
    bool completed{false};
    bool skipped{false};
    bool approved{false};
    std::uint32_t attempts{0};
    std::optional<core::AccountId> completed_by;
    std::string last_error;
};

struct WorkflowRun {
    std::string run_id;
    std::string workflow_id;
    core::OrganisationId organisation_id;
    core::AccountId initiated_by;
    WorkflowRunStatus status{WorkflowRunStatus::Pending};
    std::map<std::string, std::string> context;
    std::map<std::string, WorkflowStepState> step_states;
    core::Timestamp started_at{};
    std::optional<core::Timestamp> completed_at;
    std::string status_detail;
};

// Workflow Execution & Automation Engine (Phase 9).
// Enforces DAG acyclicity, human-only approval gates, retries, recovery, and tenant isolation.
class WorkflowEngine final : public org_model::IWorkflowExecutionConsumer {
public:
    explicit WorkflowEngine(core::UniversalCore& core);

    WorkflowEngine(const WorkflowEngine&) = delete;
    WorkflowEngine& operator=(const WorkflowEngine&) = delete;

    // IWorkflowExecutionConsumer: generates baseline workflow definitions from approved activities.
    core::VoidResult sync_activities_and_policies(
        const org_model::OrganisationalModel& approved_model
    ) override;

    core::VoidResult register_workflow(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        WorkflowDefinition definition
    );

    core::Result<WorkflowRun> start_workflow(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& workflow_id,
        std::string run_id,
        std::map<std::string, std::string> context = {}
    );

    [[nodiscard]] bool has_overdue_steps(
        const core::OrganisationId& organisation_id,
        const std::string& run_id,
        std::uint64_t now_epoch_sec
    ) const;

    // Advances executable AutomatedTask / PolicyCheck / Notification steps until completion
    // or a HumanApproval gate is reached.
    core::Result<WorkflowRun> advance_run(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& run_id,
        const std::function<core::VoidResult(const std::string& step_id)>& task_executor = {}
    );

    // Human-only approval for a HumanApproval step.
    core::Result<WorkflowRun> approve_step(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& run_id,
        const std::string& step_id
    );

    // Recovers a Failed run back to Running so transient errors can be retried safely.
    core::Result<WorkflowRun> retry_failed_run(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& run_id
    );

    [[nodiscard]] std::vector<WorkflowDefinition> list_workflows(
        const core::OrganisationId& organisation_id
    ) const;

    [[nodiscard]] std::vector<WorkflowRun> list_runs(
        const core::OrganisationId& organisation_id
    ) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::map<std::string, std::map<std::string, WorkflowDefinition>> workflows_;
    std::map<std::string, std::map<std::string, WorkflowRun>> runs_;
};

} // namespace mindweave::runtime
