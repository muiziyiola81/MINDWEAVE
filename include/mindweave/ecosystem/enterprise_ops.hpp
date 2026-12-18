#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/operations/document_store.hpp"
#include "mindweave/persistence/database.hpp"
#include "mindweave/sentinel/security_primitives.hpp"
#include "mindweave/sentinel/sentinel_service.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace mindweave::ecosystem {

struct BackupPolicy {
    std::size_t max_retained_backups{10};
    std::uint32_t schedule_interval_minutes{60};
    bool encrypt_backups{true};
    bool verify_checksum_after_write{true};
    std::filesystem::path backup_directory;
};

struct EnterpriseBackupArtifact {
    std::string backup_id;
    core::OrganisationId organisation_id;
    std::filesystem::path file_path;
    std::string plaintext_sha256;
    std::string cipher_format;
    std::uint64_t created_at_epoch_sec{0};
    std::size_t byte_size{0};
};

struct OperationalMetrics {
    std::string version;
    std::uint64_t uptime_seconds{0};
    bool initialized{false};
    bool service_graph_valid{false};
    bool essential_core_operational{false};
    bool audit_chain_valid{false};
    std::size_t registered_services{0};
    std::size_t running_services{0};
    std::string cipher_suite;
    bool openssl_linked{false};
    bool sqlite_linked{false};
    bool postgres_linked{false};
    bool tls_linked{false};
    std::uint32_t target_schema_version{0};
    std::size_t total_backups_stored{0};
    std::size_t open_alerts{0};
    bool lockdown_active{false};
};

struct UpgradeCompatibilityReport {
    std::string running_version;
    std::uint32_t current_schema_version{0};
    std::uint32_t target_schema_version{0};
    bool schema_upgrade_needed{false};
    bool safe_to_upgrade{false};
    std::string summary;
};

// Enterprise Readiness Manager (Phase 24):
// Backup policy & retention enforcement, encrypted disk backup/recovery, operational health
// monitoring, schema upgrade compatibility checks, and safe decommission/uninstall guards.
class EnterpriseManager {
public:
    EnterpriseManager(
        core::UniversalCore& core,
        sentinel::SentinelService& sentinel,
        sentinel::KeyManager& keys,
        std::filesystem::path default_backup_dir
    );

    core::VoidResult set_backup_policy(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        BackupPolicy policy
    );

    [[nodiscard]] BackupPolicy backup_policy(const core::OrganisationId& organisation_id) const;

    // Writes an encrypted, checksummed backup artifact to disk and prunes old backups per policy.
    core::Result<EnterpriseBackupArtifact> create_encrypted_backup(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        std::string backup_id,
        std::string_view plaintext_payload
    );

    // Reads, decrypts, and SHA-256 verifies a stored backup artifact from disk.
    core::Result<std::string> restore_encrypted_backup(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& backup_id
    );

    [[nodiscard]] std::vector<EnterpriseBackupArtifact> list_backups(
        const core::OrganisationId& organisation_id
    ) const;

    [[nodiscard]] UpgradeCompatibilityReport check_upgrade_compatibility(
        std::uint32_t current_schema_version
    ) const;

    // Safe decommission / uninstall guard: refuses removal when active legal holds exist.
    [[nodiscard]] core::VoidResult verify_safe_decommission(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        bool has_active_legal_holds
    ) const;

    [[nodiscard]] OperationalMetrics collect_metrics(
        const core::OrganisationId& organisation_id,
        bool initialized,
        std::size_t registered_services,
        std::size_t running_services,
        bool service_graph_valid,
        bool essential_core_operational
    ) const;

    [[nodiscard]] std::string format_metrics_json(const OperationalMetrics& metrics) const;

private:
    core::UniversalCore& core_;
    sentinel::SentinelService& sentinel_;
    sentinel::KeyManager& keys_;
    std::filesystem::path default_backup_dir_;
    std::chrono::steady_clock::time_point started_at_;
    mutable std::mutex mutex_;
    std::map<std::string, BackupPolicy> policies_;
    std::map<std::string, std::vector<EnterpriseBackupArtifact>> backups_;
};

} // namespace mindweave::ecosystem
