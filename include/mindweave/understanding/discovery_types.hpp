#pragma once

#include "mindweave/core/types.hpp"
#include "mindweave/org_model/entities.hpp"
#include "mindweave/org_model/integration.hpp"
#include "mindweave/org_model/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mindweave::understanding {

// Epistemic classification preserving strict separation between facts,
// declared requirements, AI suggestions, unknowns, contradictions, and assumptions.
enum class KnowledgeKind {
    Fact,
    DeclaredRequirement,
    PotentialRequirement,
    ExplicitExclusion,
    Unknown,
    Ambiguity,
    Contradiction,
    UnverifiedAssumption
};

[[nodiscard]] constexpr std::string_view to_string(KnowledgeKind kind) noexcept {
    switch (kind) {
        case KnowledgeKind::Fact:
            return "Fact";
        case KnowledgeKind::DeclaredRequirement:
            return "DeclaredRequirement";
        case KnowledgeKind::PotentialRequirement:
            return "PotentialRequirement";
        case KnowledgeKind::ExplicitExclusion:
            return "ExplicitExclusion";
        case KnowledgeKind::Unknown:
            return "Unknown";
        case KnowledgeKind::Ambiguity:
            return "Ambiguity";
        case KnowledgeKind::Contradiction:
            return "Contradiction";
        case KnowledgeKind::UnverifiedAssumption:
            return "UnverifiedAssumption";
    }
    return "Unknown";
}

enum class QuestionImportance {
    Essential,
    Important,
    Optional
};

[[nodiscard]] constexpr std::string_view to_string(QuestionImportance importance) noexcept {
    switch (importance) {
        case QuestionImportance::Essential:
            return "Essential";
        case QuestionImportance::Important:
            return "Important";
        case QuestionImportance::Optional:
            return "Optional";
    }
    return "Unknown";
}

enum class AnswerType {
    YesNo,
    SingleChoice,
    MultiChoice,
    Text,
    Structured
};

[[nodiscard]] constexpr std::string_view to_string(AnswerType type) noexcept {
    switch (type) {
        case AnswerType::YesNo:
            return "YesNo";
        case AnswerType::SingleChoice:
            return "SingleChoice";
        case AnswerType::MultiChoice:
            return "MultiChoice";
        case AnswerType::Text:
            return "Text";
        case AnswerType::Structured:
            return "Structured";
    }
    return "Unknown";
}

enum class QuestionStatus {
    Open,
    Answered,
    Superseded,
    NotApplicable,
    AwaitingVerification,
    Contradictory
};

[[nodiscard]] constexpr std::string_view to_string(QuestionStatus status) noexcept {
    switch (status) {
        case QuestionStatus::Open:
            return "Open";
        case QuestionStatus::Answered:
            return "Answered";
        case QuestionStatus::Superseded:
            return "Superseded";
        case QuestionStatus::NotApplicable:
            return "NotApplicable";
        case QuestionStatus::AwaitingVerification:
            return "AwaitingVerification";
        case QuestionStatus::Contradictory:
            return "Contradictory";
    }
    return "Unknown";
}

// Structured onboarding input capturing up to 15 organisational dimensions.
// Every field beyond organisation_id/name/description is intentionally optional:
// MINDWEAVE never assumes every field applies to every organisation.
struct OrganisationOnboardingProfile {
    core::OrganisationId organisation_id;
    core::AccountId initiating_actor_id;

    std::string organisation_name;
    std::string description;
    std::optional<std::string> purpose_and_mission;
    std::vector<std::string> main_activities_and_services;
    std::vector<std::string> goals_and_objectives;
    std::optional<std::string> operating_model;
    std::optional<std::string> funding_and_financial_model;
    std::optional<std::string> organisational_structure;
    std::vector<std::string> departments_divisions_and_branches;
    std::vector<std::string> employees_and_roles;
    std::vector<std::string> stakeholders; // customers, patients, students, members, citizens, etc.
    std::vector<std::string> operational_processes;
    std::vector<std::string> technology_and_equipment;
    std::vector<std::string> regulatory_and_governance_requirements;
    std::vector<std::string> explicit_exclusions_and_constraints;

