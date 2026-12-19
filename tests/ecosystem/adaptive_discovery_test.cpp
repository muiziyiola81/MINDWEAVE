#include "mindweave/ecosystem/ecosystem_host.hpp"
#include "mindweave/understanding/discovery_engine.hpp"
#include "test_runner.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace mindweave;
using namespace mindweave::core;
using namespace mindweave::org_model;
using namespace mindweave::understanding;

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name)
        : path(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void bootstrap_org(
    ecosystem::EcosystemHost& host,
    const std::string& org_id,
    const std::string& org_name,
    const std::string& leader_id
) {
    BootstrapOrganisationRequest req;
    req.organisation_id = OrganisationId{org_id};
    req.organisation_name = org_name;
    req.leader_account_id = AccountId{leader_id};
    req.leader_display_name = org_name + " Director";
    req.leader_email = "lead@" + org_id + ".example";
    req.leader_device_id = DeviceId{org_id + "-dev-1"};
    req.leader_device_name = "Director Laptop";
    req.leader_platform = foundation::TargetPlatform::Linux;
    MW_EXPECT_TRUE(host.core().bootstrap_organisation(req).has_value());
}

[[nodiscard]] bool has_active_question(const DiscoverySession& s, const std::string& qid) {
    for (const auto& q : s.latest_analysis.active_questions) {
        if (q.id == qid) return true;
    }
    return false;
}

[[nodiscard]] std::optional<CapabilityEntry> find_proposed_cap(
    const DiscoverySession& s,
    const std::string& key
) {
    for (const auto& c : s.latest_analysis.proposal.suggested_capabilities) {
        if (c.key == key) return c;
    }
    return std::nullopt;
}

[[nodiscard]] bool has_question_status(
    const DiscoverySession& s,
    const std::string& qid,
    QuestionStatus status
) {
    const auto it = s.question_registry.find(qid);
    return it != s.question_registry.end() && it->second.status == status;
}

[[nodiscard]] bool has_nav_module(const runtime::GeneratedEnvironment& env, const std::string& key) {
    for (const auto& n : env.navigation_items) {
        if (n.module_key == key) return true;
    }
    return false;
}

// 1. Free public hospital
MW_TEST(scenario_01_free_public_hospital) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"hosp-free"};
    ob.initiating_actor_id = AccountId{"dir-1"};
    ob.organisation_name = "Civic Relief Public Hospital";
    ob.description =
        "A publicly funded hospital delivering entirely free healthcare with no patient billing to all citizens.";
    ob.purpose_and_mission = "Provide universal free medical care without direct charges.";
    ob.main_activities_and_services = {"Emergency triage", "Inpatient care", "Outpatient clinics"};
    ob.stakeholders = {"patients", "citizens"};
    ob.employees_and_roles = {"doctors", "nurses", "administrators"};

    auto sr = engine.start_session("s-hosp-free", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.detects_free_service_model);
    MW_EXPECT_TRUE(!s.latest_analysis.detects_billing_required);

    // Billing exclusion is inferred as AI-suggested and awaits human confirmation!
    const auto bill = find_proposed_cap(s, "patient.billing");
    MW_EXPECT_TRUE(bill.has_value());
    MW_EXPECT_EQ(bill->status, CapabilityStatus::ExplicitlyExcluded);
    MW_EXPECT_EQ(bill->origin, InformationOrigin::AiSuggested);
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.awaiting_verification.empty());
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.ready_for_human_approval);

    // Relevant hospital discovery questions generated (grants/insurance/EHR/temp staff/branches)
    MW_EXPECT_TRUE(has_active_question(s, "q-fin-grants-donations"));
    MW_EXPECT_TRUE(has_active_question(s, "q-ins-accepted"));
    MW_EXPECT_TRUE(has_active_question(s, "q-records-electronic"));
    MW_EXPECT_TRUE(has_active_question(s, "q-workforce-temp-staff"));
    MW_EXPECT_TRUE(has_active_question(s, "q-struct-multi-branch"));
    // Insurance claims workflow MUST NOT be asked unless insurance is confirmed!
    MW_EXPECT_TRUE(!has_active_question(s, "q-ins-claims-workflow"));

    // Human confirms billing exclusion & grants -> still NO billing, grants recommended
    MW_EXPECT_TRUE(engine.confirm_exclusion(
        s, "patient.billing", true, AccountId{"dir-1"},
        InformationOrigin::HumanConfirmed, "Charter prohibits patient billing"
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-fin-grants-donations", AnswerValue::yes_no(true), AccountId{"dir-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-struct-multi-branch", AnswerValue::yes_no(false), AccountId{"dir-1"}
    ).has_value());

    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.grants").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "treasury.budgets").has_value());
    MW_EXPECT_TRUE(s.latest_analysis.completeness.ready_for_human_approval);
}

