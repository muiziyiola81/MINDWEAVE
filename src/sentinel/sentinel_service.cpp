#include "mindweave/sentinel/sentinel_service.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <utility>

namespace mindweave::sentinel {

SentinelService::SentinelService(core::UniversalCore& core)
    : core_(core) {}

core::VoidResult SentinelService::apply_governance_policies(
    const org_model::OrganisationalModel& approved_model,
    const org_model::ValidationReport& validation
) {
    if (!validation.valid) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidStateTransition,
            "Sentinel refuses to apply policies from an invalid organisational model"
        );
    }
    std::lock_guard lock(mutex_);
    auto& list = governance_policies_[approved_model.organisation_id.value];
    list.clear();
    for (const auto& [id, policy] : approved_model.policies) {
        if (policy.enforcement == org_model::PolicyEnforcement::Mandatory ||
            policy.enforcement == org_model::PolicyEnforcement::Prohibited) {
            list.push_back(id + ":" + policy.name);
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::vector<SecurityAlert>> SentinelService::run_security_scan(
    const core::OrganisationId& organisation_id
) {
    std::vector<SecurityAlert> raised;
    const bool chain_ok = core_.audit_log().verify_integrity_chain();
    const auto entries = core_.audit_log().entries_for_organisation(organisation_id);

    std::map<std::string, std::size_t> denied_counts;
    for (const auto& entry : entries) {
        if (entry.outcome != core::AuditOutcome::Denied) {
            continue;
        }
        const std::string actor_key = entry.actor_account_id.has_value()
                                          ? entry.actor_account_id->value
                                          : "anonymous";
        ++denied_counts[actor_key];

        if (entry.detail.find("CrossOrganisation") != std::string::npos ||
            entry.detail.find("cross") != std::string::npos) {
            if (auto id = report_threat(
                    organisation_id,
                    ThreatSeverity::High,
                    ThreatKind::CrossTenantProbe,
                    entry.actor_account_id,
                    "Cross-organisation access attempt blocked on " + entry.action
                ); id) {
                raised.push_back(alerts_[organisation_id.value].back());
            }
        }
        if (entry.detail.find("HumanAuthorityRequired") != std::string::npos) {
            if (auto id = report_threat(
                    organisation_id,
                    ThreatSeverity::High,
                    ThreatKind::NonHumanPrivilegeEscalation,
                    entry.actor_account_id,
                    "Non-human actor blocked from human-authority action " + entry.action
                ); id) {
                raised.push_back(alerts_[organisation_id.value].back());
            }
        }
    }

    for (const auto& [actor, count] : denied_counts) {
        if (count >= 3U) {
            if (auto id = report_threat(
                    organisation_id,
                    ThreatSeverity::Medium,
                    ThreatKind::RepeatedAccessDenied,
                    core::AccountId{actor},
                    "Actor '" + actor + "' accumulated " + std::to_string(count) + " denied operations"
                ); id) {
                raised.push_back(alerts_[organisation_id.value].back());
            }
        }
    }

    if (!chain_ok) {
        if (auto id = report_threat(
                organisation_id,
                ThreatSeverity::Critical,
                ThreatKind::AuditChainTampered,
                std::nullopt,
                "Audit log integrity chain verification failed"
            ); id) {
            raised.push_back(alerts_[organisation_id.value].back());
        }
    }

    return core::Result<std::vector<SecurityAlert>>::ok(std::move(raised));
}

core::Result<std::uint64_t> SentinelService::report_threat(
    const core::OrganisationId& organisation_id,
    ThreatSeverity severity,
    ThreatKind kind,
    std::optional<core::AccountId> actor_account_id,
    std::string summary
) {
    if (!core::is_valid_key_part(organisation_id.value)) {
        return core::Result<std::uint64_t>::err(
            core::ErrorCode::InvalidArgument, "Invalid organisation_id"
        );
    }
    std::lock_guard lock(mutex_);
    SecurityAlert alert;
    alert.id = next_alert_id_++;
    alert.organisation_id = organisation_id;
    alert.severity = severity;
    alert.kind = kind;
    alert.actor_account_id = std::move(actor_account_id);
    alert.summary = std::move(summary);
    alert.detected_at = core::now_utc();
    alerts_[organisation_id.value].push_back(alert);
    return core::Result<std::uint64_t>::ok(alert.id);
}

core::VoidResult SentinelService::acknowledge_alert(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::uint64_t alert_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, std::to_string(alert_id)
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "SecurityManage required to acknowledge alerts"
        );
    }
    std::lock_guard lock(mutex_);
    auto it = alerts_.find(organisation_id.value);
    if (it == alerts_.end()) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Alert not found");
    }
    for (auto& a : it->second) {
        if (a.id == alert_id) {
            a.acknowledged = true;
            a.acknowledged_by = actor_account_id;
            return core::VoidResult::ok(core::Unit{});
        }
    }
    return core::VoidResult::err(core::ErrorCode::NotFound, "Alert ID not found");
}