    // Optional explicit attributes for domain-specific declarations without hardcoding categories.
    org_model::AttributeMap custom_attributes;
};

struct KnowledgeItem {
    std::string id;
    KnowledgeKind kind{KnowledgeKind::Unknown};
    std::string topic; // e.g., "financial.billing", "structure.branches", "records.digital"
    std::string statement;
    org_model::InformationOrigin origin{org_model::InformationOrigin::AiSuggested};
    std::string source_ref; // e.g., "onboarding.description", "answer:q-fin-billing#r1"
    std::optional<std::string> related_capability_key;
    bool requires_human_confirmation{false};
    bool human_confirmed{false};
    std::vector<std::string> conflicting_item_ids;
    std::vector<std::string> supporting_evidence;
};

struct CapabilityDependency {
    std::string capability_key;
    std::string depends_on_key;
    std::string reason;
    org_model::InformationOrigin origin{org_model::InformationOrigin::SystemDerived};
};

struct AnswerValue {
    std::optional<bool> bool_value;
    std::optional<std::string> selected_option;
    std::vector<std::string> selected_options;
    std::optional<std::string> text_value;
    std::map<std::string, std::string> structured_fields;

    [[nodiscard]] static AnswerValue yes_no(bool v) {
        AnswerValue a;
        a.bool_value = v;
        return a;
    }
    [[nodiscard]] static AnswerValue single_choice(std::string choice) {
        AnswerValue a;
        a.selected_option = std::move(choice);
        return a;
    }
    [[nodiscard]] static AnswerValue multi_choice(std::vector<std::string> choices) {
        AnswerValue a;
        a.selected_options = std::move(choices);
        return a;
    }
    [[nodiscard]] static AnswerValue text(std::string val) {
        AnswerValue a;
        a.text_value = std::move(val);
        return a;
    }
    [[nodiscard]] static AnswerValue structured(std::map<std::string, std::string> fields) {
        AnswerValue a;
        a.structured_fields = std::move(fields);
        return a;
    }
};

struct AnswerRecord {
    std::string question_id;
    AnswerValue value;
    core::AccountId answered_by;
    org_model::InformationOrigin origin{org_model::InformationOrigin::HumanConfirmed};
    core::Timestamp answered_at{};
    std::uint64_t revision{1};
    std::string normalized_summary;
    bool active{true}; // false when superseded by a newer revision for the same question
};

struct ClarificationQuestion {
    std::string id;
    std::string text;
    std::string reason;
    std::string related_capability_key;
    std::string related_decision;
    QuestionImportance importance{QuestionImportance::Important};
    bool mandatory{false};
    bool conditional{false};
    std::optional<std::string> triggered_by_question_id;
    std::string condition_summary;
    AnswerType answer_type{AnswerType::Text};
    std::vector<std::string> allowed_options;
    std::vector<std::string> required_structured_keys;
    QuestionStatus status{QuestionStatus::Open};
    org_model::InformationOrigin origin{org_model::InformationOrigin::SystemDerived};
    std::uint64_t revision{1};
    std::optional<AnswerRecord> latest_answer;
    std::string status_reason;
};

struct ContradictionRecord {
    std::string id;
    std::string topic;
    std::string description;
    std::vector<std::string> conflicting_sources;
    std::optional<std::string> related_capability_key;
    bool resolved{false};
    std::string resolution_summary;
    std::optional<core::AccountId> resolved_by;
    std::optional<core::Timestamp> resolved_at;
};

struct DiscoveryDecisionTrace {
    std::string capability_key;
    org_model::CapabilityStatus status{org_model::CapabilityStatus::Undetermined};
    org_model::InformationOrigin origin{org_model::InformationOrigin::AiSuggested};
    std::string reason;
    std::vector<std::string> evidence_sources;
};

