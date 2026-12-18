#include "mindweave/ecosystem/enterprise_ops.hpp"

#include "mindweave/foundation/project_metadata.hpp"
#include "mindweave/network/secure_transport.hpp"
#include "mindweave/sentinel/crypto.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <utility>

namespace mindweave::ecosystem {

namespace {

[[nodiscard]] std::uint64_t now_epoch_sec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count()
    );
}

[[nodiscard]] std::string write_file_atomic(
    const std::filesystem::path& path,
    std::string_view contents,
    std::string& error_out
) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            error_out = "Failed opening temporary backup file";
            return {};
        }
        ofs.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        ofs.flush();
        if (!ofs) {
            error_out = "Failed writing temporary backup file";
            return {};
        }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        error_out = "Failed atomic rename of backup file: " + ec.message();
        return {};
    }
    return path.string();
}

} // namespace

EnterpriseManager::EnterpriseManager(
    core::UniversalCore& core,
    sentinel::SentinelService& sentinel,
    sentinel::KeyManager& keys,
    std::filesystem::path default_backup_dir
)
    : core_(core)
    , sentinel_(sentinel)
    , keys_(keys)
    , default_backup_dir_(std::move(default_backup_dir))
    , started_at_(std::chrono::steady_clock::now()) {}

core::VoidResult EnterpriseManager::set_backup_policy(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    BackupPolicy policy
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, "backup_policy"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "SecurityManage required to update backup policy"
        );
    }
    if (policy.max_retained_backups == 0U || policy.schedule_interval_minutes == 0U) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Retention count and schedule interval must be >= 1"
        );
    }
    if (policy.backup_directory.empty()) {
        policy.backup_directory = default_backup_dir_ / organisation_id.value;
    }
    std::lock_guard lock(mutex_);
    policies_[organisation_id.value] = std::move(policy);
    return core::VoidResult::ok(core::Unit{});
}

BackupPolicy EnterpriseManager::backup_policy(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    const auto it = policies_.find(organisation_id.value);
    if (it != policies_.end()) {
        return it->second;
    }
    BackupPolicy defaults;
    defaults.backup_directory = default_backup_dir_ / organisation_id.value;
    return defaults;
}

