#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace mindweave::core {

enum class ErrorCode {
    None = 0,
    InvalidArgument,
    NotFound,
    AlreadyExists,
    PermissionDenied,
    CrossOrganisationDenied,
    InactiveAccount,
    UnverifiedAccount,
    HumanAuthorityRequired,
    ConfigurationLocked,
    DependencyNotReady,
    CyclicDependency,
    InvalidStateTransition,
    LastAuthorityHolder,
    ServiceUnavailable,
    QueueFull,
    HandlerFailed
};

struct Error {
    ErrorCode code{ErrorCode::None};
    std::string message;
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::None:
            return "None";
        case ErrorCode::InvalidArgument:
            return "InvalidArgument";
        case ErrorCode::NotFound:
            return "NotFound";
        case ErrorCode::AlreadyExists:
            return "AlreadyExists";
        case ErrorCode::PermissionDenied:
            return "PermissionDenied";
        case ErrorCode::CrossOrganisationDenied:
            return "CrossOrganisationDenied";
        case ErrorCode::InactiveAccount:
            return "InactiveAccount";
        case ErrorCode::UnverifiedAccount:
            return "UnverifiedAccount";
        case ErrorCode::HumanAuthorityRequired:
            return "HumanAuthorityRequired";
        case ErrorCode::ConfigurationLocked:
            return "ConfigurationLocked";
        case ErrorCode::DependencyNotReady:
            return "DependencyNotReady";
        case ErrorCode::CyclicDependency:
            return "CyclicDependency";
        case ErrorCode::InvalidStateTransition:
            return "InvalidStateTransition";
        case ErrorCode::LastAuthorityHolder:
            return "LastAuthorityHolder";
        case ErrorCode::ServiceUnavailable:
            return "ServiceUnavailable";
        case ErrorCode::QueueFull:
            return "QueueFull";
        case ErrorCode::HandlerFailed:
            return "HandlerFailed";
    }
    return "Unknown";
}

template <typename T>
class [[nodiscard]] Result {
public:
    static Result ok(T value) {
        return Result(std::move(value));
    }

    static Result err(ErrorCode code, std::string message) {
        return Result(Error{code, std::move(message)});
    }

    static Result err(Error error) {
        return Result(std::move(error));
    }

    [[nodiscard]] bool has_value() const noexcept {
        return std::holds_alternative<T>(storage_);
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return has_value();
    }

    [[nodiscard]] const T& value() const& {
        return std::get<T>(storage_);
    }

    [[nodiscard]] T& value() & {
        return std::get<T>(storage_);
    }

    [[nodiscard]] T&& value() && {
        return std::get<T>(std::move(storage_));
    }

    [[nodiscard]] const T& value_or(const T& fallback) const& noexcept {
        return has_value() ? std::get<T>(storage_) : fallback;
    }

    [[nodiscard]] const Error& error() const& {
        return std::get<Error>(storage_);
    }

private:
    explicit Result(T value) : storage_(std::move(value)) {}
    explicit Result(Error error) : storage_(std::move(error)) {}

    std::variant<T, Error> storage_;
};

struct Unit {};

using VoidResult = Result<Unit>;

} // namespace mindweave::core
