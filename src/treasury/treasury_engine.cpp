#include "mindweave/treasury/treasury_engine.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <algorithm>
#include <sstream>
#include <utility>

namespace mindweave::treasury {

namespace {

[[nodiscard]] std::string compute_entry_hash(const ImmutableLedgerEntry& e) {
    std::ostringstream oss;
    oss << e.sequence << "|" << e.organisation_id.value << "|" << e.reference_id
        << "|" << e.authorized_by.value << "|" << e.previous_sha256 << "|";
    for (const auto& l : e.lines) {
        oss << l.account_id << ":" << l.debit_minor << ":" << l.credit_minor << ";";
    }
    return sentinel::sha256_hex(oss.str());
}

} // namespace

TreasuryEngine::TreasuryEngine(core::UniversalCore& core, sentinel::SentinelService& sentinel)
    : core_(core)
    , sentinel_(sentinel) {}

core::VoidResult TreasuryEngine::configure_financial_model(
    const core::OrganisationId& organisation_id,
    const org_model::FinancialOperatingModel& financial_model
) {
    if (financial_model.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Financial model tenant mismatch"
        );
    }
    if (!financial_model.human_approval_required_for_payments) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Treasury requires human_approval_required_for_payments=true"
        );
    }
    std::lock_guard lock(mutex_);
    financial_models_.insert_or_assign(organisation_id.value, financial_model);
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::register_step_up_credential(
    const core::OrganisationId& organisation_id,
    const core::AccountId& account_id,
    std::string_view secret,
    std::string_view salt,
    bool require_face_attestation
) {
    if (secret.empty() || salt.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Step-up secret and salt must be non-empty"
        );
    }
    const auto acct = core_.identities().find_account(organisation_id, account_id);
    if (!acct.has_value() || acct->actor_kind != core::ActorKind::Human) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Step-up financial credentials can only be registered for human accounts"
        );
    }
    std::lock_guard lock(mutex_);
    credentials_[organisation_id.value][account_id.value] = StepUpCredential{
        .encoded_verifier = sentinel::derive_secret_verifier(secret, salt),
        .require_face_attestation = require_face_attestation,
    };
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::set_designated_financial_authority(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const core::AccountId& authority_account_id
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::AuthorityGrant, authority_account_id.value
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "AuthorityGrant required to designate financial authority"
        );
    }
    const auto acct = core_.identities().find_account(organisation_id, authority_account_id);
    if (!acct.has_value() || acct->actor_kind != core::ActorKind::Human || !acct->is_verified()) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Designated financial authority must be a verified human account"
        );
    }
    std::lock_guard lock(mutex_);
    auto& list = designated_authorities_[organisation_id.value];
    if (std::find(list.begin(), list.end(), authority_account_id) == list.end()) {
        list.push_back(authority_account_id);
    }
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::set_dual_control_required(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    bool required
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, "dual_control"
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "OrganisationConfigure required"
        );
    }
    std::lock_guard lock(mutex_);
    dual_control_[organisation_id.value] = required;
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::create_account(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    LedgerAccount account
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::OrganisationConfigure, account.account_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "OrganisationConfigure required"
        );
    }
    if (account.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Ledger account tenant mismatch"
        );
    }
    if (!core::is_valid_key_part(account.account_id) || account.name.empty()) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Ledger account ID and name required"
        );
    }
    std::lock_guard lock(mutex_);
    auto& org_accts = accounts_[organisation_id.value];
    if (org_accts.contains(account.account_id)) {
        return core::VoidResult::err(
            core::ErrorCode::AlreadyExists, "Ledger account already exists"
        );
    }
    org_accts.emplace(account.account_id, std::move(account));
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::allocate_budget(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    DepartmentBudget budget
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::FinancialApprove, budget.budget_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "FinancialApprove required to allocate budgets"
        );
    }
    if (budget.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Budget tenant mismatch"
        );
    }
    if (budget.allocated_minor < 0) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Budget allocation cannot be negative"
        );
    }
    std::lock_guard lock(mutex_);
    budgets_[organisation_id.value].insert_or_assign(budget.budget_id, std::move(budget));
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::propose_payment(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    PaymentProposal proposal
) {
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::FinancialPropose, proposal.payment_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision),
            "FinancialPropose required to submit payment proposal"
        );
    }
    if (proposal.organisation_id != organisation_id) {
        return core::VoidResult::err(
            core::ErrorCode::CrossOrganisationDenied, "Payment proposal tenant mismatch"
        );
    }
    if (!core::is_valid_key_part(proposal.payment_id) || proposal.amount_minor <= 0) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Payment ID required and amount_minor must be positive"
        );
    }

    std::lock_guard lock(mutex_);
    // Enforce organisation's actual FinancialOperatingModel (e.g., no patient billing on free hospital).
    if (proposal.category == PaymentCategory::PatientOrCustomerBilling) {
        const auto fm_it = financial_models_.find(organisation_id.value);
        if (fm_it != financial_models_.end() && !fm_it->second.billing_required) {
            return core::VoidResult::err(
                core::ErrorCode::PermissionDenied,
                "Billing/charging payment rejected: organisation financial model sets billing_required=false"
            );
        }
    }

    const auto org_accts = accounts_.find(organisation_id.value);
    if (org_accts == accounts_.end() ||
        !org_accts->second.contains(proposal.source_account_id) ||
        !org_accts->second.contains(proposal.destination_account_id)) {
        return core::VoidResult::err(
            core::ErrorCode::NotFound, "Source or destination ledger account not found"
        );
    }

    auto& org_props = proposals_[organisation_id.value];
    if (org_props.contains(proposal.payment_id)) {
        return core::VoidResult::err(core::ErrorCode::AlreadyExists, "Payment ID already exists");
    }
    proposal.proposed_by = actor_account_id;
    proposal.status = PaymentStatus::Proposed;
    proposal.approved_by = std::nullopt;
    proposal.settlement_status = "InternalProposalOnly";
    proposal.created_at = core::now_utc();
    org_props.emplace(proposal.payment_id, std::move(proposal));
    return core::VoidResult::ok(core::Unit{});
}

