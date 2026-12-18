#include "mindweave/core/identity.hpp"
#include "mindweave/core/permissions.hpp"
#include "mindweave/core/service_bus.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/entities.hpp"
#include "mindweave/org_model/integration.hpp"
#include "mindweave/org_model/model_service.hpp"
#include "mindweave/org_model/storage.hpp"
#include "mindweave/org_model/types.hpp"
#include "mindweave/org_model/validation.hpp"
#include "test_runner.hpp"

#include <atomic>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace mindweave;
using namespace mindweave::core;
using namespace mindweave::org_model;

struct OrgFixture {
    OrganisationId org_id;
    AccountId leader_id;
};

OrgFixture bootstrap_org(UniversalCore& core, const std::string& slug, const std::string& name) {
    OrgFixture fx{
        OrganisationId{slug},
        AccountId{slug + "-leader"},
    };
    BootstrapOrganisationRequest req;
    req.organisation_id = fx.org_id;
    req.organisation_name = name;
    req.leader_account_id = fx.leader_id;
    req.leader_display_name = name + " Director";
    req.leader_email = "director@" + slug + ".example";
    req.leader_device_id = DeviceId{slug + "-dev-1"};
    req.leader_device_name = "Director Workstation";
    req.leader_platform = foundation::TargetPlatform::Linux;
    const auto res = core.bootstrap_organisation(req);
    if (!res) {
        throw std::runtime_error("bootstrap failed: " + res.error().message);
    }
    return fx;
}

OrganisationProfile make_profile(
    const OrganisationId& org_id,
    const std::string& display_name,
    const std::string& purpose,
    const std::string& summary
) {
    OrganisationProfile p;
    p.organisation_id = org_id;
    p.legal_name = display_name;
    p.display_name = display_name;
    p.purpose = purpose;
    p.operating_model_summary = summary;
    p.primary_jurisdiction = "Global";
    p.origin = InformationOrigin::OrganisationDeclared;
    return p;
}

OrganisationalUnit make_unit(
    const OrganisationId& org_id,
    const std::string& id,
    UnitKind kind,
    const std::string& name,
    std::optional<UnitId> parent = std::nullopt,
    std::optional<UnitId> branch = std::nullopt,
    const std::string& custom_kind = {}
) {
    OrganisationalUnit u;
    u.id = UnitId{id};
    u.organisation_id = org_id;
    u.parent_unit_id = std::move(parent);
    u.branch_unit_id = std::move(branch);
    u.kind = kind;
    u.custom_kind = custom_kind;
    u.name = name;
    return u;
}

CapabilityEntry make_cap(
    const OrganisationId& org_id,
    const std::string& id,
    const std::string& key,
    const std::string& name,
    CapabilityStatus status,
    InformationOrigin origin = InformationOrigin::OrganisationDeclared,
    bool impl_available = true
) {
    CapabilityEntry c;
    c.id = CapabilityId{id};
    c.organisation_id = org_id;
    c.key = key;
    c.name = name;
    c.status = status;
    c.origin = origin;
    c.implementation_available = impl_available;
    return c;
}

PositionDefinition make_position(
    const OrganisationId& org_id,
    const std::string& id,
    const std::string& unit_id,
    const std::string& title,
    std::vector<std::string> responsibilities
) {
    PositionDefinition pos;
    pos.id = PositionId{id};
    pos.organisation_id = org_id;
    pos.unit_id = UnitId{unit_id};
    pos.title = title;
    pos.responsibilities = std::move(responsibilities);
    return pos;
}

ActivityDefinition make_activity(
    const OrganisationId& org_id,
    const std::string& id,
    const std::string& unit_id,
    const std::string& name,
    std::vector<CapabilityId> required_caps,
    bool is_core = true
) {
    ActivityDefinition a;
    a.id = ActivityId{id};
    a.organisation_id = org_id;
    a.owning_unit_id = UnitId{unit_id};
    a.name = name;
    a.is_core_operation = is_core;
    a.required_capabilities = std::move(required_caps);
    return a;
}

bool has_issue_code(const ValidationReport& report, const std::string& code) {
    for (const auto& issue : report.issues) {
        if (issue.code == code) {
            return true;
        }
    }
    return false;
}

