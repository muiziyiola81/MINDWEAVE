#include "mindweave/understanding/discovery_engine.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace mindweave::understanding {

namespace {

[[nodiscard]] std::string to_lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

[[nodiscard]] std::string trim(std::string_view sv) {
    std::size_t start = 0U;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1U]))) {
        --end;
    }
    return std::string{sv.substr(start, end - start)};
}

[[nodiscard]] bool contains_any(
    std::string_view haystack,
    std::initializer_list<std::string_view> needles
) {
    for (const auto n : needles) {
        if (haystack.find(n) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::size_t count_substantive_tokens(std::string_view sv) {
    static const std::unordered_set<std::string> kStopWords{
        "a", "an", "and", "are", "as", "at", "be", "by", "do", "for", "from", "help",
        "in", "is", "it", "of", "on", "or", "our", "people", "stuff", "that", "the",
        "things", "this", "to", "we", "with", "work"
    };
    std::size_t count = 0U;
    std::string tok;
    for (const char ch : sv) {
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            tok.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        } else if (!tok.empty()) {
            if (tok.size() >= 3U && !kStopWords.contains(tok)) {
                ++count;
            }
            tok.clear();
        }
    }
    if (!tok.empty() && tok.size() >= 3U && !kStopWords.contains(tok)) {
        ++count;
    }
    return count;
}

[[nodiscard]] std::string join_vec(const std::vector<std::string>& items, std::string_view sep = " ; ") {
    std::string out;
    for (std::size_t i = 0U; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(sep);
        }
        out.append(items[i]);
    }
    return out;
}

[[nodiscard]] bool is_human_origin(org_model::InformationOrigin origin) noexcept {
    return origin == org_model::InformationOrigin::HumanConfirmed ||
           origin == org_model::InformationOrigin::OrganisationDeclared;
}

[[nodiscard]] std::optional<bool> get_bool_answer(
    const DiscoverySession& session,
    const std::string& qid
) {
    const auto it = session.current_answers.find(qid);
    if (it == session.current_answers.end() || !it->second.active) {
        return std::nullopt;
    }
    return it->second.value.bool_value;
}

[[nodiscard]] std::optional<std::string> get_choice_answer(
    const DiscoverySession& session,
    const std::string& qid
) {
    const auto it = session.current_answers.find(qid);
    if (it == session.current_answers.end() || !it->second.active) {
        return std::nullopt;
    }
    return it->second.value.selected_option;
}

[[nodiscard]] std::optional<std::string> get_text_answer(
    const DiscoverySession& session,
    const std::string& qid
) {
    const auto it = session.current_answers.find(qid);
    if (it == session.current_answers.end() || !it->second.active) {
        return std::nullopt;
    }
    return it->second.value.text_value;
}

[[nodiscard]] bool has_active_answer(const DiscoverySession& session, const std::string& qid) {
    const auto it = session.current_answers.find(qid);
    return it != session.current_answers.end() && it->second.active;
}

[[nodiscard]] std::string answer_source_ref(const DiscoverySession& session, const std::string& qid) {
    const auto it = session.current_answers.find(qid);
    if (it == session.current_answers.end()) {
        return "answer:" + qid;
    }
    return "answer:" + qid + "#r" + std::to_string(it->second.revision);
}

void add_unique_signal(std::vector<std::string>& signals, const std::string& sig) {
    if (std::find(signals.begin(), signals.end(), sig) == signals.end()) {
        signals.push_back(sig);
    }
}

[[nodiscard]] std::string cap_id_for_key(std::string_view key) {
    std::string out = "cap-d-";
    for (const char ch : key) {
        out.push_back(ch == '.' ? '-' : ch);
    }
    return out;
}

[[nodiscard]] std::string format_question_context(const ClarificationQuestion& q) {
    std::ostringstream oss;
    oss << "[importance=" << to_string(q.importance)
        << "][mandatory=" << (q.mandatory ? "1" : "0")
        << "][conditional=" << (q.conditional ? "1" : "0")
        << "][type=" << to_string(q.answer_type)
        << "][status=" << to_string(q.status) << "] "
        << q.reason;
    if (!q.condition_summary.empty()) {
        oss << " (Condition: " << q.condition_summary << ")";
    }
    return oss.str();
}

KnowledgeItem make_knowledge(
    std::string id,
    KnowledgeKind kind,
    std::string topic,
    std::string statement,
    org_model::InformationOrigin origin,
    std::string source_ref,
    std::optional<std::string> cap_key = std::nullopt,
    bool requires_confirm = false,
    bool human_confirmed = false
) {
    KnowledgeItem item;
    item.id = std::move(id);
    item.kind = kind;
    item.topic = std::move(topic);
    item.statement = std::move(statement);
    item.origin = origin;
    item.source_ref = std::move(source_ref);
    item.related_capability_key = std::move(cap_key);
    item.requires_human_confirmation = requires_confirm;
    item.human_confirmed = human_confirmed;
    return item;
}

ClarificationQuestion make_question(
    std::string id,
    std::string text,
    std::string reason,
    std::string cap_key,
    std::string decision,
    QuestionImportance importance,
    bool mandatory,
    AnswerType type,
    std::vector<std::string> options = {},
    std::vector<std::string> required_keys = {},
    bool conditional = false,
    std::optional<std::string> parent_qid = std::nullopt,
    std::string condition_summary = ""
) {
    ClarificationQuestion q;
    q.id = std::move(id);
    q.text = std::move(text);
    q.reason = std::move(reason);
    q.related_capability_key = std::move(cap_key);
    q.related_decision = std::move(decision);
    q.importance = importance;
    q.mandatory = mandatory;
    q.conditional = conditional;
    q.triggered_by_question_id = std::move(parent_qid);
    q.condition_summary = std::move(condition_summary);
    q.answer_type = type;
    q.allowed_options = std::move(options);
    q.required_structured_keys = std::move(required_keys);
    q.status = QuestionStatus::Open;
    q.origin = org_model::InformationOrigin::SystemDerived;
    return q;
}

// ---------- Built-in Modular Gap Evaluators (non-hardcoded questionnaire) ----------

class FoundationalClarityEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.foundational"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>&,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>&
    ) const override {
        const auto& ob = session.onboarding;
        if (!ob.organisation_name.empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-org-name", KnowledgeKind::Fact, "identity.name",
                "Organisation name declared as '" + ob.organisation_name + "'",
                org_model::InformationOrigin::OrganisationDeclared, "onboarding.organisation_name"
            ));
        }

        if (ob.purpose_and_mission.has_value() && !trim(*ob.purpose_and_mission).empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-org-mission", KnowledgeKind::Fact, "identity.mission",
                "Purpose and mission: " + *ob.purpose_and_mission,
                org_model::InformationOrigin::OrganisationDeclared, "onboarding.purpose_and_mission"
            ));
        } else if (has_active_answer(session, "q-core-mission")) {
            knowledge_out.push_back(make_knowledge(
                "k-org-mission", KnowledgeKind::Fact, "identity.mission",
                "Purpose clarified: " + get_text_answer(session, "q-core-mission").value_or(""),
                org_model::InformationOrigin::HumanConfirmed, answer_source_ref(session, "q-core-mission"),
                std::nullopt, false, true
            ));
        }

        if (!ob.main_activities_and_services.empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-org-activities", KnowledgeKind::Fact, "operations.activities",
                "Declared activities: " + join_vec(ob.main_activities_and_services, ", "),
                org_model::InformationOrigin::OrganisationDeclared,
                "onboarding.main_activities_and_services"
            ));
        }

        if (!ob.stakeholders.empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-org-stakeholders", KnowledgeKind::Fact, "identity.stakeholders",
                "Declared stakeholders: " + join_vec(ob.stakeholders, ", "),
                org_model::InformationOrigin::OrganisationDeclared, "onboarding.stakeholders"
            ));
        }

        if (ctx.description_too_vague) {
            knowledge_out.push_back(make_knowledge(
                "k-vague-desc", KnowledgeKind::Ambiguity, "identity.description",
                "Supplied organisation description lacks sufficient operational detail for reliable modelling",
                org_model::InformationOrigin::SystemDerived, "onboarding.description",
                std::nullopt, true, false
            ));
            if (!ob.purpose_and_mission.has_value() || trim(*ob.purpose_and_mission).empty()) {
                questions_out.push_back(make_question(
                    "q-core-mission",
                    "What is the organisation's core mission and primary purpose?",
                    "The initial description is too brief or general to infer operating model requirements.",
                    "core.overview", "Define organisational mission",
                    QuestionImportance::Essential, true, AnswerType::Text
                ));
            }
            if (ob.main_activities_and_services.empty()) {
                questions_out.push_back(make_question(
                    "q-core-activities",
                    "What specific activities, services, or outputs does the organisation deliver day to day?",
                    "Operational modules and workflows must derive from real activities rather than assumptions.",
                    "ops.workflows", "Identify core operational activities",
                    QuestionImportance::Essential, true, AnswerType::Text
                ));
            }
            if (ob.stakeholders.empty()) {
                questions_out.push_back(make_question(
                    "q-core-stakeholders",
                    "Who are the primary stakeholders served (e.g., customers, patients, students, members, partner organisations)?",
                    "Stakeholder relationships determine required records, communications, and access boundaries.",
                    "records.case_management", "Identify served stakeholders",
                    QuestionImportance::Essential, true, AnswerType::MultiChoice,
                    {"customers", "patients", "students", "members", "citizens", "donors", "partners", "other"}
                ));
            }
        }
    }
};

class FinancialAndBillingEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.financial_billing"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>& dependencies_out,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>& contradictions_out
    ) const override {
        const auto billing_ans = get_bool_answer(session, "q-fin-billing-required");
        const auto mode_ans = get_choice_answer(session, "q-fin-model-type");
        const std::string cap_key = ctx.mentions_clinical_domain
                                        ? "patient.billing"
                                        : (ctx.mentions_education_domain ? "education.tuition_billing"
                                                                       : "finance.billing");

        // Record explicit contradiction if BOTH free/no-billing AND charging/billing appear in input
        // without an explicit mixed-funding declaration.
        const bool text_free = contains_any(ctx.normalized_corpus, {
            "no patient billing", "without patient billing", "without billing", "no billing",
            "entirely free", "free service", "free healthcare", "free education", "tuition-free",
            "no tuition", "do not charge", "no charge"
        }) || contains_any(ctx.normalized_exclusions, {
            "billing", "patient billing", "tuition billing", "payment", "invoicing", "charging"
        });
        const bool text_paid = contains_any(ctx.normalized_corpus, {
            "fee-for-service", "charge patients", "patient billing", "charge tuition",
            "tuition fee", "tuition fees", "subscription", "paid service", "invoicing",
            "invoice customers", "bill patients", "bill customers"
        });
        const bool mentions_mixed = contains_any(ctx.normalized_corpus, {
            "mixed funding", "hybrid funding", "some patients pay", "sliding scale",
            "subsidized and paid", "both free and paid", "free for eligible"
        }) || (mode_ans.has_value() && *mode_ans == "mixed");

        // Avoid false positive when "no patient billing" literally contains "patient billing"
        const bool positive_paid_outside_negation = [&]() {
            if (!text_paid) return false;
            std::string cleaned = ctx.normalized_corpus;
            for (const std::string_view neg : {
                     "no patient billing", "without patient billing", "no tuition billing",
                     "without billing", "no billing", "no invoicing", "without invoicing"
                 }) {
                std::size_t pos = 0U;
                while ((pos = cleaned.find(neg, pos)) != std::string::npos) {
                    cleaned.replace(pos, neg.size(), std::string(neg.size(), ' '));
                }
            }
            return contains_any(cleaned, {
                "fee-for-service", "charge patients", "patient billing", "charge tuition",
                "tuition fee", "tuition fees", "subscription", "paid service", "invoicing",
                "invoice customers", "bill patients", "bill customers", "payments"
            });
        }();

        if (text_free && positive_paid_outside_negation && !mentions_mixed &&
            !session.resolved_contradictions.contains("contra-fin-billing")) {
            ContradictionRecord cr;
            cr.id = "contra-fin-billing";
            cr.topic = "financial.billing";
            cr.description =
                "Information simultaneously states that services are free / exclude billing "
                "and that billing, fees, or charging are required.";
            cr.conflicting_sources = {"onboarding.description/funding", "onboarding.exclusions/goals"};
            cr.related_capability_key = cap_key;
            contradictions_out.push_back(cr);

            knowledge_out.push_back(make_knowledge(
                "k-contra-billing", KnowledgeKind::Contradiction, "financial.billing",
                cr.description, org_model::InformationOrigin::SystemDerived,
                "cross_field:financial.billing", cap_key, true, false
            ));
        }

        // Answer-vs-onboarding contradiction (e.g., onboarding says free, answer says charges without mixed)
        if (billing_ans.has_value() && *billing_ans && text_free && !mentions_mixed &&
            !session.resolved_contradictions.contains("contra-fin-billing-ans")) {
            ContradictionRecord cr;
            cr.id = "contra-fin-billing-ans";
            cr.topic = "financial.billing";
            cr.description =
                "Earlier onboarding declared free / no-billing services, but a subsequent answer "
                "confirmed direct billing is required.";
            cr.conflicting_sources = {"onboarding.description/exclusions", answer_source_ref(session, "q-fin-billing-required")};
            cr.related_capability_key = cap_key;
            contradictions_out.push_back(cr);

            knowledge_out.push_back(make_knowledge(
                "k-contra-billing-ans", KnowledgeKind::Contradiction, "financial.billing",
                cr.description, org_model::InformationOrigin::SystemDerived,
                answer_source_ref(session, "q-fin-billing-required"), cap_key, true, false
            ));
        }

        // Check human explicit exclusion decision first
        const auto excl_dec = session.human_exclusion_decisions.find(cap_key);
        const bool human_confirmed_excl = (excl_dec != session.human_exclusion_decisions.end() && excl_dec->second);
        const bool human_rejected_excl = (excl_dec != session.human_exclusion_decisions.end() && !excl_dec->second);

        if (human_confirmed_excl) {
            knowledge_out.push_back(make_knowledge(
                "k-fin-billing-excl", KnowledgeKind::ExplicitExclusion, "financial.billing",
                "Human confirmed exclusion of direct billing/charging capability '" + cap_key + "'",
                org_model::InformationOrigin::HumanConfirmed,
                "human_exclusion:" + cap_key, cap_key, false, true
            ));
        } else if (ctx.billing_required.has_value() && *ctx.billing_required) {
            knowledge_out.push_back(make_knowledge(
                "k-fin-billing-req",
                billing_ans.has_value() ? KnowledgeKind::DeclaredRequirement : KnowledgeKind::PotentialRequirement,
                "financial.billing",
                mentions_mixed
                    ? "Mixed funding model requires selective billing/invoicing for billable services"
                    : "Direct billing/invoicing indicated; awaiting human model confirmation",
                billing_ans.has_value() ? org_model::InformationOrigin::HumanConfirmed
                                        : org_model::InformationOrigin::AiSuggested,
                billing_ans.has_value() ? answer_source_ref(session, "q-fin-billing-required")
                                        : "onboarding.funding_and_financial_model",
                cap_key, !billing_ans.has_value(), billing_ans.has_value()
            ));
            dependencies_out.push_back(CapabilityDependency{
                .capability_key = cap_key,
                .depends_on_key = "treasury.accounting",
                .reason = "Billing and invoicing must post to balanced double-entry accounting records",
                .origin = org_model::InformationOrigin::SystemDerived,
            });
        } else if (ctx.is_free_service.has_value() && *ctx.is_free_service && !human_rejected_excl) {
            // Crucial: AI-inferred exclusion remains UNCONFIRMED until an authorised human confirms it.
            knowledge_out.push_back(make_knowledge(
                "k-fin-billing-excl", KnowledgeKind::ExplicitExclusion, "financial.billing",
                "Free-service / no-billing statement suggests excluding '" + cap_key +
                    "' (requires authorised human confirmation)",
                org_model::InformationOrigin::AiSuggested,
                "onboarding.description/exclusions", cap_key, true, false
            ));
        } else {
            knowledge_out.push_back(make_knowledge(
                "k-fin-billing-unknown", KnowledgeKind::Unknown, "financial.billing",
                "Financial charging/billing model has not been specified",
                org_model::InformationOrigin::SystemDerived, "gap:financial.billing",
                cap_key, true, false
            ));
            questions_out.push_back(make_question(
                "q-fin-billing-required",
                ctx.mentions_clinical_domain
                    ? "Does the organisation directly bill patients for any healthcare services?"
                    : (ctx.mentions_education_domain
                           ? "Does the educational institution charge tuition or direct student fees?"
                           : "Does this organisation directly bill recipients, clients, or customers for its services?"),
                "MINDWEAVE never assumes billing is required; confirming prevents unnecessary billing modules or missing revenue workflows.",
                cap_key, "Enable or exclude direct billing module",
                QuestionImportance::Essential, true, AnswerType::YesNo
            ));
        }

        // Mixed funding conditional follow-up
        if (mentions_mixed || (ctx.is_free_service.value_or(false) && ctx.billing_required.value_or(false))) {
            knowledge_out.push_back(make_knowledge(
                "k-fin-mixed", KnowledgeKind::Fact, "financial.mode",
                "Mixed funding model detected combining subsidized/free care with billed or third-party funding",
                org_model::InformationOrigin::AiSuggested, "analysis:mixed_funding",
                "treasury.accounting", false, false
            ));
            questions_out.push_back(make_question(
                "q-fin-mixed-rules",
                "How should free/subsidized services be separated from billable services in accounting?",
                "Mixed funding requires clear fee-waiver and cost-center accounting rules.",
                "treasury.accounting", "Configure mixed-funding allocation rules",
                QuestionImportance::Important, false, AnswerType::SingleChoice,
                {"separate_cost_centers", "eligibility_waivers", "service_line_split", "grant_offset"},
                {}, true, "q-fin-billing-required", "mixed funding detected"
            ));
        }

        // Financial arrangements overview when funding source is completely absent
        if (!ctx.receives_government_funding.has_value() &&
            !ctx.receives_grants_or_donations.has_value() &&
            !ctx.billing_required.value_or(false) &&
            !ctx.tuition_required.value_or(false) &&
            !mentions_mixed &&
            !has_active_answer(session, "q-fin-model-type")) {
            questions_out.push_back(make_question(
                "q-fin-model-type",
                "Which primary funding model sustains this organisation's operations?",
                "Even non-billing organisations need accurate budget, grant, or accounting capabilities.",
                "treasury.budgets", "Select financial operating model",
                QuestionImportance::Essential, true, AnswerType::SingleChoice,
                {"government_budget", "grants_and_donations", "fee_for_service", "tuition", "subscription", "mixed", "internal_budget"},
                {}
            ));
        }

        // Always record government funding and grant/donation capabilities for ANY organisation
        // that explicitly declares them (e.g., research labs, cooperatives, NGOs, hospitals, schools).
        if (ctx.receives_government_funding.value_or(false)) {
            knowledge_out.push_back(make_knowledge(
                "k-fin-gov", KnowledgeKind::DeclaredRequirement, "financial.government_funding",
                "Organisation receives government/public funding requiring budget and expenditure tracking",
                has_active_answer(session, "q-fin-gov-funding")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::OrganisationDeclared,
                has_active_answer(session, "q-fin-gov-funding")
                    ? answer_source_ref(session, "q-fin-gov-funding")
                    : "onboarding.funding_and_financial_model",
                "treasury.budgets", false, has_active_answer(session, "q-fin-gov-funding")
            ));
        } else if (!ctx.receives_government_funding.has_value() &&
                   (ctx.is_free_service.value_or(false) || ctx.mentions_clinical_domain || ctx.mentions_education_domain)) {
            questions_out.push_back(make_question(
                "q-fin-gov-funding",
                "Does the organisation receive government or public-sector funding?",
                "Public funding requires public budget reporting, compliance tracking, and non-billing accounting.",
                "treasury.budgets", "Determine public budget tracking requirement",
                QuestionImportance::Important, false, AnswerType::YesNo
            ));
        }

        if (ctx.receives_grants_or_donations.value_or(false)) {
            knowledge_out.push_back(make_knowledge(
                "k-fin-grants", KnowledgeKind::PotentialRequirement, "financial.grants",
                "Grant or donation funding indicated; restricted-fund tracking recommended",
                has_active_answer(session, "q-fin-grants-donations")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::AiSuggested,
                has_active_answer(session, "q-fin-grants-donations")
                    ? answer_source_ref(session, "q-fin-grants-donations")
                    : "onboarding.funding_and_financial_model",
                "finance.grants", !has_active_answer(session, "q-fin-grants-donations"),
                has_active_answer(session, "q-fin-grants-donations")
            ));
            dependencies_out.push_back(CapabilityDependency{
                .capability_key = "finance.grants",
                .depends_on_key = "treasury.budgets",
                .reason = "Grant tracking depends on organisational budget and cost-center accounting",
                .origin = org_model::InformationOrigin::SystemDerived,
            });
        } else if (!ctx.receives_grants_or_donations.has_value() &&
                   (ctx.is_free_service.value_or(false) || ctx.mentions_clinical_domain || ctx.mentions_education_domain)) {
            questions_out.push_back(make_question(
                "q-fin-grants-donations",
                "Does the organisation receive grants, philanthropic funding, or donations?",
                "Grant and donor funds typically need restricted-fund tracking and donor reporting even without billing.",
                "finance.grants", "Determine grant & donation tracking requirement",
                QuestionImportance::Important, false, AnswerType::YesNo
            ));
        }
    }
};

class InsuranceClaimsEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.insurance"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>& dependencies_out,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>& contradictions_out
    ) const override {
        // Relevant primarily for clinical/healthcare or organisations mentioning insurance.
        const bool insurance_mentioned = contains_any(ctx.normalized_corpus, {"insurance", "insurer", "claims", "reimbursement"});
        if (!ctx.mentions_clinical_domain && !insurance_mentioned && !has_active_answer(session, "q-ins-accepted")) {
            return;
        }

        // Check contradiction if excluded in onboarding but accepted in answer
        const bool excluded_insurance = contains_any(ctx.normalized_exclusions, {"insurance", "claims"});
        const auto ins_ans = get_bool_answer(session, "q-ins-accepted");
        if (excluded_insurance && ins_ans.has_value() && *ins_ans &&
            !session.resolved_contradictions.contains("contra-insurance")) {
            ContradictionRecord cr;
            cr.id = "contra-insurance";
            cr.topic = "financial.insurance";
            cr.description = "Exclusions list rejects insurance/claims, but answer confirms insurance is accepted.";
            cr.conflicting_sources = {"onboarding.explicit_exclusions", answer_source_ref(session, "q-ins-accepted")};
            cr.related_capability_key = "finance.insurance_claims";
            contradictions_out.push_back(cr);
            knowledge_out.push_back(make_knowledge(
                "k-contra-insurance", KnowledgeKind::Contradiction, "financial.insurance",
                cr.description, org_model::InformationOrigin::SystemDerived,
                answer_source_ref(session, "q-ins-accepted"), "finance.insurance_claims", true, false
            ));
        }

        if (!ctx.accepts_insurance.has_value()) {
            questions_out.push_back(make_question(
                "q-ins-accepted",
                "Does the organisation accept insurance claims or third-party payer reimbursements?",
                "Insurance claims require dedicated claim submission, payer coding, and reconciliation workflows.",
                "finance.insurance_claims", "Determine insurance claims capability",
                QuestionImportance::Important, false, AnswerType::YesNo
            ));
            return;
        }

        if (*ctx.accepts_insurance) {
            knowledge_out.push_back(make_knowledge(
                "k-ins-yes", KnowledgeKind::PotentialRequirement, "financial.insurance",
                "Organisation accepts insurance/third-party claims",
                has_active_answer(session, "q-ins-accepted")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::AiSuggested,
                has_active_answer(session, "q-ins-accepted")
                    ? answer_source_ref(session, "q-ins-accepted")
                    : "onboarding.description/funding",
                "finance.insurance_claims", !has_active_answer(session, "q-ins-accepted"),
                has_active_answer(session, "q-ins-accepted")
            ));
            dependencies_out.push_back(CapabilityDependency{
                .capability_key = "finance.insurance_claims",
                .depends_on_key = "treasury.accounting",
                .reason = "Insurance reimbursements reconcile against accounts receivable/ledger entries",
                .origin = org_model::InformationOrigin::SystemDerived,
            });

            // Conditional follow-up unlocked ONLY when insurance is confirmed accepted!
            questions_out.push_back(make_question(
                "q-ins-claims-workflow",
                "Specify the insurance claims processing workflow (payer types, submission mode, pre-authorisation needed).",
                "Insurance acceptance unlocks operational requirements for claims validation, appeals, and reconciliation.",
                "finance.insurance_claims", "Design insurance claims workflow",
                QuestionImportance::Important, false, AnswerType::Structured,
                {}, {"payer_types", "submission_mode", "pre_auth_required"},
                true, "q-ins-accepted", "q-ins-accepted == Yes"
            ));
        } else {
            knowledge_out.push_back(make_knowledge(
                "k-ins-no", KnowledgeKind::ExplicitExclusion, "financial.insurance",
                "Organisation confirmed it does not accept insurance claims",
                has_active_answer(session, "q-ins-accepted")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::AiSuggested,
                has_active_answer(session, "q-ins-accepted")
                    ? answer_source_ref(session, "q-ins-accepted")
                    : "onboarding.exclusions",
                "finance.insurance_claims", !has_active_answer(session, "q-ins-accepted"),
                has_active_answer(session, "q-ins-accepted")
            ));
        }
    }
};

class StructureAndBranchEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.structure_branches"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>& dependencies_out,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>& contradictions_out
    ) const override {
        const bool declared_single = contains_any(ctx.normalized_corpus, {
            "single location", "single-location", "single site", "single-site",
            "single campus", "single-campus", "one location", "one-location",
            "one branch", "one-branch", "only one site"
        });
        const bool multiple_units_listed = session.onboarding.departments_divisions_and_branches.size() >= 2U &&
                                           contains_any(to_lower(join_vec(session.onboarding.departments_divisions_and_branches)),
                                                        {"branch", "campus", "site", "clinic", "plant", "office", "region"});

        if (declared_single && multiple_units_listed &&
            !session.resolved_contradictions.contains("contra-struct-branches")) {
            ContradictionRecord cr;
            cr.id = "contra-struct-branches";
            cr.topic = "structure.branches";
            cr.description =
                "Description states a single-location organisation, while multiple branches/sites/campuses are listed.";
            cr.conflicting_sources = {"onboarding.description", "onboarding.departments_divisions_and_branches"};
            cr.related_capability_key = "org.multi_branch_sync";
            contradictions_out.push_back(cr);
            knowledge_out.push_back(make_knowledge(
                "k-contra-branch", KnowledgeKind::Contradiction, "structure.branches",
                cr.description, org_model::InformationOrigin::SystemDerived,
                "cross_field:structure.branches", "org.multi_branch_sync", true, false
            ));
        }

        if (!ctx.multi_branch.has_value()) {
            questions_out.push_back(make_question(
                "q-struct-multi-branch",
                "Does the organisation operate multiple branches, campuses, clinics, plants, or physical sites?",
                "Multi-branch topology determines offline sync, branch-level access isolation, and secure mTLS networking.",
                "org.multi_branch_sync", "Determine multi-branch architecture",
                QuestionImportance::Essential, true, AnswerType::YesNo
            ));
            return;
        }

        if (*ctx.multi_branch) {
            knowledge_out.push_back(make_knowledge(
                "k-struct-multi", KnowledgeKind::PotentialRequirement, "structure.branches",
                "Multi-branch/multi-site operation requires branch coordination and sync",
                has_active_answer(session, "q-struct-multi-branch")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::AiSuggested,
                has_active_answer(session, "q-struct-multi-branch")
                    ? answer_source_ref(session, "q-struct-multi-branch")
                    : "onboarding.structure/branches",
                "org.multi_branch_sync", !has_active_answer(session, "q-struct-multi-branch"),
                has_active_answer(session, "q-struct-multi-branch")
            ));
            dependencies_out.push_back(CapabilityDependency{
                .capability_key = "org.multi_branch_sync",
                .depends_on_key = "security.device_trust",
                .reason = "Cross-branch synchronization requires authenticated trusted devices and mTLS",
                .origin = org_model::InformationOrigin::SystemDerived,
            });
            // Conditional follow-up only when multi-branch is confirmed!
            questions_out.push_back(make_question(
                "q-branch-sync-policy",
                "Provide branch connectivity and sync requirements (branch count, offline operation, central approval).",
                "Multi-site environments need explicit conflict resolution and offline queueing rules.",
                "org.multi_branch_sync", "Configure branch sync and conflict strategy",
                QuestionImportance::Important, false, AnswerType::Structured,
                {}, {"branch_count", "offline_required", "sync_authority"},
                true, "q-struct-multi-branch", "q-struct-multi-branch == Yes"
            ));
        } else {
            knowledge_out.push_back(make_knowledge(
                "k-struct-single", KnowledgeKind::Fact, "structure.branches",
                "Single-site organisation; cross-branch sync not required",
                has_active_answer(session, "q-struct-multi-branch")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::OrganisationDeclared,
                has_active_answer(session, "q-struct-multi-branch")
                    ? answer_source_ref(session, "q-struct-multi-branch")
                    : "onboarding.description",
                std::nullopt, false, has_active_answer(session, "q-struct-multi-branch")
            ));
        }
    }
};

class DomainCapabilitiesEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.domain_capabilities"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>& dependencies_out,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>&
    ) const override {
        if (ctx.mentions_clinical_domain) {
            knowledge_out.push_back(make_knowledge(
                "k-dom-clinical", KnowledgeKind::PotentialRequirement, "operations.clinical",
                "Clinical/patient-care operations detected from supplied description",
                org_model::InformationOrigin::AiSuggested, "onboarding.description/activities",
                "records.case_management", true, false
            ));
            if (!ctx.electronic_records.has_value()) {
                questions_out.push_back(make_question(
                    "q-records-electronic",
                    "Does the organisation maintain or require electronic patient/case records?",
                    "Digital clinical records affect storage retention, confidentiality policies, and legal hold controls.",
                    "records.case_management", "Configure electronic case/patient records",
                    QuestionImportance::Important, false, AnswerType::YesNo
                ));
            }
        }

        if (ctx.mentions_education_domain) {
            knowledge_out.push_back(make_knowledge(
                "k-dom-education", KnowledgeKind::PotentialRequirement, "operations.education",
                "Educational/academic delivery operations detected",
                org_model::InformationOrigin::AiSuggested, "onboarding.description/activities",
                "academic.course_mgmt", true, false
            ));
            if (!ctx.electronic_records.has_value()) {
                questions_out.push_back(make_question(
                    "q-edu-student-records",
                    "Which student/academic record capabilities are needed (enrollment, attendance, grading, transcripts)?",
                    "Education models vary widely between formal schools, universities, and informal programmes.",
                    "academic.course_mgmt", "Scope academic record modules",
                    QuestionImportance::Important, false, AnswerType::MultiChoice,
                    {"enrollment", "attendance", "grading", "transcripts", "curriculum"}
                ));
            }
        }

        if (ctx.mentions_research_domain) {
            knowledge_out.push_back(make_knowledge(
                "k-dom-research", KnowledgeKind::PotentialRequirement, "operations.research",
                "Research/laboratory activities detected",
                org_model::InformationOrigin::AiSuggested, "onboarding.description/activities",
                "assets.instrument_tracking", true, false
            ));
            if (!ctx.requires_equipment_calibration.has_value()) {
                questions_out.push_back(make_question(
                    "q-research-calibration",
                    "Does the laboratory require instrument maintenance schedules, calibration logs, and dataset provenance tracking?",
                    "Research environments often prioritize instrument governance and reproducible datasets over billing.",
                    "assets.instrument_tracking", "Enable instrument & calibration tracking",
                    QuestionImportance::Important, false, AnswerType::YesNo
                ));
            }
        }

        if (ctx.mentions_production_domain) {
            knowledge_out.push_back(make_knowledge(
                "k-dom-mfg", KnowledgeKind::PotentialRequirement, "operations.production",
                "Manufacturing/production or supply-chain operations detected",
                org_model::InformationOrigin::AiSuggested, "onboarding.description/activities",
                "ops.production_planning", true, false
            ));
            dependencies_out.push_back(CapabilityDependency{
                .capability_key = "ops.production_planning",
                .depends_on_key = "ops.inventory_management",
                .reason = "Production scheduling depends on accurate raw-material and finished-goods inventory",
                .origin = org_model::InformationOrigin::SystemDerived,
            });
            if (!ctx.requires_inventory_or_supply_chain.has_value()) {
                questions_out.push_back(make_question(
                    "q-mfg-supply-chain",
                    "Do you require inventory, warehouse, and supplier/supply-chain coordination?",
                    "Production plants differ between make-to-stock warehouses and contract/service workshops.",
                    "ops.inventory_management", "Enable inventory & supply-chain module",
                    QuestionImportance::Important, false, AnswerType::YesNo
                ));
            }
        }
        (void)session;
    }
};

class WorkforceAndGovernanceEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.workforce_governance"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>&,
        std::vector<ClarificationQuestion>& questions_out,
        std::vector<ContradictionRecord>&
    ) const override {
        if (!session.onboarding.employees_and_roles.empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-workforce-roles", KnowledgeKind::Fact, "workforce.roles",
                "Declared roles/staffing: " + join_vec(session.onboarding.employees_and_roles, ", "),
                org_model::InformationOrigin::OrganisationDeclared, "onboarding.employees_and_roles"
            ));
        }

        if (!ctx.mixed_staffing.has_value() &&
            (ctx.mentions_clinical_domain || !session.onboarding.employees_and_roles.empty())) {
            questions_out.push_back(make_question(
                "q-workforce-temp-staff",
                "Does the organisation engage temporary, rotating, or contract personnel alongside permanent staff?",
                "Temporary personnel require time-bounded access revocation and separate onboarding rules.",
                "core.identity", "Configure staffing lifecycle & temporary access",
                QuestionImportance::Important, false, AnswerType::YesNo
            ));
        } else if (ctx.mixed_staffing.value_or(false)) {
            knowledge_out.push_back(make_knowledge(
                "k-workforce-mixed", KnowledgeKind::Fact, "workforce.staffing_mix",
                "Organisation uses both permanent and temporary/contract personnel",
                has_active_answer(session, "q-workforce-temp-staff")
                    ? org_model::InformationOrigin::HumanConfirmed
                    : org_model::InformationOrigin::OrganisationDeclared,
                has_active_answer(session, "q-workforce-temp-staff")
                    ? answer_source_ref(session, "q-workforce-temp-staff")
                    : "onboarding.employees_and_roles",
                "core.identity", false, has_active_answer(session, "q-workforce-temp-staff")
            ));
        }

        if (ctx.regulated_compliance.value_or(false) || !session.onboarding.regulatory_and_governance_requirements.empty()) {
            knowledge_out.push_back(make_knowledge(
                "k-gov-regulatory", KnowledgeKind::DeclaredRequirement, "governance.compliance",
                "Regulatory or compliance governance requirements declared",
                org_model::InformationOrigin::OrganisationDeclared,
                "onboarding.regulatory_and_governance_requirements", "ops.workflows", false, false
            ));
        }

        if (ctx.requires_approval_workflows.value_or(false)) {
            knowledge_out.push_back(make_knowledge(
                "k-ops-workflows", KnowledgeKind::PotentialRequirement, "operations.workflows",
                "Structured approval or review workflows indicated",
                org_model::InformationOrigin::AiSuggested, "onboarding.operational_processes",
                "ops.workflows", true, false
            ));
        }

        // Optional non-blocking discovery questions (leaving these unanswered must NOT block readiness!)
        questions_out.push_back(make_question(
            "q-opt-integrations",
            "Are there existing third-party software systems or specialised equipment you plan to integrate later?",
            "Optional planning context for future connector integration.",
            "integration.external", "Record optional external integrations",
            QuestionImportance::Optional, false, AnswerType::Text
        ));
        questions_out.push_back(make_question(
            "q-opt-audit-cadence",
            "What internal compliance or audit review cadence does leadership prefer?",
            "Optional governance preference for reporting schedules.",
            "sentinel.core", "Configure optional audit review schedule",
            QuestionImportance::Optional, false, AnswerType::SingleChoice,
            {"monthly", "quarterly", "semi_annual", "annual", "ad_hoc"}
        ));
    }
};

class ExplicitExclusionsEvaluator final : public IKnowledgeGapEvaluator {
public:
    [[nodiscard]] std::string evaluator_id() const override { return "eval.exclusions"; }

    void evaluate(
        const DiscoverySession& session,
        const DiscoveryKnowledgeContext& ctx,
        std::vector<KnowledgeItem>& knowledge_out,
        std::vector<CapabilityDependency>&,
        std::vector<ClarificationQuestion>&,
        std::vector<ContradictionRecord>& contradictions_out
    ) const override {
        for (std::size_t i = 0U; i < session.onboarding.explicit_exclusions_and_constraints.size(); ++i) {
            const std::string& raw = session.onboarding.explicit_exclusions_and_constraints[i];
            if (trim(raw).empty()) continue;
            const std::string lower = to_lower(raw);
            std::optional<std::string> mapped_cap;
            if (contains_any(lower, {"patient billing", "billing", "invoicing"})) {
                mapped_cap = ctx.mentions_clinical_domain ? "patient.billing"
                             : (ctx.mentions_education_domain ? "education.tuition_billing" : "finance.billing");
            } else if (contains_any(lower, {"insurance", "claims"})) {
                mapped_cap = "finance.insurance_claims";
            } else if (contains_any(lower, {"payroll"})) {
                mapped_cap = "finance.payroll";
            } else if (contains_any(lower, {"inventory", "warehouse"})) {
                mapped_cap = "ops.inventory_management";
            } else if (contains_any(lower, {"payment", "payments"})) {
                mapped_cap = "finance.payments";
            }

            bool human_confirmed = false;
            if (mapped_cap.has_value()) {
                const auto it = session.human_exclusion_decisions.find(*mapped_cap);
                human_confirmed = (it != session.human_exclusion_decisions.end() && it->second);
            }
            knowledge_out.push_back(make_knowledge(
                "k-excl-declared-" + std::to_string(i),
                KnowledgeKind::ExplicitExclusion,
                mapped_cap.value_or("constraint.custom"),
                "Stated exclusion/constraint: " + raw,
                human_confirmed ? org_model::InformationOrigin::HumanConfirmed
                                : org_model::InformationOrigin::OrganisationDeclared,
                "onboarding.explicit_exclusions_and_constraints[" + std::to_string(i) + "]",
                mapped_cap, !human_confirmed, human_confirmed
            ));

            // Detect direct conflict when an explicit exclusion mentions an item also listed as a main activity!
            const std::string activities_lower = to_lower(join_vec(session.onboarding.main_activities_and_services));
            if (mapped_cap == "finance.payroll" && contains_any(activities_lower, {"payroll processing"}) &&
                !session.resolved_contradictions.contains("contra-excl-payroll")) {
                ContradictionRecord cr;
                cr.id = "contra-excl-payroll";
                cr.topic = "finance.payroll";
                cr.description = "Payroll processing is listed as an activity yet payroll is explicitly excluded.";
                cr.conflicting_sources = {"onboarding.main_activities_and_services", "onboarding.explicit_exclusions_and_constraints"};
                cr.related_capability_key = "finance.payroll";
                contradictions_out.push_back(std::move(cr));
            }
        }
    }
};

