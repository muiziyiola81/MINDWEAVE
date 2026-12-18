#include "mindweave/runtime/workflow_engine.hpp"

#include <unordered_map>
#include <utility>

namespace mindweave::runtime {

namespace {

enum class Visit { Unvisited, Visiting, Visited };

core::VoidResult validate_workflow(const WorkflowDefinition& def) {
    if (!core::is_valid_key_part(def.workflow_id) || def.name.empty() || def.steps.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Workflow requires valid ID, name, and steps"
        );
    }
    std::unordered_map<std::string, const WorkflowStepDefinition*> index;
    for (const auto& s : def.steps) {
        if (!core::is_valid_key_part(s.step_id) || s.name.empty()) {
            return core::VoidResult::err(
                core::ErrorCode::InvalidArgument, "Workflow step requires valid ID and name"
            );
        }
        if (index.contains(s.step_id)) {
            return core::VoidResult::err(
                core::ErrorCode::AlreadyExists, "Duplicate workflow step ID: " + s.step_id
            );
        }
        index.emplace(s.step_id, &s);
    }
    for (const auto& s : def.steps) {
        for (const auto& dep : s.depends_on) {
            if (!index.contains(dep)) {
                return core::VoidResult::err(
                    core::ErrorCode::DependencyNotReady,
                    "Step '" + s.step_id + "' depends on unknown step '" + dep + "'"
                );
            }
        }
    }
    std::unordered_map<std::string, Visit> visit;
    auto dfs = [&](const auto& self, const std::string& sid) -> bool {
        const auto st = visit[sid];
        if (st == Visit::Visiting) return false;
        if (st == Visit::Visited) return true;
        visit[sid] = Visit::Visiting;
        for (const auto& dep : index.at(sid)->depends_on) {
            if (!self(self, dep)) return false;
        }
        visit[sid] = Visit::Visited;
        return true;
    };
    for (const auto& s : def.steps) {
        if (!dfs(dfs, s.step_id)) {
            return core::VoidResult::err(
                core::ErrorCode::CyclicDependency, "Workflow contains a cyclic dependency"
            );
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

bool dependencies_met(const WorkflowStepDefinition& step, const WorkflowRun& run) {
    for (const auto& dep : step.depends_on) {
        const auto it = run.step_states.find(dep);
        if (it == run.step_states.end() || !it->second.completed) {
            return false;
        }
    }
    return true;
}

} // namespace

WorkflowEngine::WorkflowEngine(core::UniversalCore& core)
    : core_(core) {}

core::VoidResult WorkflowEngine::sync_activities_and_policies(
    const org_model::OrganisationalModel& approved_model
) {
    if (approved_model.approval_status != org_model::ApprovalStatus::Approved) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Workflow sync requires an Approved organisational model"
        );
    }
    std::lock_guard lock(mutex_);
    auto& org_wf = workflows_[approved_model.organisation_id.value];
    for (const auto& [aid, act] : approved_model.activities) {
        (void)aid;
        WorkflowDefinition wf;
        wf.workflow_id = "wf-" + act.id.value;
        wf.organisation_id = approved_model.organisation_id;
        wf.name = act.name + " Workflow";
        wf.steps.push_back(WorkflowStepDefinition{
            .step_id = "intake",
            .name = "Validate Intake",
            .kind = WorkflowStepKind::PolicyCheck,
            .depends_on = {},
            .required_permission = core::Permission::WorkflowExecute,
            .max_retries = 1,
            .condition_key = {},
            .condition_value = {},
            .assigned_account_id = std::nullopt,
            .deadline_epoch_sec = 0,
        });
        wf.steps.push_back(WorkflowStepDefinition{
            .step_id = "review",
            .name = "Authorised Review",
            .kind = WorkflowStepKind::HumanApproval,
            .depends_on = {"intake"},
            .required_permission = core::Permission::WorkflowExecute,
            .max_retries = 1,
            .condition_key = {},
            .condition_value = {},
            .assigned_account_id = std::nullopt,
            .deadline_epoch_sec = 0,
        });
        wf.steps.push_back(WorkflowStepDefinition{
            .step_id = "complete",
            .name = "Finalize & Notify",
            .kind = WorkflowStepKind::Notification,
            .depends_on = {"review"},
            .required_permission = core::Permission::WorkflowExecute,
            .max_retries = 1,
            .condition_key = {},
            .condition_value = {},
            .assigned_account_id = std::nullopt,
            .deadline_epoch_sec = 0,
        });
        if (validate_workflow(wf)) {
            org_wf.insert_or_assign(wf.workflow_id, std::move(wf));
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult WorkflowEngine::register_workflow(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    WorkflowDefinition definition
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, definition.workflow_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "OrganisationConfigure required to register workflow"
        );
    }
    if (definition.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Workflow tenant mismatch"
        );
    }
    if (auto vres = validate_workflow(definition); !vres) {
        return vres;
    }
    std::lock_guard lock(mutex_);
    workflows_[organisation_id.value].insert_or_assign(definition.workflow_id, std::move(definition));
    return core::VoidResult::ok(core::Unit{});
}

core::Result<WorkflowRun> WorkflowEngine::start_workflow(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& workflow_id,
    std::string run_id,
    std::map<std::string, std::string> context
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkflowExecute, workflow_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<WorkflowRun>::err(
            core::access_decision_to_error_code(decision),
            "WorkflowExecute required to start workflow"
        );
    }
    if (!core::is_valid_key_part(run_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::InvalidArgument, "Invalid run_id");
    }
    std::lock_guard lock(mutex_);
    const auto org_it = workflows_.find(organisation_id.value);
    if (org_it == workflows_.end() || !org_it->second.contains(workflow_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::NotFound, "Workflow not found");
    }
    const auto& def = org_it->second.at(workflow_id);
    auto& org_runs = runs_[organisation_id.value];
    if (org_runs.contains(run_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::AlreadyExists, "run_id already exists");
    }