MW_TEST(demonstration_free_public_hospital_without_patient_billing) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-public-hosp", "City Free Public Hospital");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-pub-hosp"},
        make_profile(
            fx.org_id,
            "City Free Public Hospital",
            "Provide universal free healthcare funded by public grants and donations",
            "Zero patient billing; public budget and grant accounting only"
        )
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-main", UnitKind::Branch, "Central Hospital Campus")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id,
        make_unit(fx.org_id, "u-er", UnitKind::Department, "Emergency Care", UnitId{"u-main"}, UnitId{"u-main"})
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-triage", "clinical.triage", "Patient Triage", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-grants", "finance.grants", "Grant & Donation Tracking", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-billing", "patient.billing", "Patient Billing", CapabilityStatus::ExplicitlyExcluded)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-telemed", "clinical.telemedicine", "Telemedicine Follow-up",
                 CapabilityStatus::RequiredUnconfirmed, InformationOrigin::Unconfirmed, false)
    ).has_value());

    ClarificationRequest clar;
    clar.id = ClarificationId{"clar-telemed"};
    clar.organisation_id = fx.org_id;
    clar.question = "Should outpatient clinics offer video follow-ups at launch?";
    clar.related_capability_id = CapabilityId{"cap-telemed"};
    MW_EXPECT_TRUE(svc.add_clarification(fx.org_id, fx.leader_id, clar).has_value());

    FinancialOperatingModel fm;
    fm.id = FinancialModelId{"fm-pub-hosp"};
    fm.organisation_id = fx.org_id;
    fm.mode = FinancialMode::GrantAndDonation;
    fm.currency_code = "USD";
    fm.billing_required = false;
    fm.payment_processing_required = false;
    fm.insurance_claims_required = false;
    fm.accepts_grants_or_donations = true;
    fm.departmental_budgets_required = true;
    fm.payroll_required = true;
    fm.human_approval_required_for_payments = true;
    fm.funding_sources = {"Ministry of Health", "Charitable Grants"};
    MW_EXPECT_TRUE(svc.set_financial_model(fx.org_id, fx.leader_id, fm).has_value());

    MW_EXPECT_TRUE(svc.upsert_activity(
        fx.org_id, fx.leader_id,
        make_activity(fx.org_id, "act-er", "u-er", "Emergency Admissions", {CapabilityId{"cap-triage"}})
    ).has_value());

    const auto report = svc.validate_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(report.has_value());
    MW_EXPECT_TRUE(report.value().valid);
    MW_EXPECT_EQ(report.value().error_count, 0U);
    MW_EXPECT_EQ(report.value().unconfirmed_capability_count, 1U);
    MW_EXPECT_EQ(report.value().open_clarification_count, 1U);

    const auto readiness = svc.readiness_summary(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(readiness.has_value());
    MW_EXPECT_EQ(readiness.value().required_confirmed.size(), 2U);
    MW_EXPECT_EQ(readiness.value().explicitly_excluded.size(), 1U);
    MW_EXPECT_EQ(readiness.value().required_unconfirmed.size(), 1U);
    MW_EXPECT_EQ(readiness.value().open_clarifications.size(), 1U);

    MW_EXPECT_TRUE(svc.approve_model(fx.org_id, fx.leader_id).has_value());
    const auto model = svc.get_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(model.has_value());
    MW_EXPECT_EQ(model.value().approval_status, ApprovalStatus::Approved);
}

MW_TEST(demonstration_private_hospital_with_billing_and_insurance) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-priv-hosp", "Harborview Private Medical Center");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-priv-hosp"},
        make_profile(
            fx.org_id,
            "Harborview Private Medical Center",
            "Deliver specialist inpatient and outpatient healthcare",
            "Fee-for-service billing with insurer claims and human-approved treasury"
        )
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-rev", UnitKind::Department, "Revenue Cycle")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-billing", "patient.billing", "Patient Billing", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-ins", "finance.insurance_claims", "Insurance Claims", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-pay", "finance.payments", "Patient Payments", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-bank", "finance.live_bank_settlement", "Live Bank Settlement",
                 CapabilityStatus::SupportedNotImplemented, InformationOrigin::OrganisationDeclared, false)
    ).has_value());

    FinancialOperatingModel fm;
    fm.id = FinancialModelId{"fm-priv-hosp"};
    fm.organisation_id = fx.org_id;
    fm.mode = FinancialMode::FeeForService;
    fm.currency_code = "USD";
    fm.billing_required = true;
    fm.payment_processing_required = true;
    fm.insurance_claims_required = true;
    fm.departmental_budgets_required = true;
    fm.payroll_required = true;
    fm.human_approval_required_for_payments = true;
    fm.funding_sources = {"Patient Fees", "Private Insurance"};
    MW_EXPECT_TRUE(svc.set_financial_model(fx.org_id, fx.leader_id, fm).has_value());

    const auto report = svc.validate_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(report.has_value());
    MW_EXPECT_TRUE(report.value().valid);
    MW_EXPECT_EQ(report.value().unimplemented_required_count, 1U);

    // Explicitly verify that the exact same capability key behaves differently per organisation.
    const auto readiness = svc.readiness_summary(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(readiness.has_value());
    MW_EXPECT_EQ(readiness.value().required_confirmed.size(), 3U);
    MW_EXPECT_EQ(readiness.value().supported_not_implemented.size(), 1U);
    MW_EXPECT_EQ(readiness.value().explicitly_excluded.size(), 0U);
}

