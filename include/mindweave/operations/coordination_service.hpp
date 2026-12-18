#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/integration.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace mindweave::operations {

struct BranchNode {
    org_model::UnitId unit_id;
    std::string name;
    org_model::UnitKind kind{org_model::UnitKind::Branch};
    std::uint64_t synced_revision{0};
    bool online{true};
};

enum class SyncOpStatus {
    QueuedOffline,
    Applied,
    ConflictDetected,
    DuplicateIgnored
};

struct SyncOperation {
    std::string operation_id;
    core::OrganisationId organisation_id;
    std::string branch_id;
    core::DeviceId device_id;
    std::string entity_key;
    std::uint64_t base_revision{0};
    std::string payload;
    SyncOpStatus status{SyncOpStatus::QueuedOffline};
    std::uint64_t applied_revision{0};
};

struct SyncFlushResult {
    std::size_t applied{0};
    std::size_t duplicates{0};
    std::size_t conflicts{0};
};

enum class ConflictResolutionStrategy {
    KeepExisting,
    AcceptIncoming,
    MergeManual
};

// Multi-Device & Multi-Branch Coordination Service (Phases 13 & 14).
// Tracks branch topology, offline operation queue, idempotent replay, conflict detection,
// and explicit human conflict resolution.
class CoordinationService final : public org_model::IMultiBranchCoordinationConsumer {
public:
    explicit CoordinationService(core::UniversalCore& core);

    core::VoidResult sync_branch_topology(
        const core::OrganisationId& organisation_id,
        const std::vector<org_model::OrganisationalUnit>& units
    ) override;

    core::VoidResult set_branch_online(
        const core::OrganisationId& organisation_id,
        const std::string& branch_id,
        bool online
    );

    // Enqueues a mutation from a registered, active device (works while branch is offline).
    core::VoidResult enqueue_sync_operation(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        SyncOperation op
    );

    // Replays queued offline operations deterministically with idempotency and conflict detection.
    core::Result<SyncFlushResult> flush_sync_queue(
        const core::OrganisationId& organisation_id
    );

    // Explicitly resolves a detected sync conflict (requires human RecordsWrite authority).
    core::Result<std::uint64_t> resolve_conflict(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& operation_id,
        ConflictResolutionStrategy strategy,
        std::string merged_payload = {}
    );

    [[nodiscard]] std::vector<BranchNode> branches(const core::OrganisationId& organisation_id) const;
    [[nodiscard]] std::vector<SyncOperation> conflicts(
        const core::OrganisationId& organisation_id
    ) const;
    [[nodiscard]] std::uint64_t current_entity_revision(
        const core::OrganisationId& organisation_id,
        const std::string& entity_key
    ) const;

private:
    core::UniversalCore& core_;
    mutable std::mutex mutex_;
    std::map<std::string, std::map<std::string, BranchNode>> branches_;
    std::map<std::string, std::vector<SyncOperation>> queue_;
    std::map<std::string, std::set<std::string>> applied_op_ids_;
    std::map<std::string, std::map<std::string, std::uint64_t>> revisions_;
    std::map<std::string, std::vector<SyncOperation>> conflicts_;
};

} // namespace mindweave::operations