struct CompletenessItem {
    std::string id;
    std::string topic;
    std::string description;
    std::optional<std::string> related_question_id;
    std::optional<std::string> related_capability_key;
};

// Multi-dimensional readiness report (intentionally NOT a bare percentage).
struct DiscoveryCompletenessReport {
    std::vector<CompletenessItem> essential_missing;
    std::vector<CompletenessItem> important_non_blocking;
    std::vector<CompletenessItem> optional_open;
    std::vector<CompletenessItem> not_applicable;
    std::vector<CompletenessItem> awaiting_verification;
    std::vector<CompletenessItem> contradictions_blocking;

    bool ready_for_model_construction{false};
    bool ready_for_human_approval{false};
    std::vector<std::string> blocking_reasons;
    std::vector<std::string> sufficiency_conditions;
    std::string summary;
};

struct DiscoveryAnalysis {
    org_model::ModelProposal proposal;
    std::vector<KnowledgeItem> knowledge_items;
    std::vector<CapabilityDependency> capability_dependencies;
    std::vector<ContradictionRecord> contradictions;
    std::vector<ClarificationQuestion> active_questions;
    std::vector<ClarificationQuestion> all_questions;
    std::vector<DiscoveryDecisionTrace> decision_traces;
    DiscoveryCompletenessReport completeness;

    bool detects_free_service_model{false};
    bool detects_billing_required{false};
    bool detects_mixed_funding{false};
    bool description_too_vague{false};
    std::vector<std::string> detected_signals;
    std::vector<std::string> ambiguities;
};

struct DiscoverySession {
    std::string session_id;
    core::OrganisationId organisation_id;
    core::AccountId owner_actor_id;
    std::uint64_t iteration{0};
    core::Timestamp created_at{};
    core::Timestamp updated_at{};

    OrganisationOnboardingProfile onboarding;
    std::map<std::string, AnswerRecord> current_answers;
    std::vector<AnswerRecord> answer_history;
    std::map<std::string, ClarificationQuestion> question_registry;
    std::map<std::string, ContradictionRecord> resolved_contradictions;
    // Human-only confirmation decisions keyed by capability_key:
    // true = confirmed excluded, false = confirmed NOT excluded (override AI exclusion).
    std::map<std::string, bool> human_exclusion_decisions;
    std::map<std::string, core::AccountId> human_exclusion_actors;
    std::map<std::string, std::string> human_exclusion_rationales;

    DiscoveryAnalysis latest_analysis;
};

// Lightweight canonical view of extracted evidence shared across gap evaluators.
struct DiscoveryKnowledgeContext {
    std::string normalized_corpus;
    std::string normalized_exclusions;
    std::string normalized_funding;
    std::string normalized_structure;
    std::string normalized_processes;
    std::string normalized_technology;
    std::string normalized_governance;
    std::string normalized_stakeholders;
    std::string normalized_workforce;
    std::size_t substantive_token_count{0};

    // Tri-state signals resolved from explicit human answers first, then onboarding statements.
    // std::nullopt means genuinely unknown / not yet determined.
    std::optional<bool> is_free_service;
    std::optional<bool> billing_required;
    std::optional<bool> accepts_insurance;
    std::optional<bool> receives_government_funding;
    std::optional<bool> receives_grants_or_donations;
    std::optional<bool> tuition_required;
    std::optional<bool> multi_branch;
    std::optional<bool> electronic_records;
    std::optional<bool> mixed_staffing; // permanent + temporary/contract staff
    std::optional<bool> regulated_compliance;
    std::optional<bool> requires_inventory_or_supply_chain;
    std::optional<bool> requires_equipment_calibration;
    std::optional<bool> requires_approval_workflows;

    // Context indicators (do NOT imply billing or fixed templates — only guide relevant gaps).
    bool mentions_clinical_domain{false};
    bool mentions_education_domain{false};
    bool mentions_research_domain{false};
    bool mentions_production_domain{false};
    bool mentions_funding_ambiguity{false};
    bool description_too_vague{false};
};

} // namespace mindweave::understanding
