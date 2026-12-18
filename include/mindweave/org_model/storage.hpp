#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/entities.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

namespace mindweave::org_model {

// Persistence contract for PostgreSQL (central) and SQLite (local/offline) backends.
// Writes require expected_version for optimistic concurrency control.
class IOrganisationalModelStore {
public:
    virtual ~IOrganisationalModelStore() = default;

    // expected_version == 0 inserts a new model; otherwise must match currently stored version.
    virtual core::VoidResult save_model(
        const OrganisationalModel& model,
        ModelVersionNumber expected_version
    ) = 0;

    [[nodiscard]] virtual core::Result<OrganisationalModel> load_model(
        const core::OrganisationId& organisation_id
    ) const = 0;

    [[nodiscard]] virtual bool exists(const core::OrganisationId& organisation_id) const = 0;

    [[nodiscard]] virtual std::vector<core::OrganisationId> list_organisations() const = 0;

    [[nodiscard]] virtual std::vector<ModelVersionNumber> list_versions(
        const core::OrganisationId& organisation_id
    ) const = 0;

    [[nodiscard]] virtual core::Result<OrganisationalModel> load_version(
        const core::OrganisationId& organisation_id,
        ModelVersionNumber version
    ) const = 0;
};

class InMemoryOrganisationalModelStore final : public IOrganisationalModelStore {
public:
    using SaveHook = std::function<core::VoidResult(const OrganisationalModel&, ModelVersionNumber)>;

    InMemoryOrganisationalModelStore() = default;
    InMemoryOrganisationalModelStore(const InMemoryOrganisationalModelStore&) = delete;
    InMemoryOrganisationalModelStore& operator=(const InMemoryOrganisationalModelStore&) = delete;
    InMemoryOrganisationalModelStore(InMemoryOrganisationalModelStore&&) = delete;
    InMemoryOrganisationalModelStore& operator=(InMemoryOrganisationalModelStore&&) = delete;

    core::VoidResult save_model(
        const OrganisationalModel& model,
        ModelVersionNumber expected_version
    ) override;

    [[nodiscard]] core::Result<OrganisationalModel> load_model(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] bool exists(const core::OrganisationId& organisation_id) const override;

    [[nodiscard]] std::vector<core::OrganisationId> list_organisations() const override;

    [[nodiscard]] std::vector<ModelVersionNumber> list_versions(
        const core::OrganisationId& organisation_id
    ) const override;

    [[nodiscard]] core::Result<OrganisationalModel> load_version(
        const core::OrganisationId& organisation_id,
        ModelVersionNumber version
    ) const override;

    // Optional fault-injection hook for verifying persistence failure handling in tests.
    void set_save_hook(SaveHook hook);

private:
    mutable std::shared_mutex mutex_;
    std::map<std::string, OrganisationalModel> latest_;
    std::map<std::string, std::map<ModelVersionNumber, OrganisationalModel>> version_history_;
    SaveHook save_hook_;
};

// Deterministic JSON exporter for inspection and downstream engine integration.
[[nodiscard]] std::string export_model_json(const OrganisationalModel& model);

} // namespace mindweave::org_model