    WorkflowRun run;
    run.run_id = std::move(run_id);
    run.workflow_id = workflow_id;
    run.organisation_id = organisation_id;
    run.initiated_by = actor_account_id;
    run.status = WorkflowRunStatus::Running;
    run.context = std::move(context);
    run.started_at = core::now_utc();
    for (const auto& s : def.steps) {
        run.step_states.emplace(s.step_id, WorkflowStepState{
            .step_id = s.step_id,
            .completed = false,
            .skipped = false,
            .approved = false,
            .attempts = 0,
            .completed_by = std::nullopt,
            .last_error = {},
        });
    }
    org_runs.emplace(run.run_id, run);
    return core::Result<WorkflowRun>::ok(run);
}

bool WorkflowEngine::has_overdue_steps(
    const core::OrganisationId& organisation_id,
    const std::string& run_id,
    std::uint64_t now_epoch_sec
) const {
    std::lock_guard lock(mutex_);
    const auto org_r = runs_.find(organisation_id.value);
    if (org_r == runs_.end() || !org_r->second.contains(run_id)) return false;
    const auto& run = org_r->second.at(run_id);
    const auto& def = workflows_.at(organisation_id.value).at(run.workflow_id);
    for (const auto& step : def.steps) {
        if (step.deadline_epoch_sec == 0U) continue;
        const auto& st = run.step_states.at(step.step_id);
        if (!st.completed && now_epoch_sec > step.deadline_epoch_sec) {
            return true;
        }
    }
    return false;
}

core::Result<WorkflowRun> WorkflowEngine::advance_run(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& run_id,
    const std::function<core::VoidResult(const std::string& step_id)>& task_executor
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkflowExecute, run_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<WorkflowRun>::err(
            core::access_decision_to_error_code(decision), "WorkflowExecute required"
        );
    }

    std::lock_guard lock(mutex_);
    auto org_r = runs_.find(organisation_id.value);
    if (org_r == runs_.end() || !org_r->second.contains(run_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::NotFound, "Workflow run not found");
    }
    auto& run = org_r->second.at(run_id);
    if (run.status != WorkflowRunStatus::Running && run.status != WorkflowRunStatus::Pending) {
        return core::Result<WorkflowRun>::ok(run);
    }
    const auto& def = workflows_.at(organisation_id.value).at(run.workflow_id);

    bool waiting_human = false;
    bool progress = true;
    while (progress) {
        progress = false;
        waiting_human = false;
        for (const auto& step : def.steps) {
            auto& st = run.step_states.at(step.step_id);
            if (st.completed) continue;
            if (!dependencies_met(step, run)) continue;

            // Evaluate conditional branch before executing or pausing on human gate.
            if (!step.condition_key.empty()) {
                const auto cit = run.context.find(step.condition_key);
                const bool matched = (cit != run.context.end() && cit->second == step.condition_value);
                if (!matched) {
                    st.completed = true;
                    st.skipped = true;
                    progress = true;
                    continue;
                }
            }

            if (step.kind == WorkflowStepKind::HumanApproval) {
                waiting_human = true;
                continue;
            }
            ++st.attempts;
            if (task_executor) {
                if (auto eres = task_executor(step.step_id); !eres) {
                    st.last_error = eres.error().message;
                    run.status = WorkflowRunStatus::Failed;
                    run.status_detail = "Step '" + step.step_id + "' failed: " + eres.error().message;
                    return core::Result<WorkflowRun>::ok(run);
                }
            }
            st.completed = true;
            st.completed_by = actor_account_id;
            st.last_error.clear();
            progress = true;
        }
    }

    bool all_done = true;
    for (const auto& [k, st] : run.step_states) {
        (void)k;
        if (!st.completed) {
            all_done = false;
            break;
        }
    }

    if (all_done) {
        run.status = WorkflowRunStatus::Completed;
        run.completed_at = core::now_utc();
        run.status_detail = "All workflow steps completed";
    } else if (waiting_human) {
        run.status = WorkflowRunStatus::WaitingHumanApproval;
        run.status_detail = "Paused waiting for human approval";
    }
    return core::Result<WorkflowRun>::ok(run);
}