MW_TEST(demonstration_university_with_faculties_campuses_and_data_ownership) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-univ", "Meridian Open University");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-univ"},
        make_profile(
            fx.org_id,
            "Meridian Open University",
            "Higher education and academic research across two campuses",
            "Faculties, registrar services, and strict student record ownership"
        )
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-north", UnitKind::Campus, "North Campus")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-south", UnitKind::Campus, "South Campus")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id,
        make_unit(fx.org_id, "u-fac-sci", UnitKind::Faculty, "Faculty of Science", UnitId{"u-north"}, UnitId{"u-north"})
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id,
        make_unit(fx.org_id, "u-cs", UnitKind::Department, "Computer Science", UnitId{"u-fac-sci"}, UnitId{"u-north"})
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id,
        make_unit(fx.org_id, "u-reg", UnitKind::Department, "Registrar Office", std::nullopt, UnitId{"u-south"})
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_position(
        fx.org_id, fx.leader_id,
        make_position(fx.org_id, "pos-chair", "u-cs", "Department Chair", {"Curriculum approval", "Faculty oversight"})
    ).has_value());

    EmployeeAssignment asn;
    asn.account_id = fx.leader_id;
    asn.organisation_id = fx.org_id;
    asn.position_id = PositionId{"pos-chair"};
    asn.unit_id = UnitId{"u-cs"};
    asn.primary = true;
    asn.active = true;
    MW_EXPECT_TRUE(svc.assign_employee_position(fx.org_id, fx.leader_id, asn).has_value());

    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-lms", "academic.course_mgmt", "Course & Grading Management", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_activity(
        fx.org_id, fx.leader_id,
        make_activity(fx.org_id, "act-enroll", "u-reg", "Student Enrollment", {CapabilityId{"cap-lms"}})
    ).has_value());

    DataAssetOwnership student_records;
    student_records.id = DatasetId{"ds-students"};
    student_records.organisation_id = fx.org_id;
    student_records.name = "Official Student Academic Records";
    student_records.classification = "confidential-pii";
    student_records.owner_unit_id = UnitId{"u-reg"};
    student_records.steward_account_id = fx.leader_id;
    student_records.consumer_unit_ids = {UnitId{"u-cs"}, UnitId{"u-fac-sci"}};
    student_records.contains_sensitive_data = true;
    student_records.retention_policy = "permanent-transcript";
    MW_EXPECT_TRUE(svc.upsert_data_asset(fx.org_id, fx.leader_id, student_records).has_value());

    const auto report = svc.validate_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(report.has_value());
    MW_EXPECT_TRUE(report.value().valid);
    MW_EXPECT_EQ(report.value().error_count, 0U);
    MW_EXPECT_TRUE(svc.approve_model(fx.org_id, fx.leader_id).has_value());
}