// 2. Private fee-for-service hospital
MW_TEST(scenario_02_private_fee_for_service_hospital) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"hosp-priv"};
    ob.initiating_actor_id = AccountId{"dir-2"};
    ob.organisation_name = "Harbor Private Hospital";
    ob.description =
        "A private fee-for-service hospital with patient billing, payments, insurance claims, electronic patient records, and multiple branches.";
    ob.main_activities_and_services = {"Surgical care", "Diagnostics", "Outpatient consultations"};
    ob.stakeholders = {"patients", "insurers"};

    auto sr = engine.start_session("s-hosp-priv", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.detects_billing_required);
    MW_EXPECT_TRUE(!s.latest_analysis.detects_free_service_model);
    const auto bill = find_proposed_cap(s, "patient.billing");
    MW_EXPECT_TRUE(bill.has_value());
    MW_EXPECT_EQ(bill->status, CapabilityStatus::RequiredUnconfirmed);
    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.insurance_claims").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "org.multi_branch_sync").has_value());
    // Must NEVER emit RequiredConfirmed from AI discovery
    for (const auto& c : s.latest_analysis.proposal.suggested_capabilities) {
        MW_EXPECT_TRUE(c.status != CapabilityStatus::RequiredConfirmed);
    }
    // Dependency extracted: billing -> treasury.accounting
    bool has_dep = false;
    for (const auto& d : s.latest_analysis.capability_dependencies) {
        if (d.capability_key == "patient.billing" && d.depends_on_key == "treasury.accounting") {
            has_dep = true;
        }
    }
    MW_EXPECT_TRUE(has_dep);
}

// 3. Hospital with mixed funding
MW_TEST(scenario_03_mixed_funding_hospital) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"hosp-mixed"};
    ob.initiating_actor_id = AccountId{"dir-3"};
    ob.organisation_name = "Unity Regional Hospital";
    ob.description =
        "Regional hospital operating under mixed funding: free healthcare for eligible low-income citizens, fee-for-service billing for insured patients, and government grants.";
    ob.main_activities_and_services = {"Primary care", "Maternity ward", "Emergency response"};

    auto sr = engine.start_session("s-hosp-mixed", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.detects_mixed_funding);
    MW_EXPECT_TRUE(s.latest_analysis.contradictions.empty());
    MW_EXPECT_TRUE(has_active_question(s, "q-fin-mixed-rules"));
    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.grants").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "patient.billing").has_value());
}

// 4. Hospital with unknown financial arrangements
MW_TEST(scenario_04_hospital_unknown_finances) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"hosp-unk"};
    ob.initiating_actor_id = AccountId{"dir-4"};
    ob.organisation_name = "New Horizon Medical Center";
    ob.description = "A community hospital providing inpatient wards, surgical care, and emergency services.";
    ob.main_activities_and_services = {"Emergency care", "Surgery", "Diagnostics"};

    auto sr = engine.start_session("s-hosp-unk", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(!s.latest_analysis.completeness.ready_for_model_construction);
    MW_EXPECT_TRUE(has_active_question(s, "q-fin-billing-required"));
    MW_EXPECT_TRUE(has_active_question(s, "q-fin-model-type"));
    const auto bill = find_proposed_cap(s, "patient.billing");
    MW_EXPECT_TRUE(bill.has_value());
    MW_EXPECT_EQ(bill->status, CapabilityStatus::Undetermined);
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.blocking_reasons.empty());
}

