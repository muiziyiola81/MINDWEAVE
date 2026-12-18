#include "mindweave/core/service_bus.hpp"

#include <exception>
#include <utility>

namespace mindweave::core {

namespace {

[[nodiscard]] std::string handler_key(const ServiceId& service_id, std::string_view topic) {
    std::string key = service_id.value;
    key.push_back(kScopeDelimiter);
    key.append(topic);
    return key;
}

[[nodiscard]] VoidResult validate_message_base(const ServiceMessage& message) {
    if (!is_valid_key_part(message.source_service.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "ServiceMessage requires a valid source_service ID"
        );
    }
    if (!is_valid_key_part(message.organisation_id.value)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "ServiceMessage requires a valid organisation_id"
        );
    }
    if (!is_valid_key_part(message.topic)) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "ServiceMessage requires a valid topic"
        );
    }
    return VoidResult::ok(Unit{});
}

} // namespace

ServiceBus::ServiceBus(
    const ServiceCoordinator& coordinator,
    IAuditSink* audit_sink,
    std::size_t max_queue_depth
)
    : coordinator_(coordinator)
    , audit_sink_(audit_sink)
    , max_queue_depth_(max_queue_depth == 0U ? kDefaultMaxQueueDepth : max_queue_depth) {}

VoidResult ServiceBus::register_handler(
    const ServiceId& service_id,
    std::string topic,
    ServiceRequestHandler handler
) {
    if (!is_valid_key_part(service_id.value) || !is_valid_key_part(topic) || !handler) {
        return VoidResult::err(
            ErrorCode::InvalidArgument,
            "Service ID, topic, and handler callback are required"
        );
    }
    if (!coordinator_.status_of(service_id).has_value()) {
        return VoidResult::err(
            ErrorCode::NotFound,
            "Cannot register handler for unregistered service '" + service_id.value + "'"
        );
    }

    std::unique_lock lock(routing_mutex_);
    const std::string key = handler_key(service_id, topic);
    if (request_handlers_.contains(key)) {
        return VoidResult::err(
            ErrorCode::AlreadyExists,
            "Handler already registered for service '" + service_id.value +
                "' and topic '" + topic + "'"
        );
    }

    request_handlers_.emplace(key, std::move(handler));
    return VoidResult::ok(Unit{});
}

void ServiceBus::unregister_handlers(const ServiceId& service_id) {
    const std::string prefix = service_id.value + kScopeDelimiter;
    std::unique_lock lock(routing_mutex_);
    for (auto it = request_handlers_.begin(); it != request_handlers_.end();) {
        if (it->first.starts_with(prefix)) {
            it = request_handlers_.erase(it);
        } else {
            ++it;
        }
    }
}

Result<ServiceResponse> ServiceBus::send_request(ServiceMessage message) {
    if (auto base_res = validate_message_base(message); !base_res) {
        return Result<ServiceResponse>::err(base_res.error());
    }
    if (!is_valid_key_part(message.target_service.value)) {
        return Result<ServiceResponse>::err(
            ErrorCode::InvalidArgument,
            "Request message requires a valid target_service ID"
        );
    }

    {
        std::lock_guard qlock(queue_mutex_);
        if (message.id.empty()) {
            message.id = MessageId{next_message_id_locked()};
        }
        if (message.correlation_id.empty()) {
            message.correlation_id = CorrelationId{message.id.value};
        }
    }
    if (message.timestamp == Timestamp{}) {
        message.timestamp = now_utc();
    }

    if (!is_service_reachable(message.target_service)) {
        const std::string reason =
            "Target service '" + message.target_service.value + "' is unavailable";
        record_dead_letter(message, ErrorCode::ServiceUnavailable, reason);
        return Result<ServiceResponse>::err(ErrorCode::ServiceUnavailable, reason);
    }

    ServiceRequestHandler handler;
    {
        std::shared_lock lock(routing_mutex_);
        const auto it = request_handlers_.find(handler_key(message.target_service, message.topic));
        if (it == request_handlers_.end()) {
            const std::string reason =
                "No handler registered for target '" + message.target_service.value +
                "' topic '" + message.topic + "'";
            lock.unlock();
            record_dead_letter(message, ErrorCode::NotFound, reason);
            return Result<ServiceResponse>::err(ErrorCode::NotFound, reason);
        }
        handler = it->second;
    }

    try {
        auto result = handler(message);
        if (!result) {
            record_dead_letter(message, result.error().code, result.error().message);
            return Result<ServiceResponse>::err(result.error());
        }
        return Result<ServiceResponse>::ok(ServiceResponse{
            .request_id = message.id,
            .correlation_id = message.correlation_id,
            .responder_service = message.target_service,
            .payload = std::move(result).value(),
            .timestamp = now_utc(),
        });
    } catch (const std::exception& ex) {
        const std::string reason = std::string{"Handler threw exception: "} + ex.what();
        record_dead_letter(message, ErrorCode::HandlerFailed, reason);
        return Result<ServiceResponse>::err(ErrorCode::HandlerFailed, reason);
    } catch (...) {
        const std::string reason = "Handler threw unknown exception";
        record_dead_letter(message, ErrorCode::HandlerFailed, reason);
        return Result<ServiceResponse>::err(ErrorCode::HandlerFailed, reason);
    }
}