MW_TEST(demonstration_research_lab_with_instruments_and_policies) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-lab", "Helios Photonics Research Lab");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-lab"},
        make_profile(
            fx.org_id,
            "Helios Photonics Research Lab",
            "Experimental laser physics and optical instrumentation research",
            "Equipment-centric lab governance with safety calibration constraints"
        )
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-lab-a", UnitKind::Laboratory, "Cryo-Optics Lab")
    ).has_value());

    ResourceAsset spectrometer;
    spectrometer.id = ResourceId{"res-spec-01"};
    spectrometer.organisation_id = fx.org_id;
    spectrometer.name = "Fourier-Transform IR Spectrometer";
    spectrometer.category = "scientific_instrument";
    spectrometer.custodian_unit_id = UnitId{"u-lab-a"};
    spectrometer.custodian_account_id = fx.leader_id;
    spectrometer.quantity = 2;
    spectrometer.status = "calibrated";
    spectrometer.attributes["wavelength_nm"] = std::int64_t{1550};
    spectrometer.attributes["requires_shielding"] = true;
    MW_EXPECT_TRUE(svc.upsert_resource(fx.org_id, fx.leader_id, spectrometer).has_value());

    PolicyRule safety;
    safety.id = PolicyId{"pol-laser-safety"};
    safety.organisation_id = fx.org_id;
    safety.name = "Quarterly Optical Calibration & Safety Check";
    safety.enforcement = PolicyEnforcement::Mandatory;
    safety.scope_summary = "All Class 4 laser stations";
    safety.constraint_expression = "calibration_age_days <= 90";
    safety.approval_status = ApprovalStatus::Approved;
    MW_EXPECT_TRUE(svc.upsert_policy(fx.org_id, fx.leader_id, safety).has_value());

    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-ext-portal", "research.external_portal", "External Partner Data Portal",
                 CapabilityStatus::Undetermined, InformationOrigin::Unconfirmed, false)
    ).has_value());

    const auto report = svc.validate_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(report.has_value());
    MW_EXPECT_TRUE(report.value().valid);
    MW_EXPECT_EQ(report.value().undetermined_capability_count, 1U);
    MW_EXPECT_TRUE(svc.approve_model(fx.org_id, fx.leader_id).has_value());
}

