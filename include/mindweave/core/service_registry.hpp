#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"

#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mindweave::core {

enum class ServiceState {
    Registered,
    Starting,
    Running,
    Degraded,
    Stopped,
    Failed
};

enum class AiDependency {
    None,
    Optional,
    Required
};

struct ServiceDescriptor {
    ServiceId id;
    std::string display_name;
    bool essential_for_baseline{true};
    AiDependency ai_dependency{AiDependency::None};
    std::vector<ServiceId> dependencies;
};

struct ServiceStatus {
    ServiceDescriptor descriptor;
    ServiceState state{ServiceState::Registered};
    std::string status_detail;
    Timestamp last_transition_at{};
};

[[nodiscard]] constexpr std::string_view to_string(ServiceState state) noexcept {
    switch (state) {
        case ServiceState::Registered:
            return "Registered";
        case ServiceState::Starting:
            return "Starting";
        case ServiceState::Running:
            return "Running";
        case ServiceState::Degraded:
            return "Degraded";
        case ServiceState::Stopped:
            return "Stopped";
        case ServiceState::Failed:
            return "Failed";
    }
    return "Unknown";
}

class ServiceCoordinator {
public:
    ServiceCoordinator() = default;
    ServiceCoordinator(const ServiceCoordinator&) = delete;
    ServiceCoordinator& operator=(const ServiceCoordinator&) = delete;
    ServiceCoordinator(ServiceCoordinator&&) = delete;
    ServiceCoordinator& operator=(ServiceCoordinator&&) = delete;

    VoidResult register_service(ServiceDescriptor descriptor);
    VoidResult start_service(const ServiceId& id);
    VoidResult mark_degraded(const ServiceId& id, std::string detail);
    VoidResult mark_failed(const ServiceId& id, std::string detail);
    VoidResult stop_service(const ServiceId& id);

    // Validates that all declared dependencies exist, contain no cycles, and that no
    // essential_for_baseline service depends transitively on an AiDependency::Required service.
    [[nodiscard]] VoidResult validate_graph() const;

    [[nodiscard]] std::optional<ServiceStatus> status_of(const ServiceId& id) const;
    [[nodiscard]] std::vector<ServiceStatus> list_services() const;

    // True when every service marked essential_for_baseline is Running or Degraded,
    // independent of optional AI-dependent services.
    [[nodiscard]] bool is_essential_core_operational() const noexcept;

    // True only when every essential_for_baseline service is strictly Running.
    [[nodiscard]] bool are_all_essential_services_healthy() const noexcept;

private:
    [[nodiscard]] VoidResult validate_service_subgraph_locked(const ServiceId& root_id) const;
    void cascade_state_locked(
        const ServiceId& root_id,
        ServiceState new_state,
        const std::string& reason_prefix
    );

    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, ServiceStatus> services_;
};

} // namespace mindweave::core