// 5. School with tuition fees
MW_TEST(scenario_05_school_with_tuition_fees) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"sch-tuition"};
    ob.initiating_actor_id = AccountId{"prin-1"};
    ob.organisation_name = "Oakridge Preparatory School";
    ob.description =
        "A private K-12 school with teachers, pupils, classrooms, curriculum management, and annual tuition fees across a single campus.";

    auto sr = engine.start_session("s-sch-tuition", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.detects_billing_required);
    MW_EXPECT_TRUE(find_proposed_cap(s, "education.tuition_billing").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "academic.course_mgmt").has_value());
    MW_EXPECT_TRUE(!find_proposed_cap(s, "records.case_management").has_value());
    MW_EXPECT_TRUE(!has_active_question(s, "q-ins-accepted")); // no clinical insurance irrelevant question
}

// 6. Free educational institution
MW_TEST(scenario_06_free_educational_institution) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"edu-free"};
    ob.initiating_actor_id = AccountId{"rector-1"};
    ob.organisation_name = "Open Peoples Academy";
    ob.description =
        "A tuition-free educational academy funded by philanthropic grants and public donations, offering open courses to students.";
    ob.explicit_exclusions_and_constraints = {"No tuition billing"};

    auto sr = engine.start_session("s-edu-free", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.detects_free_service_model);
    MW_EXPECT_TRUE(!s.latest_analysis.detects_billing_required);
    const auto bill = find_proposed_cap(s, "education.tuition_billing");
    MW_EXPECT_TRUE(bill.has_value());
    MW_EXPECT_EQ(bill->status, CapabilityStatus::ExplicitlyExcluded);
    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.grants").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "academic.course_mgmt").has_value());
}

// 7. Research laboratory
MW_TEST(scenario_07_research_laboratory) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"lab-1"};
    ob.initiating_actor_id = AccountId{"pi-1"};
    ob.organisation_name = "Helios Materials Research Laboratory";
    ob.description =
        "Scientific research laboratory running spectroscopy experiments, precision instruments, calibration logs, and grant-funded projects.";
    ob.technology_and_equipment = {"Spectrometer", "Electron microscope"};

    auto sr = engine.start_session("s-lab-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(find_proposed_cap(s, "assets.instrument_tracking").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.grants").has_value());
    MW_EXPECT_TRUE(!find_proposed_cap(s, "patient.billing").has_value());
    MW_EXPECT_TRUE(!find_proposed_cap(s, "academic.course_mgmt").has_value());
}

// 8. Manufacturing organisation
MW_TEST(scenario_08_manufacturing_organisation) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"mfg-1"};
    ob.initiating_actor_id = AccountId{"coo-1"};
    ob.organisation_name = "Atlas Precision Manufacturing";
    ob.description =
        "Manufacturing factory operating production lines, customer invoicing, raw material warehouse, and supply chain logistics across multiple sites.";
    ob.regulatory_and_governance_requirements = {"ISO 9001 quality audits"};

    auto sr = engine.start_session("s-mfg-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    const auto& s = sr.value();

    MW_EXPECT_TRUE(find_proposed_cap(s, "ops.production_planning").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "ops.inventory_management").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "finance.billing").has_value());
    MW_EXPECT_TRUE(find_proposed_cap(s, "org.multi_branch_sync").has_value());
    MW_EXPECT_TRUE(!find_proposed_cap(s, "records.case_management").has_value());
}

// 9. Multi-branch organisation
MW_TEST(scenario_09_multi_branch_organisation) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"mb-1"};
    ob.initiating_actor_id = AccountId{"ceo-1"};
    ob.organisation_name = "Continental Civic Cooperative";
    ob.description = "A community service cooperative coordinating programmes across regional branches with occasional offline connectivity.";
    ob.departments_divisions_and_branches = {"HQ Branch", "North Regional Branch", "South Regional Branch"};
    ob.funding_and_financial_model = "Grants and donations only, no billing.";

    auto sr = engine.start_session("s-mb-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(has_active_question(s, "q-branch-sync-policy"));
    MW_EXPECT_TRUE(find_proposed_cap(s, "org.multi_branch_sync").has_value());
    // Invalid structured answer missing required key is rejected
    MW_EXPECT_TRUE(!engine.submit_answer(
        s, "q-branch-sync-policy",
        AnswerValue::structured({{"branch_count", "3"}}),
        AccountId{"ceo-1"}
    ).has_value());
    // Valid structured answer succeeds
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-branch-sync-policy",
        AnswerValue::structured({
            {"branch_count", "3"},
            {"offline_required", "true"},
            {"sync_authority", "hq_human_review"}
        }),
        AccountId{"ceo-1"}
    ).has_value());
    MW_EXPECT_TRUE(has_question_status(s, "q-branch-sync-policy", QuestionStatus::Answered));
}