// Reconstructs capability proposal entries strictly from knowledge items and human decisions.
void synthesize_proposal(
    const DiscoverySession& session,
    const DiscoveryKnowledgeContext& ctx,
    const std::vector<KnowledgeItem>& knowledge,
    const std::vector<CapabilityDependency>& deps,
    const std::vector<ClarificationQuestion>& active_questions,
    DiscoveryAnalysis& out
) {
    out.proposal.organisation_id = session.organisation_id;
    out.proposal.proposing_actor_id = session.owner_actor_id;

    // Collect capability decisions keyed by canonical key so each capability appears once.
    struct CapDraft {
        std::string key;
        std::string name;
        org_model::CapabilityStatus status{org_model::CapabilityStatus::Undetermined};
        org_model::InformationOrigin origin{org_model::InformationOrigin::AiSuggested};
        std::string rationale;
        std::vector<std::string> evidence;
        std::vector<std::string> dep_keys;
    };
    std::map<std::string, CapDraft> drafts;

    auto ensure_draft = [&](const std::string& key, const std::string& name) -> CapDraft& {
        auto [it, inserted] = drafts.try_emplace(key);
        if (inserted) {
            it->second.key = key;
            it->second.name = name;
        } else if (it->second.name.empty()) {
            it->second.name = name;
        }
        return it->second;
    };

    const auto pretty_name = [](std::string_view key) -> std::string {
        if (key == "patient.billing") return "Patient Billing";
        if (key == "education.tuition_billing") return "Tuition & Fee Billing";
        if (key == "finance.billing") return "Billing & Invoicing";
        if (key == "finance.payments") return "Payment Processing";
        if (key == "finance.insurance_claims") return "Insurance Claims Processing";
        if (key == "finance.grants") return "Grant & Donation Tracking";
        if (key == "finance.payroll") return "Payroll Management";
        if (key == "treasury.budgets") return "Budgets & Cost-Center Accounting";
        if (key == "treasury.accounting") return "Double-Entry Accounting";
        if (key == "records.case_management") return "Case & Clinical Records";
        if (key == "academic.course_mgmt") return "Academic & Student Services";
        if (key == "assets.instrument_tracking") return "Instrument & Calibration Tracking";
        if (key == "ops.production_planning") return "Production Planning";
        if (key == "ops.inventory_management") return "Inventory & Supply Chain";
        if (key == "ops.workflows") return "Workflow & Approval Automation";
        if (key == "org.multi_branch_sync") return "Multi-Branch Coordination & Sync";
        if (key == "security.device_trust") return "Device Trust & mTLS Security";
        if (key == "core.identity") return "Identity & Staffing Lifecycle";
        return std::string{key};
    };

    for (const auto& k : knowledge) {
        if (!k.related_capability_key.has_value()) continue;
        const std::string& key = *k.related_capability_key;
        if (key == "integration.external" || key == "sentinel.core" || key == "core.overview") {
            continue;
        }
        auto& d = ensure_draft(key, pretty_name(key));
        d.evidence.push_back(k.source_ref);

        // Explicit human exclusion confirmation ALWAYS wins over AI guesses.
        const auto hexcl = session.human_exclusion_decisions.find(key);
        if (hexcl != session.human_exclusion_decisions.end()) {
            if (hexcl->second) {
                d.status = org_model::CapabilityStatus::ExplicitlyExcluded;
                d.origin = org_model::InformationOrigin::HumanConfirmed;
                d.rationale = "Human confirmed exclusion";
                continue;
            }
            // Human explicitly rejected AI exclusion -> keep unconfirmed pending classification.
            if (d.status == org_model::CapabilityStatus::ExplicitlyExcluded) {
                d.status = org_model::CapabilityStatus::Undetermined;
                d.origin = org_model::InformationOrigin::AiSuggested;
            }
        }

        if (k.kind == KnowledgeKind::ExplicitExclusion) {
            d.status = org_model::CapabilityStatus::ExplicitlyExcluded;
            d.origin = k.human_confirmed ? org_model::InformationOrigin::HumanConfirmed
                                         : org_model::InformationOrigin::AiSuggested;
            d.rationale = k.statement;
        } else if (k.kind == KnowledgeKind::Unknown || k.kind == KnowledgeKind::Contradiction) {
            if (d.status != org_model::CapabilityStatus::ExplicitlyExcluded) {
                d.status = org_model::CapabilityStatus::Undetermined;
                d.origin = org_model::InformationOrigin::AiSuggested;
                d.rationale = k.statement;
            }
        } else if (k.kind == KnowledgeKind::DeclaredRequirement ||
                   k.kind == KnowledgeKind::PotentialRequirement ||
                   k.kind == KnowledgeKind::Fact) {
            if (d.status == org_model::CapabilityStatus::Undetermined) {
                // NEVER emit RequiredConfirmed from discovery engine; human approves via org_model.
                d.status = org_model::CapabilityStatus::RequiredUnconfirmed;
                d.origin = org_model::InformationOrigin::AiSuggested;
                d.rationale = k.statement;
            }
        }
    }

    // Apply explicit human exclusions for capabilities even without an emitted knowledge item
    for (const auto& [key, excluded] : session.human_exclusion_decisions) {
        if (!excluded) continue;
        auto& d = ensure_draft(key, pretty_name(key));
        d.status = org_model::CapabilityStatus::ExplicitlyExcluded;
        d.origin = org_model::InformationOrigin::HumanConfirmed;
        const auto rat_it = session.human_exclusion_rationales.find(key);
        d.rationale = (rat_it != session.human_exclusion_rationales.end() && !rat_it->second.empty())
                          ? rat_it->second
                          : "Explicitly excluded by authorised human";
        d.evidence.push_back("human_exclusion:" + key);
    }

    // Wire capability dependencies
    for (const auto& dep : deps) {
        ensure_draft(dep.capability_key, pretty_name(dep.capability_key));
        // Only add dependency target if not explicitly excluded
        const auto excl_it = drafts.find(dep.depends_on_key);
        if (excl_it == drafts.end() || excl_it->second.status != org_model::CapabilityStatus::ExplicitlyExcluded) {
            ensure_draft(dep.depends_on_key, pretty_name(dep.depends_on_key));
            if (drafts[dep.depends_on_key].status == org_model::CapabilityStatus::Undetermined) {
                drafts[dep.depends_on_key].status = org_model::CapabilityStatus::RequiredUnconfirmed;
                drafts[dep.depends_on_key].rationale = "Required by dependent capability '" + dep.capability_key + "'";
            }
            drafts[dep.capability_key].dep_keys.push_back(dep.depends_on_key);
        }
    }

    // Always ensure budgets/accounting is offered (unconfirmed) for non-billing orgs with grants/gov funding.
    if ((ctx.receives_government_funding.value_or(false) || ctx.receives_grants_or_donations.value_or(false)) &&
        !drafts.contains("treasury.budgets")) {
        auto& b = ensure_draft("treasury.budgets", pretty_name("treasury.budgets"));
        b.status = org_model::CapabilityStatus::RequiredUnconfirmed;
        b.origin = org_model::InformationOrigin::AiSuggested;
        b.rationale = "Recommended for budget/grant/public funding tracking even without customer billing";
        b.evidence.push_back("analysis:non_billing_finance");
    }

    // Build ModelProposal capabilities and decision traces.
    for (const auto& [key, d] : drafts) {
        org_model::CapabilityEntry cap;
        cap.id = org_model::CapabilityId{cap_id_for_key(key)};
        cap.organisation_id = session.organisation_id;
        cap.key = key;
        cap.name = d.name;
        cap.status = d.status;
        cap.origin = org_model::InformationOrigin::AiSuggested; // ModelService enforces AiSuggested on proposals
        cap.implementation_available = (d.status != org_model::CapabilityStatus::SupportedNotImplemented);
        cap.rationale = d.rationale;
        for (const auto& dk : d.dep_keys) {
            cap.depends_on.push_back(org_model::CapabilityId{cap_id_for_key(dk)});
        }
        out.proposal.suggested_capabilities.push_back(std::move(cap));

        out.decision_traces.push_back(DiscoveryDecisionTrace{
            .capability_key = key,
            .status = d.status,
            .origin = d.origin,
            .reason = d.rationale,
            .evidence_sources = d.evidence,
        });
    }

    // Summarize stated goals/core operating requirement as unconfirmed.
    org_model::RequirementEntry core_req;
    core_req.id = org_model::RequirementId{"req-d-core"};
    core_req.organisation_id = session.organisation_id;
    core_req.title = "Adaptive Operating Environment for " + session.onboarding.organisation_name;
    core_req.description = session.onboarding.description;
    core_req.confirmation_status = org_model::CapabilityStatus::RequiredUnconfirmed;
    core_req.origin = org_model::InformationOrigin::AiSuggested;
    core_req.mandatory = true;
    core_req.evidence_or_source = "discovery_session:" + session.session_id;
    out.proposal.suggested_requirements.push_back(std::move(core_req));

    // Export active (and still-relevant) clarification questions to org_model::ClarificationRequest
    for (const auto& q : active_questions) {
        org_model::ClarificationRequest cl;
        cl.id = org_model::ClarificationId{q.id};
        cl.organisation_id = session.organisation_id;
        cl.question = q.text;
        cl.context = format_question_context(q);
        if (!q.related_capability_key.empty() && drafts.contains(q.related_capability_key)) {
            cl.related_capability_id = org_model::CapabilityId{cap_id_for_key(q.related_capability_key)};
        }
        cl.asked_by_origin = org_model::InformationOrigin::AiSuggested;
        cl.resolved = (q.status == QuestionStatus::Answered);
        if (q.latest_answer.has_value()) {
            cl.answer = q.latest_answer->normalized_summary;
            cl.resolved_by = q.latest_answer->answered_by;
            cl.resolved_at = q.latest_answer->answered_at;
        }
        out.proposal.clarification_requests.push_back(std::move(cl));
    }

    out.proposal.rationale =
        "Adaptive organisational discovery iteration " + std::to_string(session.iteration) +
        "; inferred capabilities and exclusions remain subject to authorised human confirmation.";
}

} // namespace

// ---------- Answer Validation ----------

