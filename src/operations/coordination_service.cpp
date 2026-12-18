#include "mindweave/operations/coordination_service.hpp"

#include <utility>

namespace mindweave::operations {

CoordinationService::CoordinationService(core::UniversalCore& core)
    : core_(core) {}

core::VoidResult CoordinationService::sync_branch_topology(
    const core::OrganisationId& organisation_id,
    const std::vector<org_model::OrganisationalUnit>& units
) {
    if (!core::is_valid_key_part(organisation_id.value)) {
        return core::VoidResult::err(core::ErrorCode::InvalidArgument, "Invalid organisation_id");
    }
    std::lock_guard lock(mutex_);
    auto& org_branches = branches_[organisation_id.value];
    for (const auto& u : units) {
        if (u.organisation_id != organisation_id) {
            return core::VoidResult::err(
                core::ErrorCode::CrossOrganisationDenied, "Unit tenant mismatch in topology sync"
            );
        }
        if (u.kind == org_model::UnitKind::Branch || u.kind == org_model::UnitKind::Campus ||
            u.kind == org_model::UnitKind::Facility) {
            auto& node = org_branches[u.id.value];
            node.unit_id = u.id;
            node.name = u.name;
            node.kind = u.kind;
        }
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult CoordinationService::set_branch_online(
    const core::OrganisationId& organisation_id,
    const std::string& branch_id,
    bool online
) {
    std::lock_guard lock(mutex_);
    auto oit = branches_.find(organisation_id.value);
    if (oit == branches_.end() || !oit->second.contains(branch_id)) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Branch not found");
    }
    oit->second.at(branch_id).online = online;
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult CoordinationService::enqueue_sync_operation(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    SyncOperation op
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, op.operation_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required for sync op"
        );
    }
    if (op.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Sync operation tenant mismatch"
        );
    }
    const auto device = core_.identities().find_device(organisation_id, op.device_id);
    if (!device.has_value() || !device->active) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied, "Device is unregistered or revoked"
        );
    }
    if (!core::is_valid_key_part(op.operation_id) || op.entity_key.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Valid operation_id and entity_key required"
        );
    }
    op.status = SyncOpStatus::QueuedOffline;
    std::lock_guard lock(mutex_);
    queue_[organisation_id.value].push_back(std::move(op));
    return core::VoidResult::ok(core::Unit{});
}

core::Result<SyncFlushResult> CoordinationService::flush_sync_queue(
    const core::OrganisationId& organisation_id
) {
    SyncFlushResult summary;
    std::lock_guard lock(mutex_);
    auto& q = queue_[organisation_id.value];
    auto& seen = applied_op_ids_[organisation_id.value];
    auto& revs = revisions_[organisation_id.value];
    auto& org_branches = branches_[organisation_id.value];
    auto& org_conflicts = conflicts_[organisation_id.value];

    std::vector<SyncOperation> remaining;
    for (auto& op : q) {
        if (const auto bit = org_branches.find(op.branch_id);
            bit != org_branches.end() && !bit->second.online) {
            remaining.push_back(std::move(op));
            continue;
        }
        if (seen.contains(op.operation_id)) {
            op.status = SyncOpStatus::DuplicateIgnored;
            ++summary.duplicates;
            continue;
        }
        const std::uint64_t current = revs[op.entity_key];
        if (op.base_revision != current) {
            op.status = SyncOpStatus::ConflictDetected;
            org_conflicts.push_back(std::move(op));
            ++summary.conflicts;
            continue;
        }
        const std::uint64_t next = current + 1U;
        revs[op.entity_key] = next;
        seen.insert(op.operation_id);
        op.status = SyncOpStatus::Applied;
        op.applied_revision = next;
        if (const auto bit = org_branches.find(op.branch_id); bit != org_branches.end()) {
            bit->second.synced_revision = next;
        }
        ++summary.applied;
    }
    q = std::move(remaining);
    return core::Result<SyncFlushResult>::ok(summary);
}

std::vector<BranchNode> CoordinationService::branches(
    const core::OrganisationId& organisation_id
) const {
    std::vector<BranchNode> out;
    std::lock_guard lock(mutex_);
    const auto it = branches_.find(organisation_id.value);
    if (it == branches_.end()) return out;
    for (const auto& [k, b] : it->second) {
        (void)k;
        out.push_back(b);
    }
    return out;
}

std::vector<SyncOperation> CoordinationService::conflicts(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    const auto it = conflicts_.find(organisation_id.value);
    return it != conflicts_.end() ? it->second : std::vector<SyncOperation>{};
}

core::Result<std::uint64_t> CoordinationService::resolve_conflict(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& operation_id,
    ConflictResolutionStrategy strategy,
    std::string merged_payload
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::RecordsWrite, operation_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<std::uint64_t>::err(
            core::access_decision_to_error_code(decision), "RecordsWrite required to resolve conflict"
        );
    }

    std::lock_guard lock(mutex_);
    auto oit = conflicts_.find(organisation_id.value);
    if (oit == conflicts_.end()) {
        return core::Result<std::uint64_t>::err(core::ErrorCode::NotFound, "No conflicts for organisation");
    }
    auto& list = oit->second;
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->operation_id != operation_id) continue;
        std::uint64_t new_rev = revisions_[organisation_id.value][it->entity_key];
        if (strategy == ConflictResolutionStrategy::AcceptIncoming ||
            strategy == ConflictResolutionStrategy::MergeManual) {
            ++new_rev;
            revisions_[organisation_id.value][it->entity_key] = new_rev;
            if (strategy == ConflictResolutionStrategy::MergeManual && !merged_payload.empty()) {
                it->payload = std::move(merged_payload);
            }
            if (auto bit = branches_[organisation_id.value].find(it->branch_id);
                bit != branches_[organisation_id.value].end()) {
                bit->second.synced_revision = new_rev;
            }
        }
        applied_op_ids_[organisation_id.value].insert(it->operation_id);
        list.erase(it);
        return core::Result<std::uint64_t>::ok(new_rev);
    }
    return core::Result<std::uint64_t>::err(core::ErrorCode::NotFound, "Conflict operation_id not found");
}

std::uint64_t CoordinationService::current_entity_revision(
    const core::OrganisationId& organisation_id,
    const std::string& entity_key
) const {
    std::lock_guard lock(mutex_);
    const auto oit = revisions_.find(organisation_id.value);
    if (oit == revisions_.end()) return 0U;
    const auto eit = oit->second.find(entity_key);
    return eit != oit->second.end() ? eit->second : 0U;
}

} // namespace mindweave::operations
