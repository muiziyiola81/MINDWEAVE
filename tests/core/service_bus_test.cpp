#include "mindweave/core/audit.hpp"
#include "mindweave/core/service_bus.hpp"
#include "mindweave/core/service_registry.hpp"
#include "mindweave/core/universal_core.hpp"
#include "test_runner.hpp"

#include <stdexcept>
#include <string>

namespace {

using mindweave::core::AuditLog;
using mindweave::core::AiDependency;
using mindweave::core::CorrelationId;
using mindweave::core::ErrorCode;
using mindweave::core::OrganisationId;
using mindweave::core::Result;
using mindweave::core::ServiceBus;
using mindweave::core::ServiceCoordinator;
using mindweave::core::ServiceDescriptor;
using mindweave::core::ServiceId;
using mindweave::core::ServiceMessage;
using mindweave::core::Unit;
using mindweave::core::UniversalCore;
using mindweave::core::VoidResult;

[[nodiscard]] ServiceMessage make_msg(
    std::string source,
    std::string target,
    std::string org_id,
    std::string topic,
    std::string payload = {},
    std::string correlation_id = {}
) {
    return ServiceMessage{
        .id = {},
        .correlation_id = CorrelationId{std::move(correlation_id)},
        .source_service = ServiceId{std::move(source)},
        .target_service = ServiceId{std::move(target)},
        .organisation_id = OrganisationId{std::move(org_id)},
        .actor_account_id = std::nullopt,
        .topic = std::move(topic),
        .payload = std::move(payload),
        .timestamp = {},
    };
}

MW_TEST(service_bus_request_response_and_builtin_health) {
    UniversalCore core;

    const auto health = core.send_service_request(
        make_msg("core.configuration", "core.service_bus", "org-bus", "core.health")
    );
    MW_EXPECT_TRUE(health.has_value());
    MW_EXPECT_EQ(health.value().payload, std::string{"operational"});
    MW_EXPECT_EQ(health.value().responder_service, ServiceId{"core.service_bus"});
    MW_EXPECT_TRUE(!health.value().correlation_id.empty());

    // Custom service handler preserves correlation ID and payload
    MW_EXPECT_TRUE(core.register_service_handler(
        ServiceId{"core.identity"},
        "identity.echo",
        [](const ServiceMessage& msg) -> Result<std::string> {
            return Result<std::string>::ok(msg.organisation_id.value + ":" + msg.payload);
        }
    ).has_value());

    const auto echo = core.send_service_request(
        make_msg("core.access", "core.identity", "org-bus", "identity.echo", "ping", "corr-123")
    );
    MW_EXPECT_TRUE(echo.has_value());
    MW_EXPECT_EQ(echo.value().correlation_id, CorrelationId{"corr-123"});
    MW_EXPECT_EQ(echo.value().payload, std::string{"org-bus:ping"});
}

MW_TEST(service_bus_failure_isolation_dead_letters_and_bounded_queue) {
    ServiceCoordinator coordinator;
    AuditLog audit;
    ServiceBus bus(coordinator, &audit, 2U);

    MW_EXPECT_TRUE(coordinator.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.sender"},
        .display_name = "Sender",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {},
    }).has_value());
    MW_EXPECT_TRUE(coordinator.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.worker"},
        .display_name = "Worker",
        .essential_for_baseline = true,
        .ai_dependency = AiDependency::None,
        .dependencies = {},
    }).has_value());
    MW_EXPECT_TRUE(coordinator.register_service(ServiceDescriptor{
        .id = ServiceId{"svc.down"},
        .display_name = "Down",
        .essential_for_baseline = false,
        .ai_dependency = AiDependency::Required,
        .dependencies = {},
    }).has_value());

    MW_EXPECT_TRUE(coordinator.start_service(ServiceId{"svc.sender"}).has_value());
    MW_EXPECT_TRUE(coordinator.start_service(ServiceId{"svc.worker"}).has_value());

    // Request to non-running service fails cleanly and creates a dead-letter + audit entry
    const auto unavailable = bus.send_request(
        make_msg("svc.sender", "svc.down", "org-dlq", "ai.infer")
    );
    MW_EXPECT_TRUE(!unavailable.has_value());
    MW_EXPECT_EQ(unavailable.error().code, ErrorCode::ServiceUnavailable);

    // Throwing handler is isolated and converted to HandlerFailed
    MW_EXPECT_TRUE(bus.register_handler(
        ServiceId{"svc.worker"},
        "boom",
        [](const ServiceMessage&) -> Result<std::string> {
            throw std::runtime_error("simulated handler crash");
        }
    ).has_value());
    const auto crash = bus.send_request(
        make_msg("svc.sender", "svc.worker", "org-dlq", "boom")
    );
    MW_EXPECT_TRUE(!crash.has_value());
    MW_EXPECT_EQ(crash.error().code, ErrorCode::HandlerFailed);

    // Bounded event queue rejects overflow cleanly
    int received = 0;
    const auto sub = bus.subscribe(
        ServiceId{"svc.worker"},
        "evt.ping",
        [&](const ServiceMessage&) -> VoidResult {
            ++received;
            return VoidResult::ok(Unit{});
        }
    );
    MW_EXPECT_TRUE(sub.has_value());

    MW_EXPECT_TRUE(bus.enqueue_event(
        make_msg("svc.sender", "", "org-dlq", "evt.ping")
    ).has_value());
    MW_EXPECT_TRUE(bus.enqueue_event(
        make_msg("svc.sender", "", "org-dlq", "evt.ping")
    ).has_value());
    const auto overflow = bus.enqueue_event(
        make_msg("svc.sender", "", "org-dlq", "evt.ping")
    );
    MW_EXPECT_TRUE(!overflow.has_value());
    MW_EXPECT_EQ(overflow.error().code, ErrorCode::QueueFull);

    const auto flushed = bus.flush_events();
    MW_EXPECT_TRUE(flushed.has_value());
    MW_EXPECT_EQ(flushed.value(), 2U);
    MW_EXPECT_EQ(received, 2);
    MW_EXPECT_EQ(bus.pending_event_count(), 0U);
    MW_EXPECT_EQ(bus.dead_letters().size(), 3U);
    MW_EXPECT_TRUE(audit.verify_integrity_chain());
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