// 10. Organisation with contradictory information
MW_TEST(scenario_10_contradictory_information) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"contra-1"};
    ob.initiating_actor_id = AccountId{"dir-c"};
    ob.organisation_name = "Ambiguous Health Trust";
    ob.description =
        "Single location hospital offering entirely free healthcare with no billing, yet also requiring fee-for-service invoicing and patient payments.";
    ob.departments_divisions_and_branches = {"North Branch", "South Branch"};

    auto sr = engine.start_session("s-contra-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.contradictions.size() >= 2U);
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.contradictions_blocking.empty());
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.ready_for_model_construction);

    // Non-human CANNOT resolve contradictions
    MW_EXPECT_TRUE(!engine.resolve_contradiction(
        s, "contra-fin-billing", AccountId{"ai-1"},
        InformationOrigin::AiSuggested, "AI guesses billing is false"
    ).has_value());

    // Human resolves both contradictions
    MW_EXPECT_TRUE(engine.resolve_contradiction(
        s, "contra-fin-billing", AccountId{"dir-c"},
        InformationOrigin::HumanConfirmed, "Confirmed free care with zero patient billing"
    ).has_value());
    MW_EXPECT_TRUE(engine.resolve_contradiction(
        s, "contra-struct-branches", AccountId{"dir-c"},
        InformationOrigin::HumanConfirmed, "Two regional branches operate under one charter"
    ).has_value());
    MW_EXPECT_TRUE(s.latest_analysis.completeness.contradictions_blocking.empty());
}

// 11. Organisation whose description is too vague
MW_TEST(scenario_11_vague_description) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"vague-1"};
    ob.initiating_actor_id = AccountId{"founder-1"};
    ob.organisation_name = "Mystery Collective";
    ob.description = "We help people do things.";

    auto sr = engine.start_session("s-vague-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(s.latest_analysis.description_too_vague);
    MW_EXPECT_TRUE(has_active_question(s, "q-core-mission"));
    MW_EXPECT_TRUE(has_active_question(s, "q-core-activities"));
    MW_EXPECT_TRUE(has_active_question(s, "q-core-stakeholders"));
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.ready_for_model_construction);

    // Invalid answer types rejected
    MW_EXPECT_TRUE(!engine.submit_answer(
        s, "q-core-stakeholders", AnswerValue::yes_no(true), AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(!engine.submit_answer(
        s, "q-core-stakeholders", AnswerValue::multi_choice({"invalid_option"}), AccountId{"founder-1"}
    ).has_value());

    // Answering essential foundational questions advances discovery without assuming a category!
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-core-mission", AnswerValue::text("Preserve indigenous heirloom seeds and share knowledge globally."),
        AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-core-activities", AnswerValue::text("Seed vault cataloging, lending exchanges, and community workshops."),
        AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-core-stakeholders", AnswerValue::multi_choice({"members", "partners"}),
        AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-fin-billing-required", AnswerValue::yes_no(false), AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-fin-model-type", AnswerValue::single_choice("grants_and_donations"), AccountId{"founder-1"}
    ).has_value());
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-struct-multi-branch", AnswerValue::yes_no(false), AccountId{"founder-1"}
    ).has_value());

    MW_EXPECT_TRUE(!s.latest_analysis.description_too_vague);
    MW_EXPECT_TRUE(s.latest_analysis.completeness.essential_missing.empty());
    MW_EXPECT_TRUE(s.latest_analysis.completeness.ready_for_model_construction);
}