core::VoidResult TreasuryEngine::verify_step_up_locked(
    const core::OrganisationId& org_id,
    const core::AccountId& actor_id,
    const StepUpProof& proof
) const {
    const auto org_it = credentials_.find(org_id.value);
    if (org_it == credentials_.end()) {
        return core::VoidResult::err(
            core::ErrorCode::UnverifiedAccount, "No step-up financial credential registered"
        );
    }
    const auto cred_it = org_it->second.find(actor_id.value);
    if (cred_it == org_it->second.end()) {
        return core::VoidResult::err(
            core::ErrorCode::UnverifiedAccount, "No step-up financial credential for actor"
        );
    }
    if (!sentinel::verify_secret_verifier(proof.secret_pin_or_password, cred_it->second.encoded_verifier)) {
        return core::VoidResult::err(
            core::ErrorCode::PermissionDenied, "Step-up password/PIN verification failed"
        );
    }
    if (cred_it->second.require_face_attestation && !proof.face_verified_attested) {
        return core::VoidResult::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Face verification attestation is required alongside password/PIN"
        );
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<PaymentProposal> TreasuryEngine::approve_payment(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& payment_id,
    const StepUpProof& proof
) {
    if (sentinel_.is_locked_down(organisation_id)) {
        return core::Result<PaymentProposal>::err(
            core::ErrorCode::PermissionDenied,
            "Payment approval blocked: organisation is under Sentinel emergency lockdown"
        );
    }
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::FinancialApprove, payment_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<PaymentProposal>::err(
            core::access_decision_to_error_code(decision),
            "FinancialApprove denied for payment approval"
        );
    }
    const auto acct = core_.identities().find_account(organisation_id, actor_account_id);
    if (!acct.has_value() || acct->actor_kind != core::ActorKind::Human || !acct->is_verified()) {
        return core::Result<PaymentProposal>::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Only verified human actors may approve consequential payments"
        );
    }

    std::lock_guard lock(mutex_);
    if (const auto auth_it = designated_authorities_.find(organisation_id.value);
        auth_it != designated_authorities_.end() && !auth_it->second.empty()) {
        const auto& list = auth_it->second;
        if (std::find(list.begin(), list.end(), actor_account_id) == list.end()) {
            return core::Result<PaymentProposal>::err(
                core::ErrorCode::HumanAuthorityRequired,
                "Actor is not a currently designated financial authority"
            );
        }
    }

    if (auto su = verify_step_up_locked(organisation_id, actor_account_id, proof); !su) {
        return core::Result<PaymentProposal>::err(su.error());
    }

    auto org_p = proposals_.find(organisation_id.value);
    if (org_p == proposals_.end() || !org_p->second.contains(payment_id)) {
        return core::Result<PaymentProposal>::err(core::ErrorCode::NotFound, "Payment proposal not found");
    }
    auto& p = org_p->second.at(payment_id);
    if (p.status != PaymentStatus::Proposed) {
        return core::Result<PaymentProposal>::err(
            core::ErrorCode::InvalidStateTransition, "Payment is no longer in Proposed state"
        );
    }
    const auto dc_it = dual_control_.find(organisation_id.value);
    if (dc_it != dual_control_.end() && dc_it->second && p.proposed_by == actor_account_id) {
        return core::Result<PaymentProposal>::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Dual control requires a different human approver than the proposer"
        );
    }

    // Balanced double-entry journal posting (integer minor units)
    auto& org_accts = accounts_.at(organisation_id.value);
    auto& src = org_accts.at(p.source_account_id);
    auto& dst = org_accts.at(p.destination_account_id);
    src.balance_minor -= p.amount_minor;
    dst.balance_minor += p.amount_minor;

    ImmutableLedgerEntry entry;
    auto& org_ledger = ledger_[organisation_id.value];
    entry.sequence = static_cast<std::uint64_t>(org_ledger.size() + 1U);
    entry.organisation_id = organisation_id;
    entry.reference_id = p.payment_id;
    entry.description = p.description;
    entry.lines.push_back(JournalLine{p.source_account_id, 0, p.amount_minor});
    entry.lines.push_back(JournalLine{p.destination_account_id, p.amount_minor, 0});
    entry.authorized_by = actor_account_id;
    entry.recorded_at = core::now_utc();
    entry.previous_sha256 = org_ledger.empty() ? std::string(64, '0') : org_ledger.back().entry_sha256;
    entry.entry_sha256 = compute_entry_hash(entry);
    org_ledger.push_back(std::move(entry));

    p.status = PaymentStatus::ApprovedPendingExternalSettlement;
    p.approved_by = actor_account_id;
    p.step_up_secret_verified = true;
    p.face_verified_attested = proof.face_verified_attested;
    p.settlement_status = "ExternalSettlementRequired";
    p.decided_at = core::now_utc();
    return core::Result<PaymentProposal>::ok(p);
}