MW_TEST(demonstration_manufacturing_company_with_supply_chain_and_custom_attrs) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-mfg", "Nordic Precision Manufacturing");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-mfg"},
        make_profile(
            fx.org_id,
            "Nordic Precision Manufacturing",
            "Precision CNC component fabrication and global distribution",
            "Multi-site HQ, plant, and warehouse topology with custom ISO metadata"
        )
    ).has_value());

    MW_EXPECT_TRUE(svc.set_organisation_attribute(
        fx.org_id, fx.leader_id, "iso_certification", std::string{"ISO-9001"}
    ).has_value());
    MW_EXPECT_TRUE(svc.set_organisation_attribute(
        fx.org_id, fx.leader_id, "shift_count", std::int64_t{3}
    ).has_value());
    MW_EXPECT_TRUE(svc.set_organisation_attribute(
        fx.org_id, fx.leader_id, "target_yield", 0.992
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-hq", UnitKind::Branch, "Headquarters")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id, make_unit(fx.org_id, "u-plant", UnitKind::Facility, "Plant Alpha")
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_unit(
        fx.org_id, fx.leader_id,
        make_unit(fx.org_id, "u-wh", UnitKind::Custom, "Automated Cold Warehouse",
                  std::nullopt, std::nullopt, "DistributionHub")
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-mrp", "mfg.production_planning", "Production Planning", CapabilityStatus::RequiredConfirmed)
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_capability(
        fx.org_id, fx.leader_id,
        make_cap(fx.org_id, "cap-qa", "mfg.quality_inspection", "Optical QA Inspection", CapabilityStatus::Optional)
    ).has_value());

    MW_EXPECT_TRUE(svc.upsert_activity(
        fx.org_id, fx.leader_id,
        make_activity(fx.org_id, "act-cnc", "u-plant", "CNC Milling", {CapabilityId{"cap-mrp"}})
    ).has_value());
    MW_EXPECT_TRUE(svc.upsert_activity(
        fx.org_id, fx.leader_id,
        make_activity(fx.org_id, "act-ship", "u-wh", "Outbound Dispatch", {})
    ).has_value());

    EntityRelationship supply_rel;
    supply_rel.id = RelationshipId{"rel-supply"};
    supply_rel.organisation_id = fx.org_id;
    supply_rel.source = EntityRef{EntityKind::Activity, "act-ship"};
    supply_rel.target = EntityRef{EntityKind::Activity, "act-cnc"};
    supply_rel.kind = RelationshipKind::DependsOn;
    supply_rel.description = "Dispatch depends on completed milling batches";
    MW_EXPECT_TRUE(svc.upsert_relationship(fx.org_id, fx.leader_id, supply_rel).has_value());

    EntityRelationship custom_rel;
    custom_rel.id = RelationshipId{"rel-audit-link"};
    custom_rel.organisation_id = fx.org_id;
    custom_rel.source = EntityRef{EntityKind::Unit, "u-plant"};
    custom_rel.target = EntityRef{EntityKind::Unit, "u-hq"};
    custom_rel.kind = RelationshipKind::Custom;
    custom_rel.custom_label = "quality_escalates_to";
    MW_EXPECT_TRUE(svc.upsert_relationship(fx.org_id, fx.leader_id, custom_rel).has_value());

    const auto report = svc.validate_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(report.has_value());
    MW_EXPECT_TRUE(report.value().valid);
    MW_EXPECT_EQ(report.value().error_count, 0U);

    const auto json = svc.export_json(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(json.has_value());
    MW_EXPECT_TRUE(json.value().find("ISO-9001") != std::string::npos);
    MW_EXPECT_TRUE(json.value().find("mfg.production_planning") != std::string::npos);
}

MW_TEST(validation_rejects_cycles_dangling_refs_and_governance_violations) {
    OrganisationalModel m;
    m.model_id = ModelId{"mdl-bad"};
    m.organisation_id = OrganisationId{"org-bad"};
    m.profile = make_profile(m.organisation_id, "", "Test", "Test");

    // Unit hierarchy cycle: u1 -> u2 -> u1
    OrganisationalUnit u1 = make_unit(m.organisation_id, "u1", UnitKind::Department, "U1", UnitId{"u2"});
    OrganisationalUnit u2 = make_unit(m.organisation_id, "u2", UnitKind::Department, "U2", UnitId{"u1"});
    // Custom unit missing custom_kind
    OrganisationalUnit u3 = make_unit(m.organisation_id, "u3", UnitKind::Custom, "U3");
    m.units.emplace("u1", u1);
    m.units.emplace("u2", u2);
    m.units.emplace("u3", u3);

    // Capability cycle + RequiredConfirmed depending on ExplicitlyExcluded + AI RequiredConfirmed
    CapabilityEntry c1 = make_cap(m.organisation_id, "c1", "cap.a", "A", CapabilityStatus::RequiredConfirmed);
    c1.depends_on = {CapabilityId{"c2"}, CapabilityId{"c_excl"}};
    CapabilityEntry c2 = make_cap(m.organisation_id, "c2", "cap.b", "B", CapabilityStatus::RequiredConfirmed);
    c2.depends_on = {CapabilityId{"c1"}};
    CapabilityEntry c_excl = make_cap(m.organisation_id, "c_excl", "patient.billing", "Billing", CapabilityStatus::ExplicitlyExcluded);
    CapabilityEntry c_ai = make_cap(m.organisation_id, "c_ai", "cap.ai", "AI Cap",
                                    CapabilityStatus::RequiredConfirmed, InformationOrigin::AiSuggested);
    m.capabilities.emplace("c1", c1);
    m.capabilities.emplace("c2", c2);
    m.capabilities.emplace("c_excl", c_excl);
    m.capabilities.emplace("c_ai", c_ai);

    // Negative resource quantity
    ResourceAsset bad_res;
    bad_res.id = ResourceId{"r1"};
    bad_res.organisation_id = m.organisation_id;
    bad_res.name = "Sensor";
    bad_res.quantity = -5;
    m.resources.emplace("r1", bad_res);

    // Financial conflict & disabled human payment approval
    FinancialOperatingModel fm;
    fm.id = FinancialModelId{"fm-bad"};
    fm.organisation_id = m.organisation_id;
    fm.billing_required = true;
    fm.human_approval_required_for_payments = false;
    m.financial_model = fm;

    // Authority binding allowing non-human holder on human-authority permission
    AuthorityBinding ab;
    ab.id = AuthorityBindingId{"ab-bad"};
    ab.organisation_id = m.organisation_id;
    ab.role_id = RoleId{"role.org_owner"};
    ab.governed_permissions = {Permission::FinancialApprove};
    ab.requires_human_holder = false;
    m.authority_bindings.emplace("ab-bad", ab);

    // Dangling relationship
    EntityRelationship rel;
    rel.id = RelationshipId{"rel-bad"};
    rel.organisation_id = m.organisation_id;
    rel.source = EntityRef{EntityKind::Unit, "missing-src"};
    rel.target = EntityRef{EntityKind::Unit, "missing-dst"};
    m.relationships.emplace("rel-bad", rel);

    const auto report = validate_organisational_model(m);
    MW_EXPECT_TRUE(!report.valid);
    MW_EXPECT_TRUE(has_issue_code(report, "PROFILE_EMPTY_NAME"));
    MW_EXPECT_TRUE(has_issue_code(report, "UNIT_HIERARCHY_CYCLE"));
    MW_EXPECT_TRUE(has_issue_code(report, "UNIT_MISSING_CUSTOM_KIND"));
    MW_EXPECT_TRUE(has_issue_code(report, "CAPABILITY_DEP_CYCLE"));
    MW_EXPECT_TRUE(has_issue_code(report, "CAPABILITY_EXCLUDED_DEP"));
    MW_EXPECT_TRUE(has_issue_code(report, "CAPABILITY_UNAPPROVED_AI_CONFIRMATION"));
    MW_EXPECT_TRUE(has_issue_code(report, "RESOURCE_NEGATIVE_QTY"));
    MW_EXPECT_TRUE(has_issue_code(report, "FINANCE_HUMAN_APPROVAL_REQUIRED"));
    MW_EXPECT_TRUE(has_issue_code(report, "FINANCE_BILLING_CONFLICT"));
    MW_EXPECT_TRUE(has_issue_code(report, "AUTHORITY_NON_HUMAN_FORBIDDEN"));
    MW_EXPECT_TRUE(has_issue_code(report, "REL_DANGLING_SOURCE"));
    MW_EXPECT_TRUE(has_issue_code(report, "REL_DANGLING_TARGET"));
}

MW_TEST(ai_proposal_downgrades_and_blocks_ai_confirmation_or_approval) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-ai-guard", "AI Guarded Org");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-ai"},
        make_profile(fx.org_id, "AI Guarded Org", "Verify AI boundaries", "Strict human confirmation")
    ).has_value());

    // Create a role for AI that only grants RecordsRead + RecordsWrite (no human authority perms)
    MW_EXPECT_TRUE(core.define_role(
        fx.org_id, fx.leader_id, RoleId{"role.ai_assistant"}, "AI Model Suggester",
        {Permission::RecordsRead, Permission::RecordsWrite}
    ).has_value());
    MW_EXPECT_TRUE(core.provision_employee(
        fx.org_id, fx.leader_id, AccountId{"ai-engine-1"}, "Understanding Engine",
        "ai@org-ai-guard.example", RoleId{"role.ai_assistant"}, ActorKind::AiEngine
    ).has_value());
    MW_EXPECT_TRUE(core.verify_employee_identity(
        fx.org_id, fx.leader_id, AccountId{"ai-engine-1"}, IdentityVerificationStatus::VerifiedWithConsent
    ).has_value());
    MW_EXPECT_TRUE(core.activate_employee_account(
        fx.org_id, fx.leader_id, AccountId{"ai-engine-1"}
    ).has_value());

    // AI attempts to submit a proposal claiming RequiredConfirmed
    ModelProposal proposal;
    proposal.organisation_id = fx.org_id;
    proposal.proposing_actor_id = AccountId{"ai-engine-1"};
    proposal.suggested_capabilities.push_back(
        make_cap(fx.org_id, "cap-ai-prop", "ops.forecasting", "Demand Forecasting",
                 CapabilityStatus::RequiredConfirmed, InformationOrigin::HumanConfirmed)
    );
    RequirementEntry req;
    req.id = RequirementId{"req-ai-1"};
    req.organisation_id = fx.org_id;
    req.title = "Automated weekly forecast";
    req.confirmation_status = CapabilityStatus::RequiredConfirmed;
    req.origin = InformationOrigin::HumanConfirmed;
    proposal.suggested_requirements.push_back(req);
    proposal.rationale = "Inferred from organisation description";

    MW_EXPECT_TRUE(svc.apply_proposal(proposal).has_value());

    // Must be downgraded to RequiredUnconfirmed and stamped AiSuggested
    const auto after_prop = svc.get_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(after_prop.has_value());
    MW_EXPECT_EQ(after_prop.value().approval_status, ApprovalStatus::PendingHumanReview);
    const auto& cap = after_prop.value().capabilities.at("cap-ai-prop");
    MW_EXPECT_EQ(cap.status, CapabilityStatus::RequiredUnconfirmed);
    MW_EXPECT_EQ(cap.origin, InformationOrigin::AiSuggested);
    const auto& saved_req = after_prop.value().requirements.at("req-ai-1");
    MW_EXPECT_EQ(saved_req.confirmation_status, CapabilityStatus::RequiredUnconfirmed);
    MW_EXPECT_EQ(saved_req.origin, InformationOrigin::AiSuggested);

    // AI cannot confirm capability or approve the model
    const auto ai_confirm = svc.confirm_capability_status(
        fx.org_id, AccountId{"ai-engine-1"}, CapabilityId{"cap-ai-prop"},
        CapabilityStatus::RequiredConfirmed, "Trying to self-confirm"
    );
    MW_EXPECT_TRUE(!ai_confirm.has_value());
    const auto ai_approve = svc.approve_model(fx.org_id, AccountId{"ai-engine-1"});
    MW_EXPECT_TRUE(!ai_approve.has_value());

    // Direct upsert of AiSuggested + RequiredConfirmed rejected even by human leader
    const auto bad_req = svc.upsert_requirement(fx.org_id, fx.leader_id, req);
    MW_EXPECT_TRUE(bad_req.has_value()); // req was HumanConfirmed
    RequirementEntry ai_req = req;
    ai_req.id = RequirementId{"req-ai-bad"};
    ai_req.origin = InformationOrigin::AiSuggested;
    ai_req.confirmation_status = CapabilityStatus::RequiredConfirmed;
    const auto reject_ai_req = svc.upsert_requirement(fx.org_id, fx.leader_id, ai_req);
    MW_EXPECT_TRUE(!reject_ai_req.has_value());
    MW_EXPECT_EQ(reject_ai_req.error().code, ErrorCode::HumanAuthorityRequired);

    // Human confirms capability and resolves workflow cleanly
    MW_EXPECT_TRUE(svc.confirm_capability_status(
        fx.org_id, fx.leader_id, CapabilityId{"cap-ai-prop"},
        CapabilityStatus::RequiredConfirmed, "Verified by operations director"
    ).has_value());
    const auto after_confirm = svc.get_model(fx.org_id, fx.leader_id);
    MW_EXPECT_EQ(after_confirm.value().capabilities.at("cap-ai-prop").status, CapabilityStatus::RequiredConfirmed);
    MW_EXPECT_EQ(after_confirm.value().capabilities.at("cap-ai-prop").origin, InformationOrigin::HumanConfirmed);
}

