#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/integration.hpp"

#include <string>
#include <vector>

namespace mindweave::understanding {

struct OrganisationDescriptionInput {
    core::OrganisationId organisation_id;
    core::AccountId proposing_actor_id;
    std::string organisation_name;
    std::string description_text;
    std::vector<std::string> stated_goals;
    std::vector<std::string> stated_exclusions;
};

struct UnderstandingAnalysis {
    org_model::ModelProposal proposal;
    bool detects_free_service_model{false};
    bool detects_billing_required{false};
    std::vector<std::string> detected_signals;
    std::vector<std::string> ambiguities;
};

// Pluggable provider interface allowing external AI models to contribute proposals later
// while deterministic MINDWEAVE code always enforces provenance and human confirmation.
class IUnderstandingProvider {
public:
    virtual ~IUnderstandingProvider() = default;
    virtual core::Result<UnderstandingAnalysis> analyze(
        const OrganisationDescriptionInput& input
    ) const = 0;
};

// Deterministic local Organisation Understanding Engine (Phase 5).
// Never assumes an industry template; extracts capabilities, explicit exclusions,
// financial signals, and ambiguity clarification questions strictly from supplied facts.
// Every emitted proposal carries InformationOrigin::AiSuggested and preserves uncertainty.
class OrganisationUnderstandingEngine final : public IUnderstandingProvider {
public:
    OrganisationUnderstandingEngine() = default;

    [[nodiscard]] core::Result<UnderstandingAnalysis> analyze(
        const OrganisationDescriptionInput& input
    ) const override;

    // Analyzes description and submits the sanitized proposal to IOrganisationUnderstandingConsumer.
    core::Result<UnderstandingAnalysis> analyze_and_submit(
        const OrganisationDescriptionInput& input,
        org_model::IOrganisationUnderstandingConsumer& consumer
    ) const;
};

} // namespace mindweave::understanding