core::VoidResult TreasuryEngine::reject_payment(
    const core::OrganisationId& organisation_id,
    const core::AccountId& actor_account_id,
    const std::string& payment_id,
    std::string reason
) {
    (void)reason;
    const auto decision = core_.authorize(
        organisation_id, actor_account_id, core::Permission::FinancialApprove, payment_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::VoidResult::err(
            core::access_decision_to_error_code(decision), "FinancialApprove required"
        );
    }
    std::lock_guard lock(mutex_);
    auto org_p = proposals_.find(organisation_id.value);
    if (org_p == proposals_.end() || !org_p->second.contains(payment_id)) {
        return core::VoidResult::err(core::ErrorCode::NotFound, "Payment proposal not found");
    }
    org_p->second.at(payment_id).status = PaymentStatus::Rejected;
    org_p->second.at(payment_id).decided_at = core::now_utc();
    return core::VoidResult::ok(core::Unit{});
}

core::Result<AuthorityTransferRecord> TreasuryEngine::transfer_financial_authority(
    const core::OrganisationId& organisation_id,
    const core::AccountId& authorizing_actor_id,
    std::string transfer_id,
    const core::AccountId& outgoing_account_id,
    const core::AccountId& incoming_account_id,
    std::string reason,
    const StepUpProof& proof
) {
    if (sentinel_.is_locked_down(organisation_id)) {
        return core::Result<AuthorityTransferRecord>::err(
            core::ErrorCode::PermissionDenied,
            "Authority transfer blocked during Sentinel emergency lockdown"
        );
    }
    const auto decision = core_.authorize(
        organisation_id, authorizing_actor_id, core::Permission::AuthorityGrant, transfer_id
    );
    if (decision != core::AccessDecision::Allowed) {
        return core::Result<AuthorityTransferRecord>::err(
            core::access_decision_to_error_code(decision),
            "AuthorityGrant required for financial authority transfer"
        );
    }
    const auto incoming = core_.identities().find_account(organisation_id, incoming_account_id);
    if (!incoming.has_value() || incoming->actor_kind != core::ActorKind::Human ||
        !incoming->is_verified() || !incoming->is_active()) {
        return core::Result<AuthorityTransferRecord>::err(
            core::ErrorCode::HumanAuthorityRequired,
            "Incoming financial authority must be an active, verified human account"
        );
    }

    std::lock_guard lock(mutex_);
    if (auto su = verify_step_up_locked(organisation_id, authorizing_actor_id, proof); !su) {
        return core::Result<AuthorityTransferRecord>::err(su.error());
    }

    auto& list = designated_authorities_[organisation_id.value];
    const auto erased = std::erase(list, outgoing_account_id);
    if (std::find(list.begin(), list.end(), incoming_account_id) == list.end()) {
        list.push_back(incoming_account_id);
    }

    AuthorityTransferRecord rec;
    rec.transfer_id = std::move(transfer_id);
    rec.organisation_id = organisation_id;
    rec.outgoing_account_id = outgoing_account_id;
    rec.incoming_account_id = incoming_account_id;
    rec.authorized_by = authorizing_actor_id;
    rec.reason = std::move(reason);
    rec.outgoing_revoked = (erased > 0U);
    rec.transferred_at = core::now_utc();
    transfers_[organisation_id.value].push_back(rec);
    return core::Result<AuthorityTransferRecord>::ok(rec);
}

