#include "mindweave/operations/analytics_engine.hpp"

#include <sstream>

namespace mindweave::operations {

ExecutiveReport build_executive_report(
    const org_model::OrganisationalModel& model,
    const runtime::EnvironmentGenerator& env_gen,
    const runtime::WorkflowEngine& workflows,
    const DocumentStore& documents,
    const CommunicationService& comms,
    const CoordinationService& coordination,
    const treasury::TreasuryEngine& treasury,
    const sentinel::SentinelService& sentinel,
    const core::AuditLog& audit_log
) {
    ExecutiveReport r;
    const auto& org_id = model.organisation_id;
    r.organisation_id = org_id;
    r.model_version = model.version;
    r.unit_count = model.units.size();

    if (const auto env = env_gen.latest_environment(org_id); env) {
        r.enabled_modules = env.value().enabled_modules.size();
        r.excluded_modules = env.value().excluded_modules.size();
    }

    const auto runs = workflows.list_runs(org_id);
    r.workflow_runs_total = runs.size();
    for (const auto& run : runs) {
        if (run.status == runtime::WorkflowRunStatus::Completed) {
            ++r.workflow_runs_completed;
        } else if (run.status == runtime::WorkflowRunStatus::WaitingHumanApproval) {
            ++r.workflow_runs_waiting_human;
        }
    }

    r.active_documents = documents.active_document_count(org_id);
    r.communication_messages = comms.message_count(org_id);
    r.branch_conflicts = coordination.conflicts(org_id).size();

    const auto ts = treasury.summary(org_id);
    r.treasury_approved_payments = ts.approved_payments;
    r.treasury_ledger_valid = ts.ledger_chain_valid;

    r.audit_chain_valid = audit_log.verify_integrity_chain();
    for (const auto& a : sentinel.alerts_for_organisation(org_id)) {
        if (!a.acknowledged) {
            ++r.sentinel_open_alerts;
        }
    }
    return r;
}

std::string format_executive_report_json(const ExecutiveReport& report) {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"organisation_id\": \"" << report.organisation_id.value << "\",\n"
        << "  \"model_version\": " << report.model_version << ",\n"
        << "  \"unit_count\": " << report.unit_count << ",\n"
        << "  \"enabled_modules\": " << report.enabled_modules << ",\n"
        << "  \"excluded_modules\": " << report.excluded_modules << ",\n"
        << "  \"workflow_runs_total\": " << report.workflow_runs_total << ",\n"
        << "  \"workflow_runs_completed\": " << report.workflow_runs_completed << ",\n"
        << "  \"workflow_runs_waiting_human\": " << report.workflow_runs_waiting_human << ",\n"
        << "  \"active_documents\": " << report.active_documents << ",\n"
        << "  \"communication_messages\": " << report.communication_messages << ",\n"
        << "  \"branch_conflicts\": " << report.branch_conflicts << ",\n"
        << "  \"treasury_approved_payments\": " << report.treasury_approved_payments << ",\n"
        << "  \"treasury_ledger_valid\": " << (report.treasury_ledger_valid ? "true" : "false") << ",\n"
        << "  \"audit_chain_valid\": " << (report.audit_chain_valid ? "true" : "false") << ",\n"
        << "  \"sentinel_open_alerts\": " << report.sentinel_open_alerts << "\n"
        << "}\n";
    return oss.str();
}

} // namespace mindweave::operations