Result<std::uint64_t> ServiceBus::subscribe(
    ServiceId subscriber_service,
    std::string topic,
    ServiceEventHandler handler
) {
    if (!is_valid_key_part(subscriber_service.value) || !is_valid_key_part(topic) || !handler) {
        return Result<std::uint64_t>::err(
            ErrorCode::InvalidArgument,
            "Subscriber service ID, topic, and handler are required"
        );
    }
    if (!coordinator_.status_of(subscriber_service).has_value()) {
        return Result<std::uint64_t>::err(
            ErrorCode::NotFound,
            "Cannot subscribe unregistered service '" + subscriber_service.value + "'"
        );
    }

    std::unique_lock lock(routing_mutex_);
    const std::uint64_t id = next_subscription_id_++;
    subscriptions_.emplace(
        id,
        Subscription{
            .id = id,
            .subscriber_service = std::move(subscriber_service),
            .topic = std::move(topic),
            .handler = std::move(handler),
        }
    );
    return Result<std::uint64_t>::ok(id);
}

void ServiceBus::unsubscribe(std::uint64_t subscription_id) {
    std::unique_lock lock(routing_mutex_);
    subscriptions_.erase(subscription_id);
}

VoidResult ServiceBus::enqueue_event(ServiceMessage message) {
    if (auto base_res = validate_message_base(message); !base_res) {
        return base_res;
    }

    bool overflow = false;
    std::string overflow_reason;
    {
        std::lock_guard lock(queue_mutex_);
        if (message.id.empty()) {
            message.id = MessageId{next_message_id_locked()};
        }
        if (message.correlation_id.empty()) {
            message.correlation_id = CorrelationId{message.id.value};
        }
        if (message.timestamp == Timestamp{}) {
            message.timestamp = now_utc();
        }
        if (event_queue_.size() >= max_queue_depth_) {
            overflow = true;
            overflow_reason =
                "ServiceBus event queue exceeded max depth of " +
                std::to_string(max_queue_depth_);
        } else {
            event_queue_.push_back(std::move(message));
        }
    }
    if (overflow) {
        record_dead_letter(std::move(message), ErrorCode::QueueFull, overflow_reason);
        return VoidResult::err(ErrorCode::QueueFull, overflow_reason);
    }
    return VoidResult::ok(Unit{});
}

Result<std::size_t> ServiceBus::flush_events() {
    std::deque<ServiceMessage> batch;
    {
        std::lock_guard lock(queue_mutex_);
        batch.swap(event_queue_);
    }

    std::size_t delivered = 0;
    for (const auto& msg : batch) {
        std::vector<Subscription> matched;
        {
            std::shared_lock lock(routing_mutex_);
            for (const auto& [unused_id, sub] : subscriptions_) {
                (void)unused_id;
                if (sub.topic == msg.topic) {
                    matched.push_back(sub);
                }
            }
        }

        if (matched.empty()) {
            continue;
        }

        for (const auto& sub : matched) {
            if (!is_service_reachable(sub.subscriber_service)) {
                record_dead_letter(
                    msg,
                    ErrorCode::ServiceUnavailable,
                    "Subscriber service '" + sub.subscriber_service.value + "' is unavailable"
                );
                continue;
            }
            try {
                auto res = sub.handler(msg);
                if (!res) {
                    record_dead_letter(msg, res.error().code, res.error().message);
                } else {
                    ++delivered;
                }
            } catch (const std::exception& ex) {
                record_dead_letter(
                    msg,
                    ErrorCode::HandlerFailed,
                    std::string{"Event handler threw exception: "} + ex.what()
                );
            } catch (...) {
                record_dead_letter(
                    msg,
                    ErrorCode::HandlerFailed,
                    "Event handler threw unknown exception"
                );
            }
        }
    }

    return Result<std::size_t>::ok(delivered);
}

std::size_t ServiceBus::pending_event_count() const {
    std::lock_guard lock(queue_mutex_);
    return event_queue_.size();
}

std::vector<DeadLetterEntry> ServiceBus::dead_letters() const {
    std::lock_guard lock(queue_mutex_);
    return dead_letters_;
}

void ServiceBus::clear_dead_letters() {
    std::lock_guard lock(queue_mutex_);
    dead_letters_.clear();
}

std::string ServiceBus::next_message_id_locked() {
    return "msg-" + std::to_string(next_message_seq_++);
}

bool ServiceBus::is_service_reachable(const ServiceId& service_id) const {
    const auto status = coordinator_.status_of(service_id);
    if (!status.has_value()) {
        return false;
    }
    return status->state == ServiceState::Running || status->state == ServiceState::Degraded;
}

void ServiceBus::record_dead_letter(
    ServiceMessage message,
    ErrorCode code,
    std::string reason
) {
    {
        std::lock_guard lock(queue_mutex_);
        dead_letters_.push_back(DeadLetterEntry{
            .message = message,
            .error_code = code,
            .reason = reason,
            .recorded_at = now_utc(),
        });
    }

    if (audit_sink_ != nullptr && is_valid_key_part(message.organisation_id.value)) {
        (void)audit_sink_->record(
            message.organisation_id,
            message.actor_account_id,
            "service_bus",
            "delivery_failed",
            message.topic,
            AuditOutcome::Failed,
            std::string{to_string(code)} + ": " + reason
        );
    }
}

} // namespace mindweave::core