core::Result<WorkflowRun> WorkflowEngine::approve_step(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& run_id,
    const std::string& step_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkflowExecute, run_id + ":" + step_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<WorkflowRun>::err(
            core::access_decision_to_error_code(decision), "WorkflowExecute required"
        );
    }
    const auto account = core_.identities().find_account(organisation_id, actor_account_id);
    if (!account.has_value() || account->actor_kind != core::ActorKind::Human) {
        return core::Result<WorkflowRun>::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only verified human actors may complete HumanApproval workflow steps"
        );
    }

    std::lock_guard lock(mutex_);
    auto org_r = runs_.find(organisation_id.value);
    if (org_r == runs_.end() || !org_r->second.contains(run_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::NotFound, "Workflow run not found");
    }
    auto& run = org_r->second.at(run_id);
    auto st_it = run.step_states.find(step_id);
    if (st_it == run.step_states.end()) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::NotFound, "Step not found");
    }
    const auto& def = workflows_.at(organisation_id.value).at(run.workflow_id);
    for (const auto& s : def.steps) {
        if (s.step_id == step_id && !dependencies_met(s, run)) {
            return core::Result<WorkflowRun>::err(
                core::ErrorCode::DependencyNotReady, "Step dependencies are not yet completed"
            );
        }
    }
    st_it->second.approved = true;
    st_it->second.completed = true;
    st_it->second.completed_by = actor_account_id;
    run.status = WorkflowRunStatus::Running;
    run.status_detail = "Human approval granted for '" + step_id + "'";
    return core::Result<WorkflowRun>::ok(run);
}

core::Result<WorkflowRun> WorkflowEngine::retry_failed_run(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& run_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::WorkflowExecute, run_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<WorkflowRun>::err(
            core::access_decision_to_error_code(decision), "WorkflowExecute required"
        );
    }
    std::lock_guard lock(mutex_);
    auto org_r = runs_.find(organisation_id.value);
    if (org_r == runs_.end() || !org_r->second.contains(run_id)) {
        return core::Result<WorkflowRun>::err(core::ErrorCode::NotFound, "Workflow run not found");
    }
    auto& run = org_r->second.at(run_id);
    if (run.status != WorkflowRunStatus::Failed) {
        return core::Result<WorkflowRun>::err(
            core::ErrorCode::InvalidStateTransition, "Only failed runs may be retried"
        );
    }
    run.status = WorkflowRunStatus::Running;
    run.status_detail = "Recovered for retry";
    return core::Result<WorkflowRun>::ok(run);
}

std::vector<WorkflowDefinition> WorkflowEngine::list_workflows(
    const core::OrganisationId& organisation_id
) const {
    std::vector<WorkflowDefinition> out;
    std::lock_guard lock(mutex_);
    const auto it = workflows_.find(organisation_id.value);
    if (it == workflows_.end()) return out;
    for (const auto& [k, wf] : it->second) {
        (void)k;
        out.push_back(wf);
    }
    return out;
}

std::vector<WorkflowRun> WorkflowEngine::list_runs(
    const core::OrganisationId& organisation_id
) const {
    std::vector<WorkflowRun> out;
    std::lock_guard lock(mutex_);
    const auto it = runs_.find(organisation_id.value);
    if (it == runs_.end()) return out;
    for (const auto& [k, r] : it->second) {
        (void)k;
        out.push_back(r);
    }
    return out;
}

} // namespace mindweave::runtime
