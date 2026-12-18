#include "mindweave/core/service_registry.hpp"

#include <mutex>
#include <queue>
#include <shared_mutex>
#include <unordered_set>
#include <utility>

namespace mindweave::core {

namespace {

enum class VisitState {
    Unvisited,
    Visiting,
    Visited
};

} // namespace

VoidResult ServiceCoordinator::register_service(ServiceDescriptor descriptor) {
    if (!is_valid_key_part(descriptor.id.value) || descriptor.display_name.empty()) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Service ID and display name must be valid non-empty values"
        );
    }
    if (descriptor.essential_for_baseline &&
        descriptor.ai_dependency == AiDependency::Required) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Essential baseline services must remain operational without AI models"
        );
    }

    std::unordered_set<std::string> seen_deps;
    for (const auto& dep : descriptor.dependencies) {
        if (!is_valid_key_part(dep.value)) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Service dependency ID must be a valid non-empty identifier"
            );
        }
        if (dep == descriptor.id) {
            return VoidResult::err(
                ErrorCode::CyclicDependency,
                "Service '" + descriptor.id.value + "' cannot depend on itself"
            );
        }
        if (!seen_deps.insert(dep.value).second) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Duplicate dependency '" + dep.value + "' on service '" + descriptor.id.value + "'"
            );
        }
    }

    std::unique_lock lock(mutex_);
    if (services_.contains(descriptor.id.value)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Service '" + descriptor.id.value + "' is already registered"
        );
    }

    const std::string key = descriptor.id.value;
    services_.emplace(
        key,
        ServiceStatus{
            .descriptor = std::move(descriptor),
            .state = ServiceState::Registered,
            .status_detail = "Registered",
            .last_transition_at = now_utc(),
        }
    );
    return VoidResult::ok(Unit{});
}

VoidResult ServiceCoordinator::validate_service_subgraph_locked(const ServiceId& root_id) const {
    const auto root_it = services_.find(root_id.value);
    if (root_it == services_.end()) {
        return VoidResult::err(
            ErrorCode::NotFound,
            "Service '" + root_id.value + "' is not registered"
        );
    }

    const bool root_is_essential = root_it->second.descriptor.essential_for_baseline;
    std::unordered_map<std::string, VisitState> visit_state;

    const auto dfs = [&](const auto& self, const std::string& current_id) -> VoidResult {
        const auto it = services_.find(current_id);
        if (it == services_.end()) {
            return VoidResult::err(
                ErrorCode::DependencyNotReady,
                "Declared dependency '" + current_id + "' is not registered"
            );
        }

        const auto state_it = visit_state.find(current_id);
        if (state_it != visit_state.end()) {
            if (state_it->second == VisitState::Visiting) {
                return VoidResult::err(
                    ErrorCode::CyclicDependency,
                    "Cyclic service dependency detected involving '" + current_id + "'"
                );
            }
            if (state_it->second == VisitState::Visited) {
                return VoidResult::ok(Unit{});
            }
        }

        if (root_is_essential && it->second.descriptor.ai_dependency == AiDependency::Required) {
            return VoidResult::err(
                ErrorCode::InvalidArgument,
                "Essential baseline service '" + root_id.value +
                    "' cannot depend transitively on AI-required service '" + current_id + "'"
            );
        }

        visit_state[current_id] = VisitState::Visiting;
        for (const auto& dep : it->second.descriptor.dependencies) {
            if (auto res = self(self, dep.value); !res) {
                return res;
            }
        }
        visit_state[current_id] = VisitState::Visited;
        return VoidResult::ok(Unit{});
    };

    return dfs(dfs, root_id.value);
}

VoidResult ServiceCoordinator::validate_graph() const {
    std::shared_lock lock(mutex_);
    for (const auto& [id, unused_status] : services_) {
        (void)unused_status;
        if (auto res = validate_service_subgraph_locked(ServiceId{id}); !res) {
            return res;
        }
    }
    return VoidResult::ok(Unit{});
}

VoidResult ServiceCoordinator::start_service(const ServiceId& id) {
    std::unique_lock lock(mutex_);
    const auto it = services_.find(id.value);
    if (it == services_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Service '" + id.value + "' is not registered");
    }

    if (it->second.state == ServiceState::Running || it->second.state == ServiceState::Starting) {
        return VoidResult::err(
            ErrorCode::InvalidStateTransition,
            "Service '" + id.value + "' is already running or starting"
        );
    }

    if (auto graph_res = validate_service_subgraph_locked(id); !graph_res) {
        return graph_res;
    }

    for (const auto& dep_id : it->second.descriptor.dependencies) {
        const auto dep_it = services_.find(dep_id.value);
        if (dep_it == services_.end() || dep_it->second.state != ServiceState::Running) {
            return VoidResult::err(
                ErrorCode::DependencyNotReady,
                "Dependency '" + dep_id.value + "' is not running"
            );
        }
    }

    it->second.state = ServiceState::Starting;
    it->second.status_detail = "Starting";
    it->second.last_transition_at = now_utc();

    it->second.state = ServiceState::Running;
    it->second.status_detail = "Running";
    it->second.last_transition_at = now_utc();
    return VoidResult::ok(Unit{});
}