core::Result<std::string> validate_and_summarize_answer(
    const ClarificationQuestion& question,
    const AnswerValue& answer
) {
    switch (question.answer_type) {
        case AnswerType::YesNo: {
            if (!answer.bool_value.has_value()) {
                return core::Result<std::string>::err(
                    core::ErrorCode::InvalidArgument,
                    "Question '" + question.id + "' expects a Yes/No boolean answer"
                );
            }
            return core::Result<std::string>::ok(*answer.bool_value ? "yes" : "no");
        }
        case AnswerType::SingleChoice: {
            if (!answer.selected_option.has_value() || trim(*answer.selected_option).empty()) {
                return core::Result<std::string>::err(
                    core::ErrorCode::InvalidArgument,
                    "Question '" + question.id + "' expects a single choice selection"
                );
            }
            if (!question.allowed_options.empty()) {
                const auto it = std::find(
                    question.allowed_options.begin(), question.allowed_options.end(),
                    *answer.selected_option
                );
                if (it == question.allowed_options.end()) {
                    return core::Result<std::string>::err(
                        core::ErrorCode::InvalidArgument,
                        "Choice '" + *answer.selected_option + "' is not a valid option for '" + question.id + "'"
                    );
                }
            }
            return core::Result<std::string>::ok(*answer.selected_option);
        }
        case AnswerType::MultiChoice: {
            if (answer.selected_options.empty()) {
                return core::Result<std::string>::err(
                    core::ErrorCode::InvalidArgument,
                    "Question '" + question.id + "' expects at least one selected option"
                );
            }
            if (!question.allowed_options.empty()) {
                for (const auto& opt : answer.selected_options) {
                    if (std::find(question.allowed_options.begin(), question.allowed_options.end(), opt) ==
                        question.allowed_options.end()) {
                        return core::Result<std::string>::err(
                            core::ErrorCode::InvalidArgument,
                            "Option '" + opt + "' is not valid for '" + question.id + "'"
                        );
                    }
                }
            }
            return core::Result<std::string>::ok(join_vec(answer.selected_options, ", "));
        }
        case AnswerType::Text: {
            if (!answer.text_value.has_value() || trim(*answer.text_value).empty()) {
                return core::Result<std::string>::err(
                    core::ErrorCode::InvalidArgument,
                    "Question '" + question.id + "' expects a non-empty text answer"
                );
            }
            return core::Result<std::string>::ok(trim(*answer.text_value));
        }
        case AnswerType::Structured: {
            if (answer.structured_fields.empty()) {
                return core::Result<std::string>::err(
                    core::ErrorCode::InvalidArgument,
                    "Question '" + question.id + "' expects structured key/value fields"
                );
            }
            for (const auto& req_key : question.required_structured_keys) {
                const auto it = answer.structured_fields.find(req_key);
                if (it == answer.structured_fields.end() || trim(it->second).empty()) {
                    return core::Result<std::string>::err(
                        core::ErrorCode::InvalidArgument,
                        "Question '" + question.id + "' is missing required structured field '" + req_key + "'"
                    );
                }
            }
            std::ostringstream oss;
            bool first = true;
            for (const auto& [k, v] : answer.structured_fields) {
                if (!first) oss << ", ";
                first = false;
                oss << k << "=" << trim(v);
            }
            return core::Result<std::string>::ok(oss.str());
        }
    }
    return core::Result<std::string>::err(core::ErrorCode::InvalidArgument, "Unsupported answer type");
}

// ---------- Completeness Assessor ----------

DiscoveryCompletenessReport assess_discovery_completeness(
    const DiscoverySession& session,
    const std::vector<KnowledgeItem>& knowledge_items,
    const std::vector<ClarificationQuestion>& questions,
    const std::vector<ContradictionRecord>& contradictions
) {
    DiscoveryCompletenessReport report;
    report.sufficiency_conditions = {
        "Zero unresolved essential/mandatory clarification questions",
        "Zero unresolved contradictory statements",
        "Organisation description contains concrete operational detail",
        "All AI-suggested exclusions and unconfirmed assumptions reviewed by an authorised human before model approval"
    };

    for (const auto& q : questions) {
        if (q.status == QuestionStatus::Superseded || q.status == QuestionStatus::NotApplicable) {
            report.not_applicable.push_back(CompletenessItem{
                .id = "na-" + q.id,
                .topic = q.related_capability_key,
                .description = q.text + (q.status_reason.empty() ? "" : " (" + q.status_reason + ")"),
                .related_question_id = q.id,
                .related_capability_key = q.related_capability_key,
            });
            continue;
        }
        if (q.status == QuestionStatus::Answered) {
            continue;
        }
        CompletenessItem item{
            .id = "q-" + q.id,
            .topic = q.related_capability_key,
            .description = q.text,
            .related_question_id = q.id,
            .related_capability_key = q.related_capability_key,
        };
        if (q.status == QuestionStatus::AwaitingVerification) {
            report.awaiting_verification.push_back(std::move(item));
        } else if (q.importance == QuestionImportance::Essential || q.mandatory) {
            report.essential_missing.push_back(std::move(item));
        } else if (q.importance == QuestionImportance::Important) {
            report.important_non_blocking.push_back(std::move(item));
        } else {
            report.optional_open.push_back(std::move(item));
        }
    }

    for (const auto& c : contradictions) {
        if (!c.resolved) {
            report.contradictions_blocking.push_back(CompletenessItem{
                .id = c.id,
                .topic = c.topic,
                .description = c.description,
                .related_question_id = std::nullopt,
                .related_capability_key = c.related_capability_key,
            });
        }
    }

    for (const auto& k : knowledge_items) {
        if (k.kind == KnowledgeKind::Contradiction) {
            continue; // tracked in contradictions_blocking above
        }
        if (k.kind == KnowledgeKind::ExplicitExclusion && k.requires_human_confirmation && !k.human_confirmed) {
            report.awaiting_verification.push_back(CompletenessItem{
                .id = "verify-" + k.id,
                .topic = k.topic,
                .description = "Exclusion awaiting human confirmation: " + k.statement,
                .related_question_id = std::nullopt,
                .related_capability_key = k.related_capability_key,
            });
        }
    }

    if (!report.essential_missing.empty()) {
        report.blocking_reasons.push_back(
            std::to_string(report.essential_missing.size()) +
            " essential clarification question(s) remain unanswered"
        );
    }
    if (!report.contradictions_blocking.empty()) {
        report.blocking_reasons.push_back(
            std::to_string(report.contradictions_blocking.size()) +
            " contradictory statement(s) require explicit resolution"
        );
    }
    if (!report.awaiting_verification.empty()) {
        report.blocking_reasons.push_back(
            std::to_string(report.awaiting_verification.size()) +
            " inferred item(s)/exclusion(s) await authorised human verification"
        );
    }

    report.ready_for_model_construction =
        report.essential_missing.empty() && report.contradictions_blocking.empty();
    report.ready_for_human_approval =
        report.ready_for_model_construction && report.awaiting_verification.empty();

    std::ostringstream oss;
    if (report.ready_for_human_approval) {
        oss << "Discovery complete for model approval ("
            << report.important_non_blocking.size() << " important non-blocking, "
            << report.optional_open.size() << " optional open, "
            << report.not_applicable.size() << " not applicable).";
    } else if (report.ready_for_model_construction) {
        oss << "Discovery sufficient for draft model construction, but human verification required before approval: "
            << report.awaiting_verification.size() << " item(s) awaiting confirmation.";
    } else {
        oss << "Discovery incomplete: " << report.essential_missing.size() << " essential missing, "
            << report.contradictions_blocking.size() << " contradiction(s), "
            << report.awaiting_verification.size() << " awaiting verification.";
    }
    report.summary = oss.str();
    (void)session;
    return report;
}

// ---------- AdaptiveDiscoveryEngine ----------

AdaptiveDiscoveryEngine::AdaptiveDiscoveryEngine() {
    evaluators_.push_back(std::make_shared<FoundationalClarityEvaluator>());
    evaluators_.push_back(std::make_shared<FinancialAndBillingEvaluator>());
    evaluators_.push_back(std::make_shared<InsuranceClaimsEvaluator>());
    evaluators_.push_back(std::make_shared<StructureAndBranchEvaluator>());
    evaluators_.push_back(std::make_shared<DomainCapabilitiesEvaluator>());
    evaluators_.push_back(std::make_shared<WorkforceAndGovernanceEvaluator>());
    evaluators_.push_back(std::make_shared<ExplicitExclusionsEvaluator>());
}

void AdaptiveDiscoveryEngine::register_evaluator(std::shared_ptr<IKnowledgeGapEvaluator> evaluator) {
    if (evaluator) {
        evaluators_.push_back(std::move(evaluator));
    }
}