MW_TEST(tenant_isolation_versioning_approval_event_and_persistence_faults) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto org_a = bootstrap_org(core, "org-alpha", "Alpha Org");
    const auto org_b = bootstrap_org(core, "org-beta", "Beta Org");

    MW_EXPECT_TRUE(svc.create_model(
        org_a.org_id, org_a.leader_id, ModelId{"mdl-a"},
        make_profile(org_a.org_id, "Alpha Org", "Alpha ops", "Tenant A")
    ).has_value());
    MW_EXPECT_TRUE(svc.create_model(
        org_b.org_id, org_b.leader_id, ModelId{"mdl-b"},
        make_profile(org_b.org_id, "Beta Org", "Beta ops", "Tenant B")
    ).has_value());

    // Cross-organisation read/write denied
    const auto cross_read = svc.get_model(org_a.org_id, org_b.leader_id);
    MW_EXPECT_TRUE(!cross_read.has_value());
    MW_EXPECT_EQ(cross_read.error().code, ErrorCode::CrossOrganisationDenied);

    // Mismatched entity organisation_id denied
    const auto cross_entity = svc.upsert_unit(
        org_a.org_id, org_a.leader_id, make_unit(org_b.org_id, "u-stolen", UnitKind::Team, "Wrong Tenant")
    );
    MW_EXPECT_TRUE(!cross_entity.has_value());
    MW_EXPECT_EQ(cross_entity.error().code, ErrorCode::CrossOrganisationDenied);

    // Subscribe to org_model.approved event
    int approved_events = 0;
    const auto sub = core.subscribe_service_event(
        ServiceId{"core.identity"}, "org_model.approved",
        [&](const ServiceMessage& msg) -> VoidResult {
            if (msg.organisation_id == org_a.org_id) {
                ++approved_events;
            }
            return VoidResult::ok(Unit{});
        }
    );
    MW_EXPECT_TRUE(sub.has_value());

    MW_EXPECT_TRUE(svc.upsert_unit(
        org_a.org_id, org_a.leader_id, make_unit(org_a.org_id, "u-ops", UnitKind::Department, "Operations")
    ).has_value());
    MW_EXPECT_TRUE(svc.approve_model(org_a.org_id, org_a.leader_id).has_value());
    MW_EXPECT_TRUE(core.flush_service_events().has_value());
    MW_EXPECT_EQ(approved_events, 1);

    // Subsequent structural mutation invalidates approval back to PendingHumanReview
    MW_EXPECT_TRUE(svc.set_organisation_attribute(
        org_a.org_id, org_a.leader_id, "region", std::string{"EU"}
    ).has_value());
    const auto v_list = svc.list_versions(org_a.org_id, org_a.leader_id);
    MW_EXPECT_TRUE(v_list.has_value());
    MW_EXPECT_EQ(v_list.value().size(), 4U);
    const auto v3 = svc.get_version(org_a.org_id, org_a.leader_id, 3U);
    MW_EXPECT_TRUE(v3.has_value());
    MW_EXPECT_EQ(v3.value().approval_status, ApprovalStatus::Approved);
    const auto v4 = svc.get_model(org_a.org_id, org_a.leader_id);
    MW_EXPECT_TRUE(v4.has_value());
    MW_EXPECT_EQ(v4.value().approval_status, ApprovalStatus::PendingHumanReview);

    // Optimistic concurrency conflict at store level
    auto stale = v3.value();
    stale.version = 5U;
    const auto conflict = store.save_model(stale, 3U);
    MW_EXPECT_TRUE(!conflict.has_value());
    MW_EXPECT_EQ(conflict.error().code, ErrorCode::InvalidStateTransition);

    // Persistence failure injection
    store.set_save_hook([](const OrganisationalModel&, ModelVersionNumber) -> VoidResult {
        return VoidResult::err(ErrorCode::ServiceUnavailable, "simulated storage outage");
    });
    const auto failed_write = svc.upsert_unit(
        org_a.org_id, org_a.leader_id, make_unit(org_a.org_id, "u-fail", UnitKind::Team, "Fail Team")
    );
    MW_EXPECT_TRUE(!failed_write.has_value());
    MW_EXPECT_EQ(failed_write.error().code, ErrorCode::ServiceUnavailable);
    store.set_save_hook({});

    // Verify failed write did not mutate stored state
    const auto unchanged = svc.get_model(org_a.org_id, org_a.leader_id);
    MW_EXPECT_TRUE(unchanged.has_value());
    MW_EXPECT_EQ(unchanged.value().version, 4U);
    MW_EXPECT_TRUE(!unchanged.value().units.contains("u-fail"));
    MW_EXPECT_TRUE(core.audit_log().verify_integrity_chain());
}

