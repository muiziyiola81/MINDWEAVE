#pragma once

#include "mindweave/org_model/entities.hpp"

#include <string>
#include <vector>

namespace mindweave::org_model {

enum class ValidationSeverity {
    Warning,
    Error
};

struct ValidationIssue {
    ValidationSeverity severity{ValidationSeverity::Error};
    std::string code;
    EntityRef entity;
    std::string message;
};

struct ValidationReport {
    bool valid{true};
    std::size_t error_count{0};
    std::size_t warning_count{0};
    std::size_t unconfirmed_capability_count{0};
    std::size_t undetermined_capability_count{0};
    std::size_t unimplemented_required_count{0};
    std::size_t open_clarification_count{0};
    std::vector<ValidationIssue> issues;
};

[[nodiscard]] ValidationReport validate_organisational_model(const OrganisationalModel& model);

} // namespace mindweave::org_model
