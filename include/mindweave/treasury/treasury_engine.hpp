#pragma once

#include "mindweave/core/result.hpp"
#include "mindweave/core/types.hpp"
#include "mindweave/core/universal_core.hpp"
#include "mindweave/org_model/integration.hpp"
#include "mindweave/sentinel/sentinel_service.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mindweave::treasury {

enum class AccountType {
    Asset,
    Liability,
    Equity,
    Income,
    Expense
};

struct LedgerAccount {
    std::string account_id;
    core::OrganisationId organisation_id;
    std::string name;
    AccountType type{AccountType::Asset};
    std::string currency_code{"USD"};
    std::int64_t balance_minor{0}; // Integer minor units (e.g., cents).
    bool active{true};
};

struct JournalLine {
    std::string account_id;
    std::int64_t debit_minor{0};
    std::int64_t credit_minor{0};
};

enum class PaymentCategory {
    VendorExpense,
    Procurement,
    Payroll,
    GrantDisbursement,
    PatientOrCustomerBilling,
    InternalAllocation
};

enum class PaymentStatus {
    Proposed,
    ApprovedPendingExternalSettlement,
    Rejected,
    Cancelled
};

struct PaymentProposal {
    std::string payment_id;
    core::OrganisationId organisation_id;
    PaymentCategory category{PaymentCategory::VendorExpense};
    std::string source_account_id;
    std::string destination_account_id;
    std::string counterparty;
    std::string description;
    std::string currency_code{"USD"};
    std::int64_t amount_minor{0};
    core::AccountId proposed_by;
    PaymentStatus status{PaymentStatus::Proposed};
    std::optional<core::AccountId> approved_by;
    bool face_verified_attested{false};
    bool step_up_secret_verified{false};
    // Explicit compliance marker: internal records NEVER claim live bank custody/settlement.
    std::string settlement_status{"InternalProposalOnly"};
    core::Timestamp created_at{};
    std::optional<core::Timestamp> decided_at;
};

struct DepartmentBudget {
    std::string budget_id;
    core::OrganisationId organisation_id;
    org_model::UnitId unit_id;
    std::string fiscal_period;
    std::string currency_code{"USD"};
    std::int64_t allocated_minor{0};
    std::int64_t spent_minor{0};
};

struct ImmutableLedgerEntry {
    std::uint64_t sequence{0};
    core::OrganisationId organisation_id;
    std::string reference_id;
    std::string description;
    std::vector<JournalLine> lines;
    core::AccountId authorized_by;
    core::Timestamp recorded_at{};
    std::string previous_sha256;
    std::string entry_sha256;
};

struct AuthorityTransferRecord {
    std::string transfer_id;
    core::OrganisationId organisation_id;
    core::AccountId outgoing_account_id;
    core::AccountId incoming_account_id;
    core::AccountId authorized_by;
    std::string reason;
    bool outgoing_revoked{false};
    core::Timestamp transferred_at{};
};

struct StepUpCredential {
    std::string encoded_verifier;
    bool require_face_attestation{false};
};

struct StepUpProof {
    std::string secret_pin_or_password;
    bool face_verified_attested{false};
};

struct TrialBalanceRow {
    std::string account_id;
    std::string name;
    AccountType type{AccountType::Asset};
    std::int64_t balance_minor{0};
};

struct FinancialStatement {
    core::OrganisationId organisation_id;
    std::int64_t total_assets_minor{0};
    std::int64_t total_liabilities_minor{0};
    std::int64_t total_equity_minor{0};
    std::int64_t total_income_minor{0};
    std::int64_t total_expense_minor{0};
    std::int64_t net_position_minor{0};
    bool balanced{false};
    std::vector<TrialBalanceRow> rows;
    std::string compliance_note{
        "Internal accounting summary only; external bank statements must be reconciled against a licensed financial institution"
    };
};

struct ReconciliationResult {
    bool reconciled{false};
    std::int64_t ledger_delta_minor{0};
    std::int64_t expected_external_balance_minor{0};
    std::int64_t internal_balance_minor{0};
};

struct TreasurySummary {
    core::OrganisationId organisation_id;
    std::size_t account_count{0};
    std::size_t pending_payments{0};
    std::size_t approved_payments{0};
    std::int64_t total_allocated_budget_minor{0};
    std::int64_t total_spent_budget_minor{0};
    std::uint64_t ledger_entries{0};
    bool ledger_chain_valid{false};
    std::string custody_disclaimer{
        "Internal ledger records require an appropriately licensed external financial institution for real fund custody and settlement"
    };
};