// 12. Organisation whose answers introduce new conditional follow-up questions
MW_TEST(scenario_12_answers_unlock_conditional_follow_ups) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"cond-1"};
    ob.initiating_actor_id = AccountId{"dir-k"};
    ob.organisation_name = "Mercy Clinic";
    ob.description = "Community clinic offering general medical consultations and preventive healthcare.";

    auto sr = engine.start_session("s-cond-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(has_active_question(s, "q-ins-accepted"));
    MW_EXPECT_TRUE(!has_active_question(s, "q-ins-claims-workflow"));

    // Confirming insurance == YES MUST dynamically unlock q-ins-claims-workflow!
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-ins-accepted", AnswerValue::yes_no(true), AccountId{"dir-k"}
    ).has_value());
    MW_EXPECT_TRUE(has_active_question(s, "q-ins-claims-workflow"));

    // Confirming multi-branch == YES MUST dynamically unlock q-branch-sync-policy!
    MW_EXPECT_TRUE(!has_active_question(s, "q-branch-sync-policy"));
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-struct-multi-branch", AnswerValue::yes_no(true), AccountId{"dir-k"}
    ).has_value());
    MW_EXPECT_TRUE(has_active_question(s, "q-branch-sync-policy"));
}

// 13. Organisation that explicitly excludes capabilities (and AI cannot confirm exclusions!)
MW_TEST(scenario_13_explicit_exclusions_and_human_confirmation) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"excl-1"};
    ob.initiating_actor_id = AccountId{"dir-e"};
    ob.organisation_name = "Pure Volunteer Relief Clinic";
    ob.description = "Volunteer medical outreach clinic running on donated supplies.";
    ob.explicit_exclusions_and_constraints = {"No patient billing", "No insurance claims", "No payroll"};

    auto sr = engine.start_session("s-excl-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    // Non-human cannot confirm exclusions!
    MW_EXPECT_TRUE(!engine.confirm_exclusion(
        s, "patient.billing", true, AccountId{"ai-1"},
        InformationOrigin::AiSuggested, "AI self-confirm attempt"
    ).has_value());

    // All three declared exclusions remain awaiting verification until human confirmation
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.ready_for_human_approval);
    MW_EXPECT_TRUE(engine.confirm_exclusion(
        s, "patient.billing", true, AccountId{"dir-e"}, InformationOrigin::HumanConfirmed, "Verified no billing"
    ).has_value());
    MW_EXPECT_TRUE(engine.confirm_exclusion(
        s, "finance.insurance_claims", true, AccountId{"dir-e"}, InformationOrigin::HumanConfirmed, "Verified no insurance"
    ).has_value());
    MW_EXPECT_TRUE(engine.confirm_exclusion(
        s, "finance.payroll", true, AccountId{"dir-e"}, InformationOrigin::HumanConfirmed, "All volunteer"
    ).has_value());

    MW_EXPECT_EQ(find_proposed_cap(s, "patient.billing")->status, CapabilityStatus::ExplicitlyExcluded);
    MW_EXPECT_EQ(find_proposed_cap(s, "finance.insurance_claims")->status, CapabilityStatus::ExplicitlyExcluded);
    MW_EXPECT_EQ(find_proposed_cap(s, "finance.payroll")->status, CapabilityStatus::ExplicitlyExcluded);
}

// 14. Organisation that leaves optional questions unanswered
MW_TEST(scenario_14_optional_questions_do_not_block_readiness) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"opt-1"};
    ob.initiating_actor_id = AccountId{"dir-o"};
    ob.organisation_name = "Riverdale Public Archive";
    ob.description =
        "Single-location public archive preserving municipal documents funded by government budget with no billing.";

    auto sr = engine.start_session("s-opt-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    MW_EXPECT_TRUE(engine.confirm_exclusion(
        s, "finance.billing", true, AccountId{"dir-o"}, InformationOrigin::HumanConfirmed, "Public archive"
    ).has_value());

    // Optional questions remain unanswered in optional_open, NOT essential_missing!
    MW_EXPECT_TRUE(!s.latest_analysis.completeness.optional_open.empty());
    MW_EXPECT_TRUE(s.latest_analysis.completeness.essential_missing.empty());
    MW_EXPECT_TRUE(s.latest_analysis.completeness.ready_for_model_construction);
    MW_EXPECT_TRUE(s.latest_analysis.completeness.ready_for_human_approval);
}