DiscoveryKnowledgeContext AdaptiveDiscoveryEngine::extract_context(
    const DiscoverySession& session
) const {
    DiscoveryKnowledgeContext ctx;
    const auto& ob = session.onboarding;

    std::string corpus = ob.description;
    if (ob.purpose_and_mission.has_value()) corpus.append(" ").append(*ob.purpose_and_mission);
    if (ob.operating_model.has_value()) corpus.append(" ").append(*ob.operating_model);
    if (ob.funding_and_financial_model.has_value()) corpus.append(" ").append(*ob.funding_and_financial_model);
    if (ob.organisational_structure.has_value()) corpus.append(" ").append(*ob.organisational_structure);
    corpus.append(" ").append(join_vec(ob.main_activities_and_services));
    corpus.append(" ").append(join_vec(ob.goals_and_objectives));
    corpus.append(" ").append(join_vec(ob.departments_divisions_and_branches));
    corpus.append(" ").append(join_vec(ob.employees_and_roles));
    corpus.append(" ").append(join_vec(ob.stakeholders));
    corpus.append(" ").append(join_vec(ob.operational_processes));
    corpus.append(" ").append(join_vec(ob.technology_and_equipment));
    corpus.append(" ").append(join_vec(ob.regulatory_and_governance_requirements));

    // Also include text answers to foundational vague-description questions!
    if (const auto m = get_text_answer(session, "q-core-mission"); m.has_value()) corpus.append(" ").append(*m);
    if (const auto a = get_text_answer(session, "q-core-activities"); a.has_value()) corpus.append(" ").append(*a);

    ctx.normalized_corpus = to_lower(corpus);
    ctx.normalized_exclusions = to_lower(join_vec(ob.explicit_exclusions_and_constraints));
    ctx.normalized_funding = to_lower(ob.funding_and_financial_model.value_or(""));
    ctx.normalized_structure = to_lower(
        ob.organisational_structure.value_or("") + " " + join_vec(ob.departments_divisions_and_branches)
    );
    ctx.normalized_processes = to_lower(join_vec(ob.operational_processes));
    ctx.normalized_technology = to_lower(join_vec(ob.technology_and_equipment));
    ctx.normalized_governance = to_lower(join_vec(ob.regulatory_and_governance_requirements));
    ctx.normalized_stakeholders = to_lower(join_vec(ob.stakeholders));
    ctx.normalized_workforce = to_lower(join_vec(ob.employees_and_roles));
    ctx.substantive_token_count = count_substantive_tokens(corpus);

    // Detect vagueness (too little operational detail to model safely).
    const bool has_structured_core =
        !ob.main_activities_and_services.empty() ||
        (has_active_answer(session, "q-core-activities"));
    ctx.description_too_vague = (ctx.substantive_token_count < 4U && !has_structured_core);

    // Domain context indicators (guide question relevance only — never assume billing/templates).
    ctx.mentions_clinical_domain = contains_any(ctx.normalized_corpus, {
        "hospital", "patient", "clinic", "healthcare", "medical", "ward", "triage", "diagnosis"
    });
    ctx.mentions_education_domain = contains_any(ctx.normalized_corpus, {
        "school", "university", "student", "pupil", "teacher", "faculty", "classroom",
        "curriculum", "tuition", "academy", "education", "educational", "course"
    });
    ctx.mentions_research_domain = contains_any(ctx.normalized_corpus, {
        "laboratory", "lab ", "research", "experiment", "instrument", "calibration", "specimen"
    });
    ctx.mentions_production_domain = contains_any(ctx.normalized_corpus, {
        "manufacturing", "production", "factory", "plant", "assembly", "warehouse", "supply chain"
    });

    // Resolve financial flags (explicit active human answers ALWAYS take precedence over text inference).
    const bool free_hint =
        contains_any(ctx.normalized_corpus, {
            "no patient billing", "without patient billing", "without billing", "no billing",
            "entirely free", "free healthcare", "free service", "free education", "tuition-free",
            "no tuition", "do not charge", "no charge"
        }) || contains_any(ctx.normalized_exclusions, {
            "billing", "patient billing", "tuition billing", "invoicing", "payment"
        });

    std::string corpus_no_neg = ctx.normalized_corpus;
    for (const std::string_view neg : {
             "no patient billing", "without patient billing", "no tuition billing",
             "without billing", "no billing", "no invoicing", "without invoicing"
         }) {
        std::size_t pos = 0U;
        while ((pos = corpus_no_neg.find(neg, pos)) != std::string::npos) {
            corpus_no_neg.replace(pos, neg.size(), std::string(neg.size(), ' '));
        }
    }
    const bool paid_hint = contains_any(corpus_no_neg, {
        "fee-for-service", "patient billing", "charge patients", "charge tuition",
        "tuition fee", "tuition fees", "tuition billing", "subscription", "invoicing",
        "invoice", "bill customers", "payments"
    });
    const bool mixed_hint = contains_any(ctx.normalized_corpus, {
        "mixed funding", "hybrid funding", "sliding scale", "both free and paid", "some patients pay"
    });

    if (const auto b_ans = get_bool_answer(session, "q-fin-billing-required"); b_ans.has_value()) {
        ctx.billing_required = *b_ans;
        ctx.is_free_service = !(*b_ans) || mixed_hint;
    } else if (const auto m_ans = get_choice_answer(session, "q-fin-model-type"); m_ans.has_value()) {
        if (*m_ans == "government_budget" || *m_ans == "grants_and_donations" || *m_ans == "internal_budget") {
            ctx.billing_required = false;
            ctx.is_free_service = true;
            if (*m_ans == "government_budget") ctx.receives_government_funding = true;
            if (*m_ans == "grants_and_donations") ctx.receives_grants_or_donations = true;
        } else if (*m_ans == "fee_for_service" || *m_ans == "tuition" || *m_ans == "subscription") {
            ctx.billing_required = true;
            ctx.is_free_service = false;
        } else if (*m_ans == "mixed") {
            ctx.billing_required = true;
            ctx.is_free_service = true;
        }
    } else if (mixed_hint) {
        ctx.billing_required = true;
        ctx.is_free_service = true;
    } else if (free_hint && !paid_hint) {
        ctx.is_free_service = true;
        ctx.billing_required = false;
    } else if (paid_hint && !free_hint) {
        ctx.billing_required = true;
        ctx.is_free_service = false;
    }

    if (const auto g_ans = get_bool_answer(session, "q-fin-gov-funding"); g_ans.has_value()) {
        ctx.receives_government_funding = *g_ans;
    } else if (contains_any(ctx.normalized_corpus, {
                   "publicly funded", "publicly-funded", "public hospital", "government funding",
                   "government budget", "state funded", "state-funded", "municipal budget",
                   "ministry", "public budget"
               })) {
        ctx.receives_government_funding = true;
    }

    if (const auto gr_ans = get_bool_answer(session, "q-fin-grants-donations"); gr_ans.has_value()) {
        ctx.receives_grants_or_donations = *gr_ans;
    } else if (contains_any(ctx.normalized_corpus, {"grant", "grants", "donation", "donations", "charity", "philanthrop", "nonprofit", "non-profit"})) {
        ctx.receives_grants_or_donations = true;
    }

    if (ctx.mentions_education_domain) {
        if (paid_hint && contains_any(corpus_no_neg, {"tuition"})) ctx.tuition_required = true;
        else if (free_hint) ctx.tuition_required = false;
    }

    if (const auto i_ans = get_bool_answer(session, "q-ins-accepted"); i_ans.has_value()) {
        ctx.accepts_insurance = *i_ans;
    } else if (contains_any(ctx.normalized_exclusions, {"insurance", "claims"})) {
        ctx.accepts_insurance = false;
    } else if (contains_any(ctx.normalized_corpus, {"accepts insurance", "insurance claims", "insurer", "reimbursement"})) {
        ctx.accepts_insurance = true;
    }

    if (const auto br_ans = get_bool_answer(session, "q-struct-multi-branch"); br_ans.has_value()) {
        ctx.multi_branch = *br_ans;
    } else if (contains_any(ctx.normalized_corpus, {"multiple branches", "branches", "multi-branch", "campuses", "multiple locations", "regional offices", "multiple sites", "2 branches", "two branches", "three branches"})) {
        ctx.multi_branch = true;
    } else if (contains_any(ctx.normalized_corpus, {
                   "single location", "single-location", "single site", "single-site",
                   "single campus", "single-campus", "one location", "one-location",
                   "one branch", "one-branch"
               })) {
        ctx.multi_branch = false;
    }

    if (const auto rec_ans = get_bool_answer(session, "q-records-electronic"); rec_ans.has_value()) {
        ctx.electronic_records = *rec_ans;
    } else if (contains_any(ctx.normalized_corpus, {"electronic patient records", "ehr", "emr", "electronic records", "digital records"})) {
        ctx.electronic_records = true;
    }

    if (const auto st_ans = get_bool_answer(session, "q-workforce-temp-staff"); st_ans.has_value()) {
        ctx.mixed_staffing = *st_ans;
    } else if (contains_any(ctx.normalized_corpus, {"temporary", "contract staff", "locum", "adjunct", "seasonal workers", "rotating"})) {
        ctx.mixed_staffing = true;
    }

    if (const auto cal_ans = get_bool_answer(session, "q-research-calibration"); cal_ans.has_value()) {
        ctx.requires_equipment_calibration = *cal_ans;
    } else if (contains_any(ctx.normalized_corpus, {"calibration", "instrument"})) {
        ctx.requires_equipment_calibration = true;
    }

    if (const auto inv_ans = get_bool_answer(session, "q-mfg-supply-chain"); inv_ans.has_value()) {
        ctx.requires_inventory_or_supply_chain = *inv_ans;
    } else if (contains_any(ctx.normalized_corpus, {"inventory", "warehouse", "supply chain"})) {
        ctx.requires_inventory_or_supply_chain = true;
    }

    ctx.regulated_compliance = contains_any(ctx.normalized_corpus, {"compliance", "regulatory", "regulation", "accreditation", "audit", "iso", "gdpr", "hipaa"});
    ctx.requires_approval_workflows = contains_any(ctx.normalized_corpus, {"workflow", "approval", "review", "sign-off", "dual control"});
    return ctx;
}

core::Result<DiscoverySession> AdaptiveDiscoveryEngine::start_session(
    std::string session_id,
    OrganisationOnboardingProfile onboarding
) const {
    if (!core::is_valid_key_part(session_id) ||
        !core::is_valid_key_part(onboarding.organisation_id.value) ||
        trim(onboarding.organisation_name).empty() ||
        trim(onboarding.description).empty()) {
        return core::Result<DiscoverySession>::err(
            core::ErrorCode::InvalidArgument,
            "session_id, organisation_id, organisation_name, and description are required"
        );
    }

    DiscoverySession session;
    session.session_id = std::move(session_id);
    session.organisation_id = onboarding.organisation_id;
    session.owner_actor_id = onboarding.initiating_actor_id;
    session.created_at = core::now_utc();
    session.updated_at = session.created_at;
    session.onboarding = std::move(onboarding);

    if (auto res = reassess(session); !res) {
        return core::Result<DiscoverySession>::err(res.error());
    }
    return core::Result<DiscoverySession>::ok(std::move(session));
}

core::VoidResult AdaptiveDiscoveryEngine::update_onboarding(
    DiscoverySession& session,
    OrganisationOnboardingProfile onboarding
) const {
    if (onboarding.organisation_id != session.organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied,
            "Onboarding profile organisation_id does not match discovery session tenant"
        );
    }
    if (trim(onboarding.organisation_name).empty() || trim(onboarding.description).empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument,
            "organisation_name and description cannot be empty"
        );
    }
    session.onboarding = std::move(onboarding);
    session.updated_at = core::now_utc();
    return reassess(session);
}