core::Result<EnterpriseBackupArtifact> EnterpriseManager::create_encrypted_backup(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    std::string backup_id,
    std::string_view plaintext_payload
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, backup_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<EnterpriseBackupArtifact>::err(
            core::access_decision_to_error_code(decision), "SecurityManage required for backup creation"
        );
    }
    if (!core::is_valid_key_part(backup_id)) {
        return core::Result<EnterpriseBackupArtifact>::err(
            core::ErrorCode::InvalidArgument, "Invalid backup_id"
        );
    }
    const auto key_res = keys_.active_key();
    if (!key_res) {
        return core::Result<EnterpriseBackupArtifact>::err(key_res.error());
    }

    const BackupPolicy pol = backup_policy(organisation_id);
    const std::string plaintext_hash = sentinel::sha256_hex(plaintext_payload);
    std::string sealed;
    std::string cipher_fmt;

    if (pol.encrypt_backups) {
        if (sentinel::has_openssl_production_backend()) {
            auto gcm = sentinel::seal_aead_aes256_gcm(
                key_res.value().material_hex, plaintext_payload, organisation_id.value + ":" + backup_id
            );
            if (!gcm) return core::Result<EnterpriseBackupArtifact>::err(gcm.error());
            sealed = std::move(gcm).value();
            cipher_fmt = "AES-256-GCM";
        } else {
            auto nonce = sentinel::secure_random_hex(16U);
            if (!nonce) return core::Result<EnterpriseBackupArtifact>::err(nonce.error());
            auto env = sentinel::seal_authenticated_envelope(
                key_res.value().material_hex, nonce.value(), plaintext_payload
            );
            if (!env) return core::Result<EnterpriseBackupArtifact>::err(env.error());
            sealed = std::move(env).value();
            cipher_fmt = "MWENV1-HMAC-SHA256-CTR";
        }
    } else {
        sealed.assign(plaintext_payload);
        cipher_fmt = "Plaintext";
    }

    const std::string file_body = key_res.value().key_id + "\n" + plaintext_hash + "\n" + sealed;
    const std::filesystem::path target_path = pol.backup_directory / (backup_id + ".mwbak");
    std::string io_err;
    if (write_file_atomic(target_path, file_body, io_err).empty()) {
        return core::Result<EnterpriseBackupArtifact>::err(core::ErrorCode::HandlerFailed, io_err);
    }

    if (pol.verify_checksum_after_write) {
        std::ifstream ifs(target_path, std::ios::binary);
        std::string readback((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        if (readback != file_body) {
            return core::Result<EnterpriseBackupArtifact>::err(
                core::ErrorCode::InvalidStateTransition, "Backup readback verification failed"
            );
        }
    }

    EnterpriseBackupArtifact art;
    art.backup_id = std::move(backup_id);
    art.organisation_id = organisation_id;
    art.file_path = target_path;
    art.plaintext_sha256 = plaintext_hash;
    art.cipher_format = cipher_fmt;
    art.created_at_epoch_sec = now_epoch_sec();
    art.byte_size = file_body.size();

    std::lock_guard lock(mutex_);
    auto& list = backups_[organisation_id.value];
    list.push_back(art);
    while (list.size() > pol.max_retained_backups) {
        std::error_code ec;
        std::filesystem::remove(list.front().file_path, ec);
        list.erase(list.begin());
    }
    return core::Result<EnterpriseBackupArtifact>::ok(std::move(art));
}

core::Result<std::string> EnterpriseManager::restore_encrypted_backup(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& backup_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::SecurityManage, backup_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::string>::err(
            core::access_decision_to_error_code(decision), "SecurityManage required for backup restore"
        );
    }

    EnterpriseBackupArtifact meta;
    bool found = false;
    {
        std::lock_guard lock(mutex_);
        const auto oit = backups_.find(organisation_id.value);
        if (oit != backups_.end()) {
            for (const auto& a : oit->second) {
                if (a.backup_id == backup_id) {
                    meta = a;
                    found = true;
                    break;
                }
            }
        }
    }
    if (!found) {
        return core::Result<std::string>::err(core::ErrorCode::NotFound, "Backup artifact not found");
    }

    std::ifstream ifs(meta.file_path, std::ios::binary);
    if (!ifs) {
        return core::Result<std::string>::err(core::ErrorCode::NotFound, "Backup file missing on disk");
    }
    std::string key_id;
    std::string stored_hash;
    if (!std::getline(ifs, key_id) || !std::getline(ifs, stored_hash)) {
        return core::Result<std::string>::err(core::ErrorCode::InvalidStateTransition, "Corrupt backup header");
    }
    std::string sealed((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());

    const auto key_res = keys_.lookup_for_verify(key_id);
    if (!key_res) {
        return core::Result<std::string>::err(key_res.error());
    }

    std::string plaintext;
    if (sealed.starts_with("MWGCM1$")) {
        auto dec = sentinel::open_aead_aes256_gcm(
            key_res.value().material_hex, sealed, organisation_id.value + ":" + backup_id
        );
        if (!dec) return dec;
        plaintext = std::move(dec).value();
    } else if (sealed.starts_with("MWENV1$")) {
        auto dec = sentinel::open_authenticated_envelope(key_res.value().material_hex, sealed);
        if (!dec) return dec;
        plaintext = std::move(dec).value();
    } else {
        plaintext = std::move(sealed);
    }

    if (!sentinel::constant_time_equal(sentinel::sha256_hex(plaintext), stored_hash)) {
        return core::Result<std::string>::err(
            core::ErrorCode::InvalidStateTransition, "Restored backup SHA-256 verification failed"
        );
    }
    return core::Result<std::string>::ok(std::move(plaintext));
}

std::vector<EnterpriseBackupArtifact> EnterpriseManager::list_backups(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    const auto it = backups_.find(organisation_id.value);
    return it != backups_.end() ? it->second : std::vector<EnterpriseBackupArtifact>{};
}

UpgradeCompatibilityReport EnterpriseManager::check_upgrade_compatibility(
    std::uint32_t current_schema_version
) const {
    const auto& migrations = persistence::canonical_migrations();
    const std::uint32_t target = migrations.empty() ? 0U : migrations.back().version;
    UpgradeCompatibilityReport rep;
    rep.running_version = foundation::project_metadata().version.to_string();
    rep.current_schema_version = current_schema_version;
    rep.target_schema_version = target;
    rep.schema_upgrade_needed = current_schema_version < target;
    rep.safe_to_upgrade = current_schema_version <= target;
    if (!rep.safe_to_upgrade) {
        rep.summary = "Database schema version is newer than running binary — downgrade blocked";
    } else if (rep.schema_upgrade_needed) {
        rep.summary = "Safe forward migration available from V" +
                      std::to_string(current_schema_version) + " to V" + std::to_string(target);
    } else {
        rep.summary = "Schema is up to date (V" + std::to_string(target) + ")";
    }
    return rep;
}

core::VoidResult EnterpriseManager::verify_safe_decommission(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    bool has_active_legal_holds
) const {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, "decommission"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "OrganisationConfigure required for decommission check"
        );
    }
    if (has_active_legal_holds) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied,
            "Safe uninstall/decommission blocked: active legal holds exist for this organisation"
        );
    }
    return core::VoidResult::ok(core::Unit{});
}