void ServiceCoordinator::cascade_state_locked(
    const ServiceId& root_id,
    ServiceState new_state,
    const std::string& reason_prefix
) {
    std::queue<std::string> frontier;
    std::unordered_set<std::string> visited;
    frontier.push(root_id.value);
    visited.insert(root_id.value);

    const Timestamp now = now_utc();
    while (!frontier.empty()) {
        const std::string failed_dep = frontier.front();
        frontier.pop();

        for (auto& [svc_id, status] : services_) {
            if (visited.contains(svc_id)) {
                continue;
            }
            bool depends_on_failed = false;
            for (const auto& dep : status.descriptor.dependencies) {
                if (dep.value == failed_dep) {
                    depends_on_failed = true;
                    break;
                }
            }
            if (!depends_on_failed) {
                continue;
            }
            if (status.state == ServiceState::Running ||
                (new_state == ServiceState::Stopped && status.state == ServiceState::Degraded)) {
                status.state = new_state;
                status.status_detail = reason_prefix + " '" + failed_dep + "'";
                status.last_transition_at = now;
            }
            visited.insert(svc_id);
            frontier.push(svc_id);
        }
    }
}

VoidResult ServiceCoordinator::mark_degraded(const ServiceId& id, std::string detail) {
    std::unique_lock lock(mutex_);
    const auto it = services_.find(id.value);
    if (it == services_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Service '" + id.value + "' is not registered");
    }
    it->second.state = ServiceState::Degraded;
    it->second.status_detail = std::move(detail);
    it->second.last_transition_at = now_utc();
    return VoidResult::ok(Unit{});
}

VoidResult ServiceCoordinator::mark_failed(const ServiceId& id, std::string detail) {
    std::unique_lock lock(mutex_);
    const auto it = services_.find(id.value);
    if (it == services_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Service '" + id.value + "' is not registered");
    }
    it->second.state = ServiceState::Failed;
    it->second.status_detail = std::move(detail);
    it->second.last_transition_at = now_utc();
    cascade_state_locked(id, ServiceState::Degraded, "Dependency failed:");
    return VoidResult::ok(Unit{});
}

VoidResult ServiceCoordinator::stop_service(const ServiceId& id) {
    std::unique_lock lock(mutex_);
    const auto it = services_.find(id.value);
    if (it == services_.end()) {
        return VoidResult::err(ErrorCode::NotFound, "Service '" + id.value + "' is not registered");
    }
    it->second.state = ServiceState::Stopped;
    it->second.status_detail = "Stopped";
    it->second.last_transition_at = now_utc();
    cascade_state_locked(id, ServiceState::Stopped, "Dependency stopped:");
    return VoidResult::ok(Unit{});
}

std::optional<ServiceStatus> ServiceCoordinator::status_of(const ServiceId& id) const {
    std::shared_lock lock(mutex_);
    const auto it = services_.find(id.value);
    if (it == services_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<ServiceStatus> ServiceCoordinator::list_services() const {
    std::shared_lock lock(mutex_);
    std::vector<ServiceStatus> result;
    result.reserve(services_.size());
    for (const auto& [unused_key, status] : services_) {
        (void)unused_key;
        result.push_back(status);
    }
    return result;
}

bool ServiceCoordinator::is_essential_core_operational() const noexcept {
    std::shared_lock lock(mutex_);
    bool has_essential = false;
    for (const auto& [unused_key, status] : services_) {
        (void)unused_key;
        if (status.descriptor.essential_for_baseline) {
            has_essential = true;
            if (status.state != ServiceState::Running &&
                status.state != ServiceState::Degraded) {
                return false;
            }
        }
    }
    return has_essential;
}

bool ServiceCoordinator::are_all_essential_services_healthy() const noexcept {
    std::shared_lock lock(mutex_);
    bool has_essential = false;
    for (const auto& [unused_key, status] : services_) {
        (void)unused_key;
        if (status.descriptor.essential_for_baseline) {
            has_essential = true;
            if (status.state != ServiceState::Running) {
                return false;
            }
        }
    }
    return has_essential;
}

} // namespace mindweave::core