bool TreasuryEngine::verify_ledger_integrity(const core::OrganisationId& organisation_id) const {
    std::lock_guard lock(mutex_);
    const auto it = ledger_.find(organisation_id.value);
    if (it == ledger_.end()) {
        return true;
    }
    std::string expected_prev(64, '0');
    for (const auto& e : it->second) {
        if (e.previous_sha256 != expected_prev) return false;
        std::int64_t debits = 0;
        std::int64_t credits = 0;
        for (const auto& l : e.lines) {
            debits += l.debit_minor;
            credits += l.credit_minor;
        }
        if (debits != credits) return false;
        if (compute_entry_hash(e) != e.entry_sha256) return false;
        expected_prev = e.entry_sha256;
    }
    return true;
}

TreasurySummary TreasuryEngine::summary(const core::OrganisationId& organisation_id) const {
    TreasurySummary s;
    s.organisation_id = organisation_id;
    {
        std::lock_guard lock(mutex_);
        if (const auto it = accounts_.find(organisation_id.value); it != accounts_.end()) {
            s.account_count = it->second.size();
        }
        if (const auto it = proposals_.find(organisation_id.value); it != proposals_.end()) {
            for (const auto& [k, p] : it->second) {
                (void)k;
                if (p.status == PaymentStatus::Proposed) ++s.pending_payments;
                if (p.status == PaymentStatus::ApprovedPendingExternalSettlement) {
                    ++s.approved_payments;
                }
            }
        }
        if (const auto it = budgets_.find(organisation_id.value); it != budgets_.end()) {
            for (const auto& [k, b] : it->second) {
                (void)k;
                s.total_allocated_budget_minor += b.allocated_minor;
                s.total_spent_budget_minor += b.spent_minor;
            }
        }
        if (const auto it = ledger_.find(organisation_id.value); it != ledger_.end()) {
            s.ledger_entries = static_cast<std::uint64_t>(it->second.size());
        }
    }
    s.ledger_chain_valid = verify_ledger_integrity(organisation_id);
    return s;
}

FinancialStatement TreasuryEngine::generate_financial_statement(
    const core::OrganisationId& organisation_id
) const {
    FinancialStatement fs;
    fs.organisation_id = organisation_id;
    {
        std::lock_guard lock(mutex_);
        if (const auto it = accounts_.find(organisation_id.value); it != accounts_.end()) {
            for (const auto& [k, a] : it->second) {
                (void)k;
                fs.rows.push_back(TrialBalanceRow{a.account_id, a.name, a.type, a.balance_minor});
                switch (a.type) {
                    case AccountType::Asset:
                        fs.total_assets_minor += a.balance_minor;
                        break;
                    case AccountType::Liability:
                        fs.total_liabilities_minor += a.balance_minor;
                        break;
                    case AccountType::Equity:
                        fs.total_equity_minor += a.balance_minor;
                        break;
                    case AccountType::Income:
                        fs.total_income_minor += a.balance_minor;
                        break;
                    case AccountType::Expense:
                        fs.total_expense_minor += a.balance_minor;
                        break;
                }
            }
        }
    }
    fs.net_position_minor = fs.total_income_minor - fs.total_expense_minor;
    fs.balanced = verify_ledger_integrity(organisation_id);
    return fs;
}

ReconciliationResult TreasuryEngine::reconcile_account(
    const core::OrganisationId& organisation_id,
    const std::string& account_id,
    std::int64_t external_statement_balance_minor
) const {
    ReconciliationResult r;
    r.expected_external_balance_minor = external_statement_balance_minor;
    const auto acct = get_account(organisation_id, account_id);
    if (!acct) {
        return r;
    }
    r.internal_balance_minor = acct.value().balance_minor;
    r.ledger_delta_minor = external_statement_balance_minor - r.internal_balance_minor;
    r.reconciled = (r.ledger_delta_minor == 0);
    return r;
}

std::vector<AuthorityTransferRecord> TreasuryEngine::transfer_history(
    const core::OrganisationId& organisation_id
) const {
    std::lock_guard lock(mutex_);
    const auto it = transfers_.find(organisation_id.value);
    return it != transfers_.end() ? it->second : std::vector<AuthorityTransferRecord>{};
}

core::Result<LedgerAccount> TreasuryEngine::get_account(
    const core::OrganisationId& organisation_id,
    const std::string& account_id
) const {
    std::lock_guard lock(mutex_);
    const auto oit = accounts_.find(organisation_id.value);
    if (oit == accounts_.end()) {
        return core::Result<LedgerAccount>::err(core::ErrorCode::NotFound, "Account not found");
    }
    const auto ait = oit->second.find(account_id);
    if (ait == oit->second.end()) {
        return core::Result<LedgerAccount>::err(core::ErrorCode::NotFound, "Account not found");
    }
    return core::Result<LedgerAccount>::ok(ait->second);
}

} // namespace mindweave::treasury