core::VoidResult AdaptiveDiscoveryEngine::submit_answer(
    DiscoverySession& session,
    const std::string& question_id,
    AnswerValue answer,
    const core::AccountId& actor_id,
    org_model::InformationOrigin origin
) const {
    const auto qit = session.question_registry.find(question_id);
    if (qit == session.question_registry.end()) {
        return core::VoidResult::err(
            core::ErrorCode::NotFound,
            "Clarification question '" + question_id + "' not found in discovery session"
        );
    }
    if (!is_human_origin(origin)) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Clarification answers must originate from an authorised human or organisation declaration"
        );
    }

    // 1. Validate answer against expected answer type, allowed options, and structured schema
    const auto summary_res = validate_and_summarize_answer(qit->second, answer);
    if (!summary_res) {
        return core::VoidResult::err(summary_res.error());
    }

    // 2. Store answer with provenance and preserve revision history (never silently drop earlier answers)
    std::uint64_t next_rev = 1U;
    if (const auto prev = session.current_answers.find(question_id); prev != session.current_answers.end()) {
        next_rev = prev->second.revision + 1U;
        for (auto& hist : session.answer_history) {
            if (hist.question_id == question_id && hist.active) {
                hist.active = false;
            }
        }
    }

    AnswerRecord rec;
    rec.question_id = question_id;
    rec.value = std::move(answer);
    rec.answered_by = actor_id;
    rec.origin = origin;
    rec.answered_at = core::now_utc();
    rec.revision = next_rev;
    rec.normalized_summary = summary_res.value();
    rec.active = true;

    session.current_answers.insert_or_assign(question_id, rec);
    session.answer_history.push_back(rec);
    session.updated_at = rec.answered_at;

    // Steps 3–8: Update knowledge, re-analyse, recalculate gaps, spawn follow-ups,
    // supersede obsolete questions, and rebuild proposal.
    return reassess(session);
}

core::VoidResult AdaptiveDiscoveryEngine::confirm_exclusion(
    DiscoverySession& session,
    const std::string& capability_key,
    bool confirmed_excluded,
    const core::AccountId& actor_id,
    org_model::InformationOrigin origin,
    std::string rationale
) const {
    if (!is_human_origin(origin)) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "AI or automated systems cannot confirm or reject capability exclusions"
        );
    }
    if (trim(capability_key).empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "capability_key is required"
        );
    }
    session.human_exclusion_decisions.insert_or_assign(capability_key, confirmed_excluded);
    session.human_exclusion_actors.insert_or_assign(capability_key, actor_id);
    session.human_exclusion_rationales.insert_or_assign(capability_key, std::move(rationale));
    session.updated_at = core::now_utc();
    return reassess(session);
}

core::VoidResult AdaptiveDiscoveryEngine::resolve_contradiction(
    DiscoverySession& session,
    const std::string& contradiction_id,
    const core::AccountId& actor_id,
    org_model::InformationOrigin origin,
    std::string resolution_summary,
    std::optional<std::string> preferred_answer_question_id,
    std::optional<AnswerValue> preferred_answer
) const {
    if (!is_human_origin(origin)) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only an authorised human may resolve contradictory organisational information"
        );
    }
    if (trim(resolution_summary).empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "resolution_summary is required"
        );
    }

    ContradictionRecord resolved;
    resolved.id = contradiction_id;
    resolved.resolved = true;
    resolved.resolution_summary = std::move(resolution_summary);
    resolved.resolved_by = actor_id;
    resolved.resolved_at = core::now_utc();
    session.resolved_contradictions.insert_or_assign(contradiction_id, std::move(resolved));

    if (preferred_answer_question_id.has_value() && preferred_answer.has_value() &&
        session.question_registry.contains(*preferred_answer_question_id)) {
        if (auto ares = submit_answer(
                session, *preferred_answer_question_id, *preferred_answer, actor_id, origin
            ); !ares) {
            return ares;
        }
        return core::VoidResult::ok(core::Unit{});
    }

    session.updated_at = core::now_utc();
    return reassess(session);
}

core::VoidResult AdaptiveDiscoveryEngine::reassess(DiscoverySession& session) const {
    ++session.iteration;
    const DiscoveryKnowledgeContext ctx = extract_context(session);

    DiscoveryAnalysis analysis;
    analysis.description_too_vague = ctx.description_too_vague;
    analysis.detects_free_service_model = ctx.is_free_service.value_or(false) && !ctx.billing_required.value_or(false);
    analysis.detects_billing_required = ctx.billing_required.value_or(false);
    analysis.detects_mixed_funding = ctx.is_free_service.value_or(false) && ctx.billing_required.value_or(false);

    if (analysis.detects_mixed_funding) add_unique_signal(analysis.detected_signals, "mixed_funding");
    if (analysis.detects_free_service_model) add_unique_signal(analysis.detected_signals, "free_service_no_billing");
    if (analysis.detects_billing_required) add_unique_signal(analysis.detected_signals, "billing_required");
    if (ctx.receives_government_funding.value_or(false)) add_unique_signal(analysis.detected_signals, "government_funding");
    if (ctx.receives_grants_or_donations.value_or(false)) add_unique_signal(analysis.detected_signals, "grants_or_donations");
    if (ctx.accepts_insurance.value_or(false)) add_unique_signal(analysis.detected_signals, "insurance_claims");
    if (ctx.mentions_clinical_domain) add_unique_signal(analysis.detected_signals, "clinical_operations");
    if (ctx.mentions_education_domain) add_unique_signal(analysis.detected_signals, "academic_operations");
    if (ctx.mentions_research_domain) add_unique_signal(analysis.detected_signals, "research_operations");
    if (ctx.mentions_production_domain) add_unique_signal(analysis.detected_signals, "manufacturing_operations");
    if (ctx.multi_branch.value_or(false)) add_unique_signal(analysis.detected_signals, "multi_site");
    if (ctx.requires_approval_workflows.value_or(false)) add_unique_signal(analysis.detected_signals, "workflow_governance");
    if (ctx.description_too_vague) add_unique_signal(analysis.detected_signals, "description_too_vague");

    std::vector<ClarificationQuestion> generated_questions;
    for (const auto& eval : evaluators_) {
        eval->evaluate(
            session, ctx,
            analysis.knowledge_items,
            analysis.capability_dependencies,
            generated_questions,
            analysis.contradictions
        );
    }

    // Track which question IDs remain relevant in THIS iteration.
    std::unordered_set<std::string> still_relevant;
    for (auto& gq : generated_questions) {
        still_relevant.insert(gq.id);
        auto it = session.question_registry.find(gq.id);
        if (it == session.question_registry.end()) {
            // New question generated for current knowledge gap.
            if (const auto ans_it = session.current_answers.find(gq.id);
                ans_it != session.current_answers.end() && ans_it->second.active) {
                gq.status = QuestionStatus::Answered;
                gq.latest_answer = ans_it->second;
            }
            session.question_registry.insert_or_assign(gq.id, gq);
        } else {
            // Update metadata while preserving existing answered status & history.
            auto& existing = it->second;
            existing.text = gq.text;
            existing.reason = gq.reason;
            existing.related_capability_key = gq.related_capability_key;
            existing.related_decision = gq.related_decision;
            existing.importance = gq.importance;
            existing.mandatory = gq.mandatory;
            existing.conditional = gq.conditional;
            existing.triggered_by_question_id = gq.triggered_by_question_id;
            existing.condition_summary = gq.condition_summary;
            existing.answer_type = gq.answer_type;
            existing.allowed_options = gq.allowed_options;
            existing.required_structured_keys = gq.required_structured_keys;

            if (const auto ans_it = session.current_answers.find(gq.id);
                ans_it != session.current_answers.end() && ans_it->second.active) {
                existing.status = QuestionStatus::Answered;
                existing.latest_answer = ans_it->second;
                existing.status_reason = "Answered by " + ans_it->second.answered_by.value;
            } else if (existing.status == QuestionStatus::Superseded ||
                       existing.status == QuestionStatus::NotApplicable) {
                // Question became relevant again after an earlier answer changed!
                existing.status = QuestionStatus::Open;
                existing.status_reason = "Re-opened after updated discovery information";
                ++existing.revision;
            }
        }
    }

    // Mark previously generated questions that are NO LONGER relevant as Superseded!
    for (auto& [qid, q] : session.question_registry) {
        if (!still_relevant.contains(qid) &&
            q.status != QuestionStatus::Superseded &&
            q.status != QuestionStatus::NotApplicable) {
            q.status = q.conditional ? QuestionStatus::Superseded : QuestionStatus::NotApplicable;
            q.status_reason = "No longer relevant based on updated organisational facts or answers";
        }
        analysis.all_questions.push_back(q);
        if (q.status == QuestionStatus::Open ||
            q.status == QuestionStatus::AwaitingVerification ||
            q.status == QuestionStatus::Contradictory) {
            analysis.active_questions.push_back(q);
            analysis.ambiguities.push_back(q.text);
        }
    }

    // Check resolved contradictions
    for (const auto& [cid, rc] : session.resolved_contradictions) {
        (void)cid;
        analysis.contradictions.push_back(rc);
    }

    // Mark any question tied to an active contradiction
    for (const auto& c : analysis.contradictions) {
        if (c.resolved) continue;
        analysis.ambiguities.push_back("CONTRADICTION: " + c.description);
    }

    // Assess multi-dimensional completeness (never a bare percentage)
    analysis.completeness = assess_discovery_completeness(
        session, analysis.knowledge_items, analysis.all_questions, analysis.contradictions
    );

    // Synthesize updated ModelProposal (AiSuggested only; human approval still required)
    synthesize_proposal(
        session, ctx, analysis.knowledge_items, analysis.capability_dependencies,
        analysis.active_questions, analysis
    );

    session.latest_analysis = std::move(analysis);
    session.updated_at = core::now_utc();
    return core::VoidResult::ok(core::Unit{});
}

org_model::ModelProposal AdaptiveDiscoveryEngine::build_proposal(
    const DiscoverySession& session,
    const core::AccountId& proposing_actor_id
) const {
    org_model::ModelProposal proposal = session.latest_analysis.proposal;
    proposal.organisation_id = session.organisation_id;
    proposal.proposing_actor_id = proposing_actor_id;
    return proposal;
}

core::VoidResult AdaptiveDiscoveryEngine::submit_proposal(
    const DiscoverySession& session,
    const core::AccountId& proposing_actor_id,
    org_model::IOrganisationUnderstandingConsumer& consumer
) const {
    return consumer.apply_proposal(build_proposal(session, proposing_actor_id));
}

} // namespace mindweave::understanding
