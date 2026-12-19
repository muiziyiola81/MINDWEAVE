#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/org_model/integration.hpp"
#include "mindweave/understanding/discovery_types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mindweave::understanding {

// Extension point allowing new discovery domains, organisational rules, or future
// external AI analyzers to plug into the iterative discovery loop without modifying
// core orchestration logic.
class IKnowledgeGapEvaluator {
public:
    virtual ~IKnowledgeGapEvaluator() = default;

    [[nodiscard]] virtual std::string evaluator_id() const = 0;

    // Evaluates the current session and extracted knowledge context, emitting relevant
    // knowledge items, capability dependencies, conditional questions, and contradictions.
    // Implementations must never mark inferred facts as HumanConfirmed or RequiredConfirmed.
    virtual void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& context,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>& dependencies_out,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>& contradictions_out
    ) const = 0;
};

// Validates a submitted AnswerValue against a ClarificationQuestion's AnswerType,
// allowed options, and required structured keys.
[[nodiscard]] core::Result<std::string> validate_and_summarize_answer(
    const ClarificationQuestion& question,
    const AnswerValue& answer
);

// Builds a structured, human-readable CompletenessReport explaining exact readiness
// conditions and blockers rather than relying on a single percentage score.
[[nodiscard]] DiscoveryCompletenessReport assess_discovery_completeness(
    const DiscoverySession& session,
    const std::vector<KnowledgeItem>& knowledge_items,
    const std::vector<ClarificationQuestion>& questions,
    const std::vector<ContradictionRecord>& contradictions
);

// Adaptive Organisational Discovery Engine.
// Supports iterative, gap-driven onboarding for organisations MINDWEAVE has never
// encountered before, without assuming fixed industry templates or converting AI
// inferences into human-confirmed facts.
class AdaptiveDiscoveryEngine {
public:
    AdaptiveDiscoveryEngine();

    // Registers an additional gap evaluator (e.g., custom domain or local/LLM analyzer).
    void register_evaluator(std::shared_ptr<IKnowledgeGapEvaluator> evaluator);

    // Starts a new discovery session from structured onboarding data and executes iteration 1.
    [[nodiscard]] core::Result<DiscoverySession> start_session(
        std::string session_id,
        OrganisationOnboardingProfile onboarding
    ) const;

    // Updates onboarding details on an existing session (preserving recorded answers)
    // and re-runs discovery analysis.
    core::VoidResult update_onboarding(
        DiscoverySession& session,
        OrganisationOnboardingProfile onboarding
    ) const;

    // Executes the full iterative answer workflow:
    // 1. Validate answer against question type/options/schema
    // 2. Store answer with provenance and preserve revision history
    // 3. Update organisation knowledge
    // 4. Reanalyse all supplied information and answers
    // 5. Recalculate knowledge gaps and contradictions
    // 6. Generate newly unlocked conditional follow-up questions
    // 7. Mark obsolete previously generated questions as Superseded/NotApplicable
    // 8. Rebuild ModelProposal (preserving AiSuggested vs HumanConfirmed provenance)
    core::VoidResult submit_answer(
        DiscoverySession& session,
        const std::string& question_id,
        AnswerValue answer,
        const core::AccountId& actor_id,
        org_model::InformationOrigin origin = org_model::InformationOrigin::HumanConfirmed
    ) const;

    // Explicitly confirms or rejects an AI-suggested exclusion.
    // Non-human origins are deterministically rejected with HumanAuthorityRequired.
    core::VoidResult confirm_exclusion(
        DiscoverySession& session,
        const std::string& capability_key,
        bool confirmed_excluded,
        const core::AccountId& actor_id,
        org_model::InformationOrigin origin,
        std::string rationale
    ) const;

    // Resolves a detected contradiction with explicit human provenance.
    core::VoidResult resolve_contradiction(
        DiscoverySession& session,
        const std::string& contradiction_id,
        const core::AccountId& actor_id,
        org_model::InformationOrigin origin,
        std::string resolution_summary,
        std::optional<std::string> preferred_answer_question_id = std::nullopt,
        std::optional<AnswerValue> preferred_answer = std::nullopt
    ) const;

    // Re-runs analysis, gap calculation, completeness assessment, and proposal generation.
    core::VoidResult reassess(DiscoverySession& session) const;

    // Produces an org_model::ModelProposal suitable for IOrganisationUnderstandingConsumer.
    // Never marks inferred items RequiredConfirmed and never self-approves a model.
    [[nodiscard]] org_model::ModelProposal build_proposal(
        const DiscoverySession& session,
        const core::AccountId& proposing_actor_id
    ) const;

    // Submits the session's proposal to the Organisational Model consumer.
    core::VoidResult submit_proposal(
        const DiscoverySession& session,
        const core::AccountId& proposing_actor_id,
        org_model::IOrganisationUnderstandingConsumer& consumer
    ) const;

    // Helper: extracts the normalized knowledge context from onboarding + active answers.
    [[nodiscard]] DiscoveryKnowledgeContext extract_context(
        const DiscoverySession& session
    ) const;

private:
    std::vector<std::shared_ptr<IKnowledgeGapEvaluator>> evaluators_;
};

} // namespace mindweave::understanding
