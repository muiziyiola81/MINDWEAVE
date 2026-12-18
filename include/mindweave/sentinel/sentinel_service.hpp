#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/integration.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mindweave::sentinel {

enum class ThreatSeverity {
    Low,
    Medium,
    High,
    Critical
};

enum class ThreatKind {
    RepeatedAccessDenied,
    CrossTenantProbe,
    NonHumanPrivilegeEscalation,
    AuditChainTampered,
    IntegrityMismatch,
    PolicyViolation,
    EmergencyLockdownTriggered
};

struct SecurityAlert {
    std::uint64_t id{0};
    core::OrganisationId organisation_id;
    ThreatSeverity severity{ThreatSeverity::Medium};
    ThreatKind kind{ThreatKind::PolicyViolation};
    std::optional<core::AccountId> actor_account_id;
    std::string summary;
    core::Timestamp detected_at{};
    bool acknowledged{false};
    std::optional<core::AccountId> acknowledged_by;
};

struct LockdownState {
    bool active{false};
    std::string reason;
    std::optional<core::AccountId> triggered_by;
    core::Timestamp triggered_at{};
};

struct BackupRecord {
    std::string backup_id;
    core::OrganisationId organisation_id;
    std::string label;
    std::string sealed_payload;
    std::string plaintext_sha256;
    core::Timestamp created_at{};
};

struct SecurityPostureReport {
    core::OrganisationId organisation_id;
    bool audit_chain_valid{false};
    bool emergency_lockdown_active{false};
    std::size_t open_alerts{0};
    std::size_t critical_alerts{0};
    std::size_t denied_audit_events{0};
    std::size_t backup_count{0};
    std::size_t active_governance_policies{0};
    // Honest security statement: MINDWEAVE Sentinel reduces risk and provides
    // detection, containment, and recovery, never absolute immunity.
    std::string assurance_note{"Defense-in-depth active; no system can guarantee absolute immunity"};
};

// MINDWEAVE Sentinel: Integrated threat monitoring, governance policy tracking,
// emergency lockdown containment, and authenticated backup/recovery service.
class SentinelService final : public org_model::ISentinelGovernanceConsumer {
public:
    explicit SentinelService(core::UniversalCore& core);

    SentinelService(const SentinelService&) = delete;
    SentinelService& operator=(const SentinelService&) = delete;

    // ISentinelGovernanceConsumer
    core::VoidResult apply_governance_policies(
        const org_model::OrganisationalModel& approved_model,
        const org_model::ValidationReport& validation
    ) override;

    // Inspects Universal Core AuditLog for integrity breaks, cross-org probes,
    // repeated access denials, and non-human escalation attempts.
    core::Result<std::vector<SecurityAlert>> run_security_scan(
        const core::OrganisationId& organisation_id
    );

    // Records an explicit integrity mismatch or policy threat discovered by another subsystem.
    core::Result<std::uint64_t> report_threat(
        const core::OrganisationId& organisation_id,
        ThreatSeverity severity,
        ThreatKind kind,
        std::optional<core::AccountId> actor_account_id,
        std::string summary
    );

    core::VoidResult acknowledge_alert(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::uint64_t alert_id
    );

    // Emergency lockdown (requires human SecurityManage permission).
    core::VoidResult trigger_emergency_lockdown(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string reason
    );

    core::VoidResult lift_emergency_lockdown(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string reason
    );

    [[nodiscard]] bool is_locked_down(const core::OrganisationId& organisation_id) const;
    [[nodiscard]] LockdownState lockdown_state(const core::OrganisationId& organisation_id) const;

    // Authenticated encrypted backup & verified restore (also optionally persists to disk path).
    core::Result<BackupRecord> create_protected_backup(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string backup_id,
        std::string label,
        std::string_view encryption_key,
        std::string_view payload,
        std::string_view nonce = "mw-backup-nonce-v1"
    );

    core::Result<std::string> restore_protected_backup(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& backup_id,
        std::string_view encryption_key
    );

    [[nodiscard]] std::vector<SecurityAlert> alerts_for_organisation(
        const core::OrganisationId& organisation_id
    ) const;

    [[nodiscard]] core::Result<SecurityPostureReport> posture_report(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id
    ) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::uint64_t next_alert_id_{1};
    std::map<std::string, std::vector<SecurityAlert>> alerts_;
    std::map<std::string, LockdownState> lockdowns_;
    std::map<std::string, std::vector<std::string>> governance_policies_;
    std::map<std::string, std::map<std::string, BackupRecord>> backups_;
};

} // namespace mindweave::sentinel