MW_TEST(concurrent_modifications_preserve_consistency_and_audit_chain) {
    UniversalCore core;
    InMemoryOrganisationalModelStore store;
    OrganisationalModelService svc(core, store);

    const auto fx = bootstrap_org(core, "org-conc", "Concurrent Org");
    MW_EXPECT_TRUE(svc.create_model(
        fx.org_id, fx.leader_id, ModelId{"mdl-conc"},
        make_profile(fx.org_id, "Concurrent Org", "Stress test", "Thread safety")
    ).has_value());

    std::atomic<int> successes{0};
    constexpr int kThreads = 6;
    constexpr int kOpsPerThread = 5;
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t]() {
            for (int i = 0; i < kOpsPerThread; ++i) {
                const std::string uid = "u-t" + std::to_string(t) + "-i" + std::to_string(i);
                if (svc.upsert_unit(
                        fx.org_id, fx.leader_id, make_unit(fx.org_id, uid, UnitKind::Team, uid)
                    ).has_value()) {
                    ++successes;
                }
                (void)svc.get_model(fx.org_id, fx.leader_id);
            }
        });
    }
    for (auto& w : workers) {
        w.join();
    }

    MW_EXPECT_EQ(successes.load(), kThreads * kOpsPerThread);
    const auto final_model = svc.get_model(fx.org_id, fx.leader_id);
    MW_EXPECT_TRUE(final_model.has_value());
    MW_EXPECT_EQ(final_model.value().units.size(), static_cast<std::size_t>(kThreads * kOpsPerThread));
    MW_EXPECT_EQ(final_model.value().version, static_cast<ModelVersionNumber>(1 + kThreads * kOpsPerThread));
    MW_EXPECT_TRUE(core.audit_log().verify_integrity_chain());
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}