// 15. Organisation that changes an earlier answer (revision history + supersedes obsolete questions!)
MW_TEST(scenario_15_changing_earlier_answer_supersedes_obsolete_questions) {
    AdaptiveDiscoveryEngine engine;
    OrganisationOnboardingProfile ob;
    ob.organisation_id = OrganisationId{"rev-1"};
    ob.initiating_actor_id = AccountId{"dir-r"};
    ob.organisation_name = "Valley Health Network";
    ob.description = "Community clinic providing outpatient consultations and preventive healthcare.";

    auto sr = engine.start_session("s-rev-1", ob);
    MW_EXPECT_TRUE(sr.has_value());
    auto& s = sr.value();

    // First say YES to insurance -> unlocks q-ins-claims-workflow
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-ins-accepted", AnswerValue::yes_no(true), AccountId{"dir-r"}
    ).has_value());
    MW_EXPECT_TRUE(has_active_question(s, "q-ins-claims-workflow"));

    // Now CHANGE earlier answer to NO -> MUST supersede q-ins-claims-workflow & preserve history!
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-ins-accepted", AnswerValue::yes_no(false), AccountId{"dir-r"}
    ).has_value());
    MW_EXPECT_TRUE(!has_active_question(s, "q-ins-claims-workflow"));
    MW_EXPECT_TRUE(has_question_status(s, "q-ins-claims-workflow", QuestionStatus::Superseded));
    MW_EXPECT_EQ(s.current_answers.at("q-ins-accepted").revision, 2U);
    MW_EXPECT_EQ(s.answer_history.size(), 2U);
    MW_EXPECT_TRUE(!s.answer_history[0].active);
    MW_EXPECT_TRUE(s.answer_history[1].active);

    // Changing back to YES MUST re-open q-ins-claims-workflow cleanly!
    MW_EXPECT_TRUE(engine.submit_answer(
        s, "q-ins-accepted", AnswerValue::yes_no(true), AccountId{"dir-r"}
    ).has_value());
    MW_EXPECT_TRUE(has_active_question(s, "q-ins-claims-workflow"));
    MW_EXPECT_EQ(s.current_answers.at("q-ins-accepted").revision, 3U);
}