// MINDWEAVE Treasury & Financial Authorisation Engine (Phases 18 & 19).
// Uses integer minor units, balanced double-entry journals, SHA-256 hash-chained immutable
// history, Sentinel lockdown gating, step-up human verification, dual control, and authority transfer.
class TreasuryEngine final : public org_model::ITreasuryModelConsumer {
public:
    TreasuryEngine(core::UniversalCore& core, sentinel::SentinelService& sentinel);

    TreasuryEngine(const TreasuryEngine&) = delete;
    TreasuryEngine& operator=(const TreasuryEngine&) = delete;

    // ITreasuryModelConsumer
    core::VoidResult configure_financial_model(
        const core::OrganisationId& organisation_id,
        const org_model::FinancialOperatingModel& financial_model
    ) override;

    core::VoidResult register_step_up_credential(
        const core::OrganisationId& organisation_id,
        const core::AccountId& account_id,
        std::string_view secret,
        std::string_view salt,
        bool require_face_attestation = true
    );

    core::VoidResult set_designated_financial_authority(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const core::AccountId& authority_account_id
    );

    core::VoidResult set_dual_control_required(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        bool required
    );

    core::VoidResult create_account(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        LedgerAccount account
    );

    core::VoidResult allocate_budget(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        DepartmentBudget budget
    );

    // Propose a payment (FinancialPropose permission; AI/automated actors may PROPOSE only).
    core::VoidResult propose_payment(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        PaymentProposal proposal
    );

    // Consequential human-only approval & double-entry ledger posting.
    // Requires: FinancialApprove, Human actor, designated authority (if configured),
    // not under Sentinel lockdown, step-up proof, and dual control (if enabled).
    core::Result<PaymentProposal> approve_payment(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& payment_id,
        const StepUpProof& proof
    );

    core::VoidResult reject_payment(
        const core::OrganisationId& organisation_id,
        const core::AccountId& actor_account_id,
        const std::string& payment_id,
        std::string reason
    );

    // Financial authority transfer (Phase 19): replaces outgoing authority with incoming
    // verified human and immediately revokes outgoing authority designation.
    core::Result<AuthorityTransferRecord> transfer_financial_authority(
        const core::OrganisationId& organisation_id,
        const core::AccountId& authorizing_actor_id,
        std::string transfer_id,
        const core::AccountId& outgoing_account_id,
        const core::AccountId& incoming_account_id,
        std::string reason,
        const StepUpProof& proof
    );

    [[nodiscard]] bool verify_ledger_integrity(const core::OrganisationId& organisation_id) const;
    [[nodiscard]] TreasurySummary summary(const core::OrganisationId& organisation_id) const;
    [[nodiscard]] FinancialStatement generate_financial_statement(
        const core::OrganisationId& organisation_id
    ) const;
    [[nodiscard]] ReconciliationResult reconcile_account(
        const core::OrganisationId& organisation_id,
        const std::string& account_id,
        std::int64_t external_statement_balance_minor
    ) const;
    [[nodiscard]] std::vector<AuthorityTransferRecord> transfer_history(
        const core::OrganisationId& organisation_id
    ) const;
    [[nodiscard]] core::Result<LedgerAccount> get_account(
        const core::OrganisationId& organisation_id,
        const std::string& account_id
    ) const;

private:
    core::VoidResult verify_step_up_locked(
        const core::OrganisationId& org_id,
        const core::AccountId& actor_id,
        const StepUpProof& proof
    ) const;

    core::UniversalCore& core_;
    sentinel::SentinelService& sentinel_;
    mutable std::mutex mutex_;
    std::map<std::string, org_model::FinancialOperatingModel> financial_models_;
    std::map<std::string, std::map<std::string, StepUpCredential>> credentials_;
    std::map<std::string, std::vector<core::AccountId>> designated_authorities_;
    std::map<std::string, bool> dual_control_;
    std::map<std::string, std::map<std::string, LedgerAccount>> accounts_;
    std::map<std::string, std::map<std::string, DepartmentBudget>> budgets_;
    std::map<std::string, std::map<std::string, PaymentProposal>> proposals_;
    std::map<std::string, std::vector<ImmutableLedgerEntry>> ledger_;
    std::map<std::string, std::vector<AuthorityTransferRecord>> transfers_;
};

} // namespace mindweave::treasury
