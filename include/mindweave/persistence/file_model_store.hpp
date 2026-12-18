#pragma once

#include "mindweave/org_model/storage.hpp"

#include <filesystem>
#include <shared_mutex>
#include <string>

namespace mindweave::persistence {

// Durable, local-disk implementation of IOrganisationalModelStore.
// Uses atomic temp-file write + rename, per-version immutable snapshots,
// and SHA-256 checksum verification (zero external DB dependencies; not FIPS 140 certified).
// Serves as the local/offline durable store alongside future SQLite/PostgreSQL backends.
class FileOrganisationalModelStore final : public org_model::IOrganisationalModelStore {
public:
    explicit FileOrganisationalModelStore(std::filesystem::path root_directory);

    FileOrganisationalModelStore(const FileOrganisationalModelStore&) = delete;
    FileOrganisationalModelStore& operator=(const FileOrganisationalModelStore&) = delete;

    core::VoidResult save_model(
        const org_model::OrganisationalModel& model,
        org_model::ModelVersionNumber expected_version
    ) override;

    [[nodiscard]] core::Result<org_model::OrganisationalModel> load_model(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] bool exists(const core::OrganisationId& organisation_id) const override;

    [[nodiscard]] std::vector<core::OrganisationId> list_organisations() const override;

    [[nodiscard]] std::vector<org_model::ModelVersionNumber> list_versions(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] core::Result<org_model::OrganisationalModel> load_version(
        const core::OrganisationId& organisation_id,
        org_model::ModelVersionNumber version
    ) const override;

    [[nodiscard]] const std::filesystem::path& root_directory() const noexcept { return root_dir_; }

private:
    [[nodiscard]] std::filesystem::path org_dir(const core::OrganisationId& org_id) const;
    [[nodiscard]] std::filesystem::path version_path(
        const core::OrganisationId& org_id,
        org_model::ModelVersionNumber version
    ) const;
    [[nodiscard]] std::filesystem::path latest_path(const core::OrganisationId& org_id) const;

    std::filesystem::path root_dir_;
    mutable std::shared_mutex mutex_;
};

// Serialization helpers exposed for backup/restore and sync snapshots.
[[nodiscard]] std::string serialize_organisational_model(const org_model::OrganisationalModel& model);
[[nodiscard]] core::Result<org_model::OrganisationalModel> deserialize_organisational_model(
    std::string_view payload
);

} // namespace mindweave::persistence