// End-to-end integration test: different organisations get genuinely different environments,
// AI cannot overwrite human confirmations, and EcosystemHost persists & syncs reactively!
MW_TEST(integration_differentiated_environments_provenance_and_extensibility) {
    TempDir tmp("mindweave_adaptive_discovery_e2e");
    ecosystem::EcosystemHost host(tmp.path);
    MW_EXPECT_TRUE(host.initialize().has_value());

    // Register a custom domain evaluator plugin to verify extensibility without editing engine core
    class MaritimeEvaluator final : public IKnowledgeGapEvaluator {
    public:
        [[nodiscard]] std::string evaluator_id() const override { return "eval.custom.maritime"; }
        void evaluate(
            const DiscoverySession&,
            const DiscoveryKnowledgeContext& ctx,
            std::vector<KnowledgeItem>& k_out,
            std::vector<CapabilityDependency>&,
            std::vector<ClarificationQuestion>& q_out,
            std::vector<ContradictionRecord>&
        ) const override {
            if (ctx.normalized_corpus.find("vessel") != std::string::npos) {
                KnowledgeItem ki;
                ki.id = "k-maritime";
                ki.kind = KnowledgeKind::PotentialRequirement;
                ki.topic = "maritime.fleet";
                ki.statement = "Vessel fleet tracking indicated";
                ki.origin = InformationOrigin::AiSuggested;
                ki.source_ref = "plugin:maritime";
                ki.related_capability_key = "maritime.vessel_tracking";
                ki.requires_human_confirmation = true;
                k_out.push_back(std::move(ki));

                ClarificationQuestion q;
                q.id = "q-maritime-ports";
                q.text = "Which port jurisdictions regulate vessel manifests?";
                q.reason = "Custom maritime plugin detected vessel operations";
                q.related_capability_key = "maritime.vessel_tracking";
                q.related_decision = "Configure maritime compliance";
                q.importance = QuestionImportance::Important;
                q.answer_type = AnswerType::Text;
                q_out.push_back(std::move(q));
            }
        }
    };
    host.discovery().register_evaluator(std::make_shared<MaritimeEvaluator>());

    // Org A: Free Public Hospital (NO billing, YES grants/budgets, YES clinical records)
    bootstrap_org(host, "org-env-free", "Free Public Hospital", "lead-free");
    OrganisationProfile prof_a;
    prof_a.organisation_id = OrganisationId{"org-env-free"};
    prof_a.display_name = "Free Public Hospital";
    MW_EXPECT_TRUE(host.org_models().create_model(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"}, ModelId{"mdl-free"}, prof_a
    ).has_value());

    OrganisationOnboardingProfile ob_a;
    ob_a.organisation_id = OrganisationId{"org-env-free"};
    ob_a.initiating_actor_id = AccountId{"lead-free"};
    ob_a.organisation_name = "Free Public Hospital";
    ob_a.description = "Publicly funded charity hospital providing entirely free healthcare with no patient billing and grant funding.";
    auto sa = host.discovery().start_session("s-env-free", ob_a);
    MW_EXPECT_TRUE(sa.has_value());
    MW_EXPECT_TRUE(host.discovery().confirm_exclusion(
        sa.value(), "patient.billing", true, AccountId{"lead-free"},
        InformationOrigin::HumanConfirmed, "No billing allowed"
    ).has_value());
    MW_EXPECT_TRUE(host.discovery().submit_proposal(
        sa.value(), AccountId{"lead-free"}, host.org_models()
    ).has_value());

    // Human confirms exclusion & clinical records + grants, sets non-billing financial model
    MW_EXPECT_TRUE(host.org_models().confirm_capability_status(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"},
        CapabilityId{"cap-d-patient-billing"}, CapabilityStatus::ExplicitlyExcluded, "Human confirmed"
    ).has_value());
    MW_EXPECT_TRUE(host.org_models().confirm_capability_status(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"},
        CapabilityId{"cap-d-records-case_management"}, CapabilityStatus::RequiredConfirmed, "Confirmed"
    ).has_value());
    MW_EXPECT_TRUE(host.org_models().confirm_capability_status(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"},
        CapabilityId{"cap-d-finance-grants"}, CapabilityStatus::RequiredConfirmed, "Confirmed"
    ).has_value());

    // Re-submitting AI proposal MUST NOT overwrite human-confirmed capability status or exclusion!
    MW_EXPECT_TRUE(host.discovery().submit_proposal(
        sa.value(), AccountId{"lead-free"}, host.org_models()
    ).has_value());
    const auto after_resubmit = host.org_models().get_model(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"}
    ).value();
    MW_EXPECT_EQ(after_resubmit.capabilities.at("cap-d-records-case_management").origin, InformationOrigin::HumanConfirmed);
    MW_EXPECT_EQ(after_resubmit.capabilities.at("cap-d-records-case_management").status, CapabilityStatus::RequiredConfirmed);
    MW_EXPECT_EQ(after_resubmit.capabilities.at("cap-d-patient-billing").origin, InformationOrigin::HumanConfirmed);

    FinancialOperatingModel fm_free;
    fm_free.id = FinancialModelId{"fm-free"};
    fm_free.organisation_id = OrganisationId{"org-env-free"};
    fm_free.mode = FinancialMode::GrantAndDonation;
    fm_free.billing_required = false;
    fm_free.accepts_grants_or_donations = true;
    fm_free.human_approval_required_for_payments = true;
    MW_EXPECT_TRUE(host.org_models().set_financial_model(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"}, fm_free
    ).has_value());

    MW_EXPECT_TRUE(host.org_models().approve_model(
        OrganisationId{"org-env-free"}, AccountId{"lead-free"}
    ).has_value());
    MW_EXPECT_TRUE(host.core().flush_service_events().has_value());

    const auto env_free = host.environments().latest_environment(OrganisationId{"org-env-free"}).value();
    MW_EXPECT_TRUE(!host.environments().is_module_enabled(OrganisationId{"org-env-free"}, "patient.billing"));
    MW_EXPECT_TRUE(host.environments().is_module_enabled(OrganisationId{"org-env-free"}, "records.case_management"));
    MW_EXPECT_TRUE(host.environments().is_module_enabled(OrganisationId{"org-env-free"}, "finance.grants"));
    MW_EXPECT_TRUE(!has_nav_module(env_free, "treasury.core"));
    MW_EXPECT_TRUE(has_nav_module(env_free, "treasury.budgets"));

    // Org B: Custom unknown Maritime Cooperative (verified plugin triggered + billing enabled)
    bootstrap_org(host, "org-env-maritime", "Fjord Maritime Collective", "lead-mar");
    OrganisationProfile prof_b;
    prof_b.organisation_id = OrganisationId{"org-env-maritime"};
    prof_b.display_name = "Fjord Maritime Collective";
    MW_EXPECT_TRUE(host.org_models().create_model(
        OrganisationId{"org-env-maritime"}, AccountId{"lead-mar"}, ModelId{"mdl-mar"}, prof_b
    ).has_value());

    OrganisationOnboardingProfile ob_b;
    ob_b.organisation_id = OrganisationId{"org-env-maritime"};
    ob_b.initiating_actor_id = AccountId{"lead-mar"};
    ob_b.organisation_name = "Fjord Maritime Collective";
    ob_b.description = "A coastal research vessel collective operating supply vessels with subscription billing.";
    auto sb = host.discovery().start_session("s-env-mar", ob_b);
    MW_EXPECT_TRUE(sb.has_value());
    MW_EXPECT_TRUE(has_active_question(sb.value(), "q-maritime-ports"));
    MW_EXPECT_TRUE(find_proposed_cap(sb.value(), "maritime.vessel_tracking").has_value());
    MW_EXPECT_TRUE(host.discovery().submit_proposal(
        sb.value(), AccountId{"lead-mar"}, host.org_models()
    ).has_value());
    MW_EXPECT_TRUE(host.org_models().confirm_capability_status(
        OrganisationId{"org-env-maritime"}, AccountId{"lead-mar"},
        CapabilityId{"cap-d-maritime-vessel_tracking"}, CapabilityStatus::RequiredConfirmed, "Confirmed"
    ).has_value());
    MW_EXPECT_TRUE(host.org_models().confirm_capability_status(
        OrganisationId{"org-env-maritime"}, AccountId{"lead-mar"},
        CapabilityId{"cap-d-finance-billing"}, CapabilityStatus::RequiredConfirmed, "Confirmed"
    ).has_value());

    FinancialOperatingModel fm_mar;
    fm_mar.id = FinancialModelId{"fm-mar"};
    fm_mar.organisation_id = OrganisationId{"org-env-maritime"};
    fm_mar.mode = FinancialMode::Subscription;
    fm_mar.billing_required = true;
    fm_mar.human_approval_required_for_payments = true;
    MW_EXPECT_TRUE(host.org_models().set_financial_model(
        OrganisationId{"org-env-maritime"}, AccountId{"lead-mar"}, fm_mar
    ).has_value());

    MW_EXPECT_TRUE(host.org_models().approve_model(
        OrganisationId{"org-env-maritime"}, AccountId{"lead-mar"}
    ).has_value());
    MW_EXPECT_TRUE(host.core().flush_service_events().has_value());

    const auto env_mar = host.environments().latest_environment(OrganisationId{"org-env-maritime"}).value();
    MW_EXPECT_TRUE(host.environments().is_module_enabled(OrganisationId{"org-env-maritime"}, "maritime.vessel_tracking"));
    MW_EXPECT_TRUE(host.environments().is_module_enabled(OrganisationId{"org-env-maritime"}, "finance.billing"));
    MW_EXPECT_TRUE(!host.environments().is_module_enabled(OrganisationId{"org-env-maritime"}, "records.case_management"));
    MW_EXPECT_TRUE(has_nav_module(env_mar, "treasury.core"));
    MW_EXPECT_TRUE(host.core().audit_log().verify_integrity_chain());

    host.shutdown();
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
