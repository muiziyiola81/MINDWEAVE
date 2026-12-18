#pragma once

#include "mindweave/core/audit.hpp"
#include "mindweave/core/result.hpp"
#include "mindweave/core/service_registry.hpp"
#include "mindweave/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mindweave::core {

struct ServiceMessage {
    MessageId id;
    CorrelationId correlation_id;
    ServiceId source_service;
    ServiceId target_service;
    OrganisationId organisation_id;
    std::optional<AccountId> actor_account_id;
    std::string topic;
    std::string payload;
    Timestamp timestamp{};
};

struct ServiceResponse {
    MessageId request_id;
    CorrelationId correlation_id;
    ServiceId responder_service;
    std::string payload;
    Timestamp timestamp{};
};

struct DeadLetterEntry {
    ServiceMessage message;
    ErrorCode error_code{ErrorCode::None};
    std::string reason;
    Timestamp recorded_at{};
};

using ServiceRequestHandler = std::function<Result<std::string>(const ServiceMessage&)>;
using ServiceEventHandler = std::function<VoidResult(const ServiceMessage&)>;

class ServiceBus {
public:
    static constexpr std::size_t kDefaultMaxQueueDepth = 1024;

    ServiceBus(
        const ServiceCoordinator& coordinator,
        IAuditSink* audit_sink = nullptr,
        std::size_t max_queue_depth = kDefaultMaxQueueDepth
    );

    ServiceBus(const ServiceBus&) = delete;
    ServiceBus& operator=(const ServiceBus&) = delete;
    ServiceBus(ServiceBus&&) = delete;
    ServiceBus& operator=(ServiceBus&&) = delete;

    VoidResult register_handler(
        const ServiceId& service_id,
        std::string topic,
        ServiceRequestHandler handler
    );
    void unregister_handlers(const ServiceId& service_id);

    Result<ServiceResponse> send_request(ServiceMessage message);

    Result<std::uint64_t> subscribe(
        ServiceId subscriber_service,
        std::string topic,
        ServiceEventHandler handler
    );
    void unsubscribe(std::uint64_t subscription_id);

    // Enqueues an event into the bounded delivery queue; rejects with QueueFull and records
    // a dead letter if capacity is exceeded.
    VoidResult enqueue_event(ServiceMessage message);

    // Dispatches all currently queued events; returns the number of successful deliveries.
    Result<std::size_t> flush_events();

    [[nodiscard]] std::size_t pending_event_count() const;
    [[nodiscard]] std::vector<DeadLetterEntry> dead_letters() const;
    void clear_dead_letters();

private:
    struct Subscription {
        std::uint64_t id{0};
        ServiceId subscriber_service;
        std::string topic;
        ServiceEventHandler handler;
    };

    [[nodiscard]] std::string next_message_id_locked();
    [[nodiscard]] bool is_service_reachable(const ServiceId& service_id) const;
    void record_dead_letter(
        ServiceMessage message,
        ErrorCode code,
        std::string reason
    );

    const ServiceCoordinator& coordinator_;
    IAuditSink* audit_sink_{nullptr};
    std::size_t max_queue_depth_{kDefaultMaxQueueDepth};

    mutable std::shared_mutex routing_mutex_;
    std::unordered_map<std::string, ServiceRequestHandler> request_handlers_;
    std::unordered_map<std::uint64_t, Subscription> subscriptions_;
    std::uint64_t next_subscription_id_{1};

    mutable std::mutex queue_mutex_;
    std::uint64_t next_message_seq_{1};
    std::deque<ServiceMessage> event_queue_;
    std::vector<DeadLetterEntry> dead_letters_;
};

} // namespace mindweave::core