core::VoidResult SentinelService::trigger_emergency_lockdown(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string reason
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, "emergency_lockdown"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "SecurityManage required to trigger emergency lockdown"
        );
    }
    {
        std::lock_guard lock(mutex_);
        lockdowns_[organisation_id.value] = LockdownState{
            .active = true,
            .reason = reason,
            .triggered_by = actor_account_id,
            .triggered_at = core::now_utc(),
        };
    }
    (void)report_threat(
        organisation_id,
        ThreatSeverity::Critical,
        ThreatKind::EmergencyLockdownTriggered,
        actor_account_id,
        "Emergency lockdown activated: " + reason
    );
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult SentinelService::lift_emergency_lockdown(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string reason
) {
    (void)reason;
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, "lift_lockdown"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "SecurityManage required to lift emergency lockdown"
        );
    }
    std::lock_guard lock(mutex_);
    lockdowns_[organisation_id.value] = LockdownState{};
    return core::VoidResult::ok(core::Unit{});
}

bool SentinelService::is_locked_down(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    const auto it = lockdowns_.find(organisation_id.value);
    return it != lockdowns_.end() && it->second.active;
}

LockdownState SentinelService::lockdown_state(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    const auto it = lockdowns_.find(organisation_id.value);
    return it != lockdowns_.end() ? it->second : LockdownState{};
}

core::Result<BackupRecord> SentinelService::create_protected_backup(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string backup_id,
    std::string label,
    std::string_view encryption_key,
    std::string_view payload,
    std::string_view nonce
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, backup_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<BackupRecord>::err(
            core::access_decision_to_error_code(decision),
            "SecurityManage required to create protected backup"
        );
    }
    if (!core::is_valid_key_part(backup_id)) {
        return core::Result<BackupRecord>::err(
            core::ErrorCode::InvalidArgument, "Invalid backup_id"
        );
    }
    auto sealed = seal_authenticated_envelope(encryption_key, nonce, payload);
    if (!sealed) {
        return core::Result<BackupRecord>::err(sealed.error());
    }
    BackupRecord rec;
    rec.backup_id = std::move(backup_id);
    rec.organisation_id = organisation_id;
    rec.label = std::move(label);
    rec.sealed_payload = std::move(sealed).value();
    rec.plaintext_sha256 = sha256_hex(payload);
    rec.created_at = core::now_utc();

    std::lock_guard lock(mutex_);
    backups_[organisation_id.value][rec.backup_id] = rec;
    return core::Result<BackupRecord>::ok(rec);
}

core::Result<std::string> SentinelService::restore_protected_backup(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& backup_id,
    std::string_view encryption_key
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, backup_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::string>::err(
            core::access_decision_to_error_code(decision),
            "SecurityManage required to restore protected backup"
        );
    }
    BackupRecord rec;
    {
        std::lock_guard lock(mutex_);
        const auto org_it = backups_.find(organisation_id.value);
        if (org_it == backups_.end()) {
            return core::Result<std::string>::err(core::ErrorCode::NotFound, "No backups for org");
        }
        const auto bk_it = org_it->second.find(backup_id);
        if (bk_it == org_it->second.end()) {
            return core::Result<std::string>::err(core::ErrorCode::NotFound, "Backup not found");
        }
        rec = bk_it->second;
    }
    auto opened = open_authenticated_envelope(encryption_key, rec.sealed_payload);
    if (!opened) {
        (void)report_threat(
            organisation_id,
            ThreatSeverity::High,
            ThreatKind::IntegrityMismatch,
            actor_account_id,
            "Backup authentication failed for '" + backup_id + "'"
        );
        return opened;
    }
    if (!constant_time_equal(sha256_hex(opened.value()), rec.plaintext_sha256)) {
        (void)report_threat(
            organisation_id,
            ThreatSeverity::Critical,
            ThreatKind::IntegrityMismatch,
            actor_account_id,
            "Backup SHA-256 mismatch for '" + backup_id + "'"
        );
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidStateTransition, "Restored backup checksum mismatch"
        );
    }
    return opened;
}

std::vector<SecurityAlert> SentinelService::alerts_for_organisation(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    const auto it = alerts_.find(organisation_id.value);
    return it != alerts_.end() ? it->second : std::vector<SecurityAlert>{};
}

core::Result<SecurityPostureReport> SentinelService::posture_report(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::AuditRead, "security_posture"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<SecurityPostureReport>::err(
            core::access_decision_to_error_code(decision),
            "AuditRead required to view security posture report"
        );
    }

    SecurityPostureReport report;
    report.organisation_id = organisation_id;
    report.audit_chain_valid = core_.audit_log().verify_integrity_chain();

    const auto audit_entries = core_.audit_log().entries_for_organisation(organisation_id);
    for (const auto& entry : audit_entries) {
        if (entry.outcome == core::AuditOutcome::Denied) {
            ++report.denied_audit_events;
        }
    }

    std::lock_guard lock(mutex_);
    if (const auto lit = lockdowns_.find(organisation_id.value); lit != lockdowns_.end()) {
        report.emergency_lockdown_active = lit->second.active;
    }
    if (const auto ait = alerts_.find(organisation_id.value); ait != alerts_.end()) {
        for (const auto& a : ait->second) {
            if (!a.acknowledged) {
                ++report.open_alerts;
                if (a.severity == ThreatSeverity::Critical) {
                    ++report.critical_alerts;
                }
            }
        }
    }
    if (const auto bit = backups_.find(organisation_id.value); bit != backups_.end()) {
        report.backup_count = bit->second.size();
    }
    if (const auto pit = governance_policies_.find(organisation_id.value);
        pit != governance_policies_.end()) {
        report.active_governance_policies = pit->second.size();
    }
    return core::Result<SecurityPostureReport>::ok(std::move(report));
}

} // namespace mindweave::sentinel
