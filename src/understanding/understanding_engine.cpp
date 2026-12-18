#include "mindweave/understanding/understanding_engine.hpp"

#include <algorithm>
#include <cctype>

namespace mindweave::understanding {

namespace {

[[nodiscard]] std::string to_lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

[[nodiscard]] bool contains_any(std::string_view haystack, std::initializer_list<std::string_view> needles) {
    for (const auto n : needles) {
        if (haystack.find(n) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

org_model::CapabilityEntry make_suggested_cap(
    const core::OrganisationId& org_id,
    std::string id,
    std::string key,
    std::string name,
    org_model::CapabilityStatus status,
    std::string rationale
) {
    org_model::CapabilityEntry c;
    c.id = org_model::CapabilityId{std::move(id)};
    c.organisation_id = org_id;
    c.key = std::move(key);
    c.name = std::move(name);
    c.status = status;
    c.origin = org_model::InformationOrigin::AiSuggested;
    c.implementation_available = (status != org_model::CapabilityStatus::SupportedNotImplemented);
    c.rationale = std::move(rationale);
    return c;
}

org_model::ClarificationRequest make_clarification(
    const core::OrganisationId& org_id,
    std::string id,
    std::string question,
    std::string context,
    std::optional<org_model::CapabilityId> cap = std::nullopt
) {
    org_model::ClarificationRequest cl;
    cl.id = org_model::ClarificationId{std::move(id)};
    cl.organisation_id = org_id;
    cl.question = std::move(question);
    cl.context = std::move(context);
    cl.related_capability_id = std::move(cap);
    cl.asked_by_origin = org_model::InformationOrigin::AiSuggested;
    cl.resolved = false;
    return cl;
}

} // namespace

core::Result<UnderstandingAnalysis> OrganisationUnderstandingEngine::analyze(
    const OrganisationDescriptionInput& input
) const {
    if (!core::is_valid_key_part(input.organisation_id.value) || input.description_text.empty()) {
        return core::Result<UnderstandingAnalysis>::err(
            core::ErrorCode::InvalidArgument,
            "organisation_id and description_text are required for understanding analysis"
        );
    }

    std::string combined = input.description_text;
    for (const auto& g : input.stated_goals) {
        combined.append(" ");
        combined.append(g);
    }
    std::string excl_text;
    for (const auto& e : input.stated_exclusions) {
        excl_text.append(" ");
        excl_text.append(e);
    }
    const std::string lower = to_lower(combined);
    const std::string lower_excl = to_lower(excl_text);

    UnderstandingAnalysis out;
    out.proposal.organisation_id = input.organisation_id;
    out.proposal.proposing_actor_id = input.proposing_actor_id;

    // Detect explicit billing exclusion FIRST so a free hospital is never misclassified as fee-for-service.
    const bool explicit_no_billing =
        contains_any(lower, {"no patient billing", "without patient billing", "without billing",
                             "no billing", "free service", "entirely free", "do not charge",
                             "no charge", "free healthcare"}) ||
        contains_any(lower_excl, {"billing", "patient billing", "payment", "invoicing"});

    const bool mentions_billing =
        !explicit_no_billing &&
        contains_any(lower, {"billing", "invoice", "fee-for-service", "charge patients",
                             "payments", "subscription", "tuition"});

    if (explicit_no_billing) {
        out.detects_free_service_model = true;
        out.detected_signals.push_back("free_service_no_billing");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-billing", "patient.billing", "Customer/Patient Billing",
            org_model::CapabilityStatus::ExplicitlyExcluded,
            "Excluded based on explicit free-service / no-billing statement"
        ));
    } else if (mentions_billing) {
        out.detects_billing_required = true;
        out.detected_signals.push_back("billing_required");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-billing", "patient.billing", "Billing & Invoicing",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Billing/payment terms detected in description; awaiting human confirmation"
        ));
    } else {
        out.ambiguities.push_back("Financial charging/billing model not specified");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-billing", "finance.billing", "Billing & Invoicing",
            org_model::CapabilityStatus::Undetermined,
            "Insufficient evidence in organisation description to determine billing need"
        ));
        out.proposal.clarification_requests.push_back(make_clarification(
            input.organisation_id, "clar-u-billing",
            "Does this organisation bill recipients/customers or operate without direct charges?",
            "Detected missing revenue/billing signal",
            org_model::CapabilityId{"cap-u-billing"}
        ));
    }

    if (contains_any(lower, {"grant", "donation", "non-profit", "nonprofit", "charity", "publicly funded", "public budget"})) {
        out.detected_signals.push_back("grants_or_public_funding");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-grants", "finance.grants", "Grant & Budget Tracking",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Grant, donation, or public funding model detected"
        ));
    }

    if (contains_any(lower, {"insurance", "insurer", "claims"})) {
        out.detected_signals.push_back("insurance_claims");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-insurance", "finance.insurance_claims", "Insurance Claims",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Insurance claim terms detected"
        ));
    }

    if (contains_any(lower, {"hospital", "patient", "clinic", "healthcare", "medical"})) {
        out.detected_signals.push_back("clinical_operations");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-records", "records.case_management", "Case & Clinical Records",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Clinical/patient operations detected"
        ));
    }

    if (contains_any(lower, {"university", "student", "faculty", "course", "academic",
                             "school", "teacher", "pupil", "classroom", "curriculum"})) {
        out.detected_signals.push_back("academic_operations");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-academic", "academic.course_mgmt", "Academic & Student Services",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Academic/school operations detected"
        ));
    }

    if (contains_any(lower, {"laboratory", "instrument", "experiment", "calibration", "research"})) {
        out.detected_signals.push_back("research_operations");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-instruments", "assets.instrument_tracking", "Instrument & Calibration Tracking",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Research laboratory and equipment terms detected"
        ));
    }

    if (contains_any(lower, {"manufacturing", "production", "factory", "plant", "warehouse", "supply chain"})) {
        out.detected_signals.push_back("manufacturing_operations");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-mfg", "ops.production_planning", "Production & Supply-Chain Coordination",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Production/manufacturing operations detected"
        ));
    }

    // Universal baseline operational signals applicable even to unknown organisation types
    if (contains_any(lower, {"branch", "campus", "location", "office", "site", "region"})) {
        out.detected_signals.push_back("multi_site");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-branch", "org.multi_branch_sync", "Multi-Branch Coordination",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Multiple physical sites/branches mentioned"
        ));
    } else {
        out.ambiguities.push_back("Single-site vs multi-branch topology not explicitly declared");
        out.proposal.clarification_requests.push_back(make_clarification(
            input.organisation_id, "clar-u-sites",
            "Does this organisation operate from a single location or multiple branches/sites?",
            "No multi-site indicator detected"
        ));
    }

    if (contains_any(lower, {"workflow", "approval", "review", "compliance", "audit"})) {
        out.detected_signals.push_back("workflow_governance");
        out.proposal.suggested_capabilities.push_back(make_suggested_cap(
            input.organisation_id, "cap-u-workflow", "ops.workflows", "Workflow & Approval Automation",
            org_model::CapabilityStatus::RequiredUnconfirmed,
            "Structured approvals or compliance reviews mentioned"
        ));
    }

    // Always capture an unconfirmed requirement summarizing the organisation's stated objective.
    org_model::RequirementEntry req;
    req.id = org_model::RequirementId{"req-u-core"};
    req.organisation_id = input.organisation_id;
    req.title = "Core Operating Environment for " + input.organisation_name;
    req.description = input.description_text;
    req.confirmation_status = org_model::CapabilityStatus::RequiredUnconfirmed;
    req.origin = org_model::InformationOrigin::AiSuggested;
    req.mandatory = true;
    req.evidence_or_source = "organisation_description";
    out.proposal.suggested_requirements.push_back(std::move(req));

    out.proposal.rationale =
        "Deterministic analysis of supplied organisational description; all suggested capabilities require human review.";
    return core::Result<UnderstandingAnalysis>::ok(std::move(out));
}

core::Result<UnderstandingAnalysis> OrganisationUnderstandingEngine::analyze_and_submit(
    const OrganisationDescriptionInput& input,
    org_model::IOrganisationUnderstandingConsumer& consumer
) const {
    auto analysis = analyze(input);
    if (!analysis) {
        return analysis;
    }
    if (auto res = consumer.apply_proposal(analysis.value().proposal); !res) {
        return core::Result<UnderstandingAnalysis>::err(res.error());
    }
    return analysis;
}

} // namespace mindweave::understanding