OperationalMetrics EnterpriseManager::collect_metrics(
    const core::OrganisationId& organisation_id,
    bool initialized,
    std::size_t registered_services,
    std::size_t running_services,
    bool service_graph_valid,
    bool essential_core_operational
) const {
    OperationalMetrics m;
    m.version = foundation::project_metadata().version.to_string();
    m.uptime_seconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - started_at_
        ).count()
    );
    m.initialized = initialized;
    m.service_graph_valid = service_graph_valid;
    m.essential_core_operational = essential_core_operational;
    m.audit_chain_valid = core_.audit_log().verify_integrity_chain();
    m.registered_services = registered_services;
    m.running_services = running_services;
    m.cipher_suite = std::string{sentinel::active_cipher_suite_label()};
    m.openssl_linked = sentinel::has_openssl_production_backend();
    m.sqlite_linked = persistence::has_sqlite_driver();
    m.postgres_linked = persistence::has_postgres_driver();
    m.tls_linked = network::has_tls_library();
    const auto& migrations = persistence::canonical_migrations();
    m.target_schema_version = migrations.empty() ? 0U : migrations.back().version;
    m.total_backups_stored = list_backups(organisation_id).size();
    m.lockdown_active = sentinel_.is_locked_down(organisation_id);
    for (const auto& alert : sentinel_.alerts_for_organisation(organisation_id)) {
        if (!alert.acknowledged) ++m.open_alerts;
    }
    return m;
}

std::string EnterpriseManager::format_metrics_json(const OperationalMetrics& metrics) const {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"version\": \"" << metrics.version << "\",\n"
        << "  \"uptime_seconds\": " << metrics.uptime_seconds << ",\n"
        << "  \"initialized\": " << (metrics.initialized ? "true" : "false") << ",\n"
        << "  \"service_graph_valid\": " << (metrics.service_graph_valid ? "true" : "false") << ",\n"
        << "  \"essential_core_operational\": " << (metrics.essential_core_operational ? "true" : "false") << ",\n"
        << "  \"audit_chain_valid\": " << (metrics.audit_chain_valid ? "true" : "false") << ",\n"
        << "  \"registered_services\": " << metrics.registered_services << ",\n"
        << "  \"running_services\": " << metrics.running_services << ",\n"
        << "  \"openssl_linked\": " << (metrics.openssl_linked ? "true" : "false") << ",\n"
        << "  \"sqlite_linked\": " << (metrics.sqlite_linked ? "true" : "false") << ",\n"
        << "  \"postgres_linked\": " << (metrics.postgres_linked ? "true" : "false") << ",\n"
        << "  \"tls_linked\": " << (metrics.tls_linked ? "true" : "false") << ",\n"
        << "  \"target_schema_version\": " << metrics.target_schema_version << ",\n"
        << "  \"total_backups_stored\": " << metrics.total_backups_stored << ",\n"
        << "  \"open_alerts\": " << metrics.open_alerts << ",\n"
        << "  \"lockdown_active\": " << (metrics.lockdown_active ? "true" : "false") << "\n"
        << "}";
    return oss.str();
}

} // namespace mindweave::ecosystem
