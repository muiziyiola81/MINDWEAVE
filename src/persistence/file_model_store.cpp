#include "mindweave/persistence/file_model_store.hpp"

#include "mindweave/sentinel/crypto.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <mutex>
#include <sstream>
#include <utility>

namespace mindweave::persistence {

namespace {

[[nodiscard]] std::string esc(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 4U);
    for (const char ch : input) {
        switch (ch) {
            case '\\':
                out.append("\\\\");
                break;
            case '|':
                out.append("\\p");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

[[nodiscard]] std::string unesc(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0U; i < input.size(); ++i) {
        if (input[i] == '\\' && i + 1U < input.size()) {
            const char n = input[++i];
            switch (n) {
                case '\\':
                    out.push_back('\\');
                    break;
                case 'p':
                    out.push_back('|');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                default:
                    out.push_back(n);
                    break;
            }
        } else {
            out.push_back(input[i]);
        }
    }
    return out;
}

[[nodiscard]] std::vector<std::string> split_fields(std::string_view line) {
    std::vector<std::string> fields;
    std::size_t start = 0U;
    while (start <= line.size()) {
        const std::size_t pos = line.find('|', start);
        if (pos == std::string_view::npos) {
            fields.push_back(unesc(line.substr(start)));
            break;
        }
        fields.push_back(unesc(line.substr(start, pos - start)));
        start = pos + 1U;
    }
    return fields;
}

[[nodiscard]] std::string encode_attrs(const org_model::AttributeMap& attrs) {
    std::ostringstream oss;
    bool first = true;
    for (const auto& [k, v] : attrs) {
        if (!first) {
            oss << ";";
        }
        first = false;
        if (std::holds_alternative<std::string>(v)) {
            oss << "s:" << sentinel::to_hex(std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(k.data()), k.size()))
                << "=" << sentinel::to_hex(std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(std::get<std::string>(v).data()),
                              std::get<std::string>(v).size()));
        } else if (std::holds_alternative<std::int64_t>(v)) {
            oss << "i:" << sentinel::to_hex(std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(k.data()), k.size()))
                << "=" << std::get<std::int64_t>(v);
        } else if (std::holds_alternative<double>(v)) {
            oss << "d:" << sentinel::to_hex(std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(k.data()), k.size()))
                << "=" << std::get<double>(v);
        } else {
            oss << "b:" << sentinel::to_hex(std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(k.data()), k.size()))
                << "=" << (std::get<bool>(v) ? "1" : "0");
        }
    }
    return oss.str();
}

[[nodiscard]] org_model::AttributeMap decode_attrs(std::string_view encoded) {
    org_model::AttributeMap out;
    if (encoded.empty()) {
        return out;
    }
    std::size_t start = 0U;
    while (start < encoded.size()) {
        const std::size_t semi = encoded.find(';', start);
        const std::string_view item =
            semi == std::string_view::npos ? encoded.substr(start) : encoded.substr(start, semi - start);
        start = semi == std::string_view::npos ? encoded.size() : semi + 1U;
        if (item.size() < 4U || item[1] != ':') {
            continue;
        }
        const char type = item[0];
        const std::size_t eq = item.find('=', 2U);
        if (eq == std::string_view::npos) {
            continue;
        }
        const auto k_bytes = sentinel::from_hex(item.substr(2U, eq - 2U));
        if (!k_bytes) {
            continue;
        }
        std::string key(k_bytes.value().begin(), k_bytes.value().end());
        const std::string_view val_sv = item.substr(eq + 1U);
        if (type == 's') {
            const auto v_bytes = sentinel::from_hex(val_sv);
            if (v_bytes) {
                out.insert_or_assign(std::move(key),
                                     std::string(v_bytes.value().begin(), v_bytes.value().end()));
            }
        } else if (type == 'i') {
            std::int64_t val = 0;
            std::from_chars(val_sv.data(), val_sv.data() + val_sv.size(), val);
            out.insert_or_assign(std::move(key), val);
        } else if (type == 'd') {
            try {
                out.insert_or_assign(std::move(key), std::stod(std::string{val_sv}));
            } catch (...) {}
        } else if (type == 'b') {
            out.insert_or_assign(std::move(key), val_sv == "1");
        }
    }
    return out;
}

[[nodiscard]] std::uint64_t parse_u64(std::string_view sv) noexcept {
    std::uint64_t val = 0U;
    std::from_chars(sv.data(), sv.data() + sv.size(), val);
    return val;
}

[[nodiscard]] std::int64_t parse_i64(std::string_view sv) noexcept {
    std::int64_t val = 0;
    std::from_chars(sv.data(), sv.data() + sv.size(), val);
    return val;
}

[[nodiscard]] std::string join_ids(const std::vector<std::string>& ids) {
    std::string out;
    for (std::size_t i = 0U; i < ids.size(); ++i) {
        if (i > 0U) out.push_back(',');
        out.append(sentinel::to_hex(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(ids[i].data()), ids[i].size())));
    }
    return out;
}

[[nodiscard]] std::vector<std::string> split_ids(std::string_view sv) {
    std::vector<std::string> out;
    if (sv.empty()) return out;
    std::size_t start = 0U;
    while (start < sv.size()) {
        const std::size_t pos = sv.find(',', start);
        const std::string_view tok =
            pos == std::string_view::npos ? sv.substr(start) : sv.substr(start, pos - start);
        start = pos == std::string_view::npos ? sv.size() : pos + 1U;
        if (const auto bytes = sentinel::from_hex(tok); bytes) {
            out.emplace_back(bytes.value().begin(), bytes.value().end());
        }
    }
    return out;
}

core::VoidResult write_atomic_file(const std::filesystem::path& target, std::string_view content) {
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
        return core::VoidResult::err(
            core::ErrorCode::ServiceUnavailable, "Failed to create directory: " + ec.message()
        );
    }
    const std::filesystem::path tmp = target.string() + ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return core::VoidResult::err(
                core::ErrorCode::ServiceUnavailable, "Failed to open temp file for writing"
            );
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs) {
            return core::VoidResult::err(
                core::ErrorCode::ServiceUnavailable, "Failed to flush temp file"
            );
        }
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return core::VoidResult::err(
            core::ErrorCode::ServiceUnavailable, "Atomic rename failed: " + ec.message()
        );
    }
    return core::VoidResult::ok(core::Unit{});
}

core::Result<std::string> read_entire_file(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return core::Result<std::string>::err(
            core::ErrorCode::NotFound, "File not found: " + path.string()
        );
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (!ifs.eof() && ifs.fail()) {
        return core::Result<std::string>::err(
            core::ErrorCode::ServiceUnavailable, "Failed reading file: " + path.string()
        );
    }
    return core::Result<std::string>::ok(oss.str());
}

} // namespace

std::string serialize_organisational_model(const org_model::OrganisationalModel& model) {
    std::ostringstream body;
    body << "META|" << esc(model.model_id.value) << "|" << esc(model.organisation_id.value)
         << "|" << model.version << "|" << static_cast<int>(model.approval_status)
         << "|" << (model.approved_by.has_value() ? esc(model.approved_by->value) : "") << "\n";

    body << "PROFILE|" << esc(model.profile.legal_name) << "|" << esc(model.profile.display_name)
         << "|" << esc(model.profile.purpose) << "|" << esc(model.profile.operating_model_summary)
         << "|" << esc(model.profile.primary_jurisdiction)
         << "|" << static_cast<int>(model.profile.origin)
         << "|" << esc(encode_attrs(model.profile.attributes)) << "\n";

    for (const auto& [k, u] : model.units) {
        (void)k;
        body << "UNIT|" << esc(u.id.value) << "|" << esc(u.organisation_id.value)
             << "|" << (u.parent_unit_id.has_value() ? esc(u.parent_unit_id->value) : "")
             << "|" << (u.branch_unit_id.has_value() ? esc(u.branch_unit_id->value) : "")
             << "|" << static_cast<int>(u.kind) << "|" << esc(u.custom_kind)
             << "|" << esc(u.name) << "|" << esc(u.description) << "|" << esc(u.location)
             << "|" << esc(encode_attrs(u.attributes)) << "\n";
    }

    for (const auto& [k, p] : model.positions) {
        (void)k;
        body << "POS|" << esc(p.id.value) << "|" << esc(p.organisation_id.value)
             << "|" << esc(p.unit_id.value) << "|" << esc(p.title)
             << "|" << join_ids(p.responsibilities)
             << "|" << (p.reports_to_position_id.has_value() ? esc(p.reports_to_position_id->value) : "")
             << "|" << esc(encode_attrs(p.attributes)) << "\n";
    }

    for (const auto& [k, a] : model.employee_assignments) {
        (void)k;
        body << "ASN|" << esc(a.account_id.value) << "|" << esc(a.organisation_id.value)
             << "|" << esc(a.position_id.value) << "|" << esc(a.unit_id.value)
             << "|" << (a.primary ? "1" : "0") << "|" << (a.active ? "1" : "0")
             << "|" << join_ids(a.specific_responsibilities)
             << "|" << esc(encode_attrs(a.attributes)) << "\n";
    }

    for (const auto& [k, act] : model.activities) {
        (void)k;
        std::vector<std::string> caps;
        for (const auto& cid : act.required_capabilities) caps.push_back(cid.value);
        body << "ACT|" << esc(act.id.value) << "|" << esc(act.organisation_id.value)
             << "|" << esc(act.owning_unit_id.value) << "|" << esc(act.name)
             << "|" << esc(act.description) << "|" << (act.is_core_operation ? "1" : "0")
             << "|" << join_ids(caps) << "|" << esc(encode_attrs(act.attributes)) << "\n";
    }

    for (const auto& [k, c] : model.capabilities) {
        (void)k;
        std::vector<std::string> deps;
        for (const auto& d : c.depends_on) deps.push_back(d.value);
        body << "CAP|" << esc(c.id.value) << "|" << esc(c.organisation_id.value)
             << "|" << esc(c.key) << "|" << esc(c.name) << "|" << esc(c.description)
             << "|" << static_cast<int>(c.status) << "|" << static_cast<int>(c.origin)
             << "|" << (c.implementation_available ? "1" : "0") << "|" << join_ids(deps)
             << "|" << esc(c.rationale) << "|" << esc(encode_attrs(c.attributes)) << "\n";
    }

    for (const auto& [k, r] : model.requirements) {
        (void)k;
        body << "REQ|" << esc(r.id.value) << "|" << esc(r.organisation_id.value)
             << "|" << esc(r.title) << "|" << esc(r.description)
             << "|" << static_cast<int>(r.confirmation_status) << "|" << static_cast<int>(r.origin)
             << "|" << (r.mandatory ? "1" : "0")
             << "|" << (r.mapped_capability_id.has_value() ? esc(r.mapped_capability_id->value) : "")
             << "|" << esc(r.evidence_or_source) << "|" << esc(encode_attrs(r.attributes)) << "\n";
    }

    for (const auto& [k, cl] : model.clarifications) {
        (void)k;
        body << "CLAR|" << esc(cl.id.value) << "|" << esc(cl.organisation_id.value)
             << "|" << esc(cl.question) << "|" << esc(cl.context)
             << "|" << (cl.related_requirement_id.has_value() ? esc(cl.related_requirement_id->value) : "")
             << "|" << (cl.related_capability_id.has_value() ? esc(cl.related_capability_id->value) : "")
             << "|" << static_cast<int>(cl.asked_by_origin) << "|" << (cl.resolved ? "1" : "0")
             << "|" << esc(cl.answer)
             << "|" << (cl.resolved_by.has_value() ? esc(cl.resolved_by->value) : "") << "\n";
    }

    for (const auto& [k, pol] : model.policies) {
        (void)k;
        body << "POL|" << esc(pol.id.value) << "|" << esc(pol.organisation_id.value)
             << "|" << esc(pol.name) << "|" << esc(pol.description)
             << "|" << static_cast<int>(pol.enforcement) << "|" << esc(pol.scope_summary)
             << "|" << esc(pol.constraint_expression) << "|" << static_cast<int>(pol.origin)
             << "|" << static_cast<int>(pol.approval_status) << "|" << esc(encode_attrs(pol.attributes)) << "\n";
    }

    if (model.financial_model.has_value()) {
        const auto& fm = *model.financial_model;
        body << "FIN|" << esc(fm.id.value) << "|" << esc(fm.organisation_id.value)
             << "|" << static_cast<int>(fm.mode) << "|" << esc(fm.custom_mode_label)
             << "|" << esc(fm.currency_code) << "|" << (fm.billing_required ? "1" : "0")
             << "|" << (fm.payment_processing_required ? "1" : "0")
             << "|" << (fm.insurance_claims_required ? "1" : "0")
             << "|" << (fm.accepts_grants_or_donations ? "1" : "0")
             << "|" << (fm.departmental_budgets_required ? "1" : "0")
             << "|" << (fm.payroll_required ? "1" : "0")
             << "|" << (fm.human_approval_required_for_payments ? "1" : "0")
             << "|" << join_ids(fm.funding_sources)
             << "|" << esc(encode_attrs(fm.attributes)) << "\n";
    }

    for (const auto& [k, rel] : model.relationships) {
        (void)k;
        body << "REL|" << esc(rel.id.value) << "|" << esc(rel.organisation_id.value)
             << "|" << static_cast<int>(rel.source.kind) << "|" << esc(rel.source.id)
             << "|" << static_cast<int>(rel.target.kind) << "|" << esc(rel.target.id)
             << "|" << static_cast<int>(rel.kind) << "|" << esc(rel.custom_label)
             << "|" << esc(rel.description) << "|" << static_cast<int>(rel.origin) << "\n";
    }

    for (const auto& [k, res] : model.resources) {
        (void)k;
        body << "RES|" << esc(res.id.value) << "|" << esc(res.organisation_id.value)
             << "|" << esc(res.name) << "|" << esc(res.category)
             << "|" << (res.custodian_unit_id.has_value() ? esc(res.custodian_unit_id->value) : "")
             << "|" << (res.custodian_account_id.has_value() ? esc(res.custodian_account_id->value) : "")
             << "|" << res.quantity << "|" << esc(res.status)
             << "|" << esc(encode_attrs(res.attributes)) << "\n";
    }

    for (const auto& [k, ds] : model.data_assets) {
        (void)k;
        std::vector<std::string> consumers;
        for (const auto& cid : ds.consumer_unit_ids) consumers.push_back(cid.value);
        body << "DATA|" << esc(ds.id.value) << "|" << esc(ds.organisation_id.value)
             << "|" << esc(ds.name) << "|" << esc(ds.classification)
             << "|" << esc(ds.owner_unit_id.value)
             << "|" << (ds.steward_account_id.has_value() ? esc(ds.steward_account_id->value) : "")
             << "|" << join_ids(consumers) << "|" << (ds.contains_sensitive_data ? "1" : "0")
             << "|" << esc(ds.retention_policy) << "|" << esc(encode_attrs(ds.attributes)) << "\n";
    }

    for (const auto& h : model.history) {
        body << "HIST|" << h.version << "|" << (h.actor_account_id.has_value() ? esc(h.actor_account_id->value) : "")
             << "|" << esc(h.change_type) << "|" << esc(h.entity_id) << "|" << esc(h.summary)
             << "|" << static_cast<int>(h.origin) << "\n";
    }

    const std::string body_str = body.str();
    const std::string checksum = sentinel::sha256_hex(body_str);
    return "MWMODEL1|" + checksum + "\n" + body_str;
}

core::Result<org_model::OrganisationalModel> deserialize_organisational_model(
    std::string_view payload
) {
    const std::size_t nl = payload.find('\n');
    if (nl == std::string_view::npos) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidArgument, "Truncated model file header"
        );
    }
    const std::string_view header = payload.substr(0U, nl);
    const std::string_view body = payload.substr(nl + 1U);
    if (!header.starts_with("MWMODEL1|")) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidArgument, "Unsupported model storage format"
        );
    }
    const std::string_view expected_sha = header.substr(9U);
    const std::string actual_sha = sentinel::sha256_hex(body);
    if (!sentinel::constant_time_equal(expected_sha, actual_sha)) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidStateTransition,
            "Organisational model SHA-256 integrity check failed (file corrupted or tampered)"
        );
    }

    org_model::OrganisationalModel m;
    std::size_t start = 0U;
    while (start < body.size()) {
        const std::size_t end = body.find('\n', start);
        const std::string_view line =
            end == std::string_view::npos ? body.substr(start) : body.substr(start, end - start);
        start = end == std::string_view::npos ? body.size() : end + 1U;
        if (line.empty()) continue;

        const auto f = split_fields(line);
        if (f.empty()) continue;
        const std::string& tag = f[0];

        if (tag == "META" && f.size() >= 6U) {
            m.model_id = org_model::ModelId{f[1]};
            m.organisation_id = core::OrganisationId{f[2]};
            m.version = parse_u64(f[3]);
            m.approval_status = static_cast<org_model::ApprovalStatus>(parse_i64(f[4]));
            if (!f[5].empty()) m.approved_by = core::AccountId{f[5]};
        } else if (tag == "PROFILE" && f.size() >= 8U) {
            m.profile.organisation_id = m.organisation_id;
            m.profile.legal_name = f[1];
            m.profile.display_name = f[2];
            m.profile.purpose = f[3];
            m.profile.operating_model_summary = f[4];
            m.profile.primary_jurisdiction = f[5];
            m.profile.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[6]));
            m.profile.attributes = decode_attrs(f[7]);
        } else if (tag == "UNIT" && f.size() >= 11U) {
            org_model::OrganisationalUnit u;
            u.id = org_model::UnitId{f[1]};
            u.organisation_id = core::OrganisationId{f[2]};
            if (!f[3].empty()) u.parent_unit_id = org_model::UnitId{f[3]};
            if (!f[4].empty()) u.branch_unit_id = org_model::UnitId{f[4]};
            u.kind = static_cast<org_model::UnitKind>(parse_i64(f[5]));
            u.custom_kind = f[6];
            u.name = f[7];
            u.description = f[8];
            u.location = f[9];
            u.attributes = decode_attrs(f[10]);
            m.units.insert_or_assign(u.id.value, std::move(u));
        } else if (tag == "POS" && f.size() >= 8U) {
            org_model::PositionDefinition p;
            p.id = org_model::PositionId{f[1]};
            p.organisation_id = core::OrganisationId{f[2]};
            p.unit_id = org_model::UnitId{f[3]};
            p.title = f[4];
            p.responsibilities = split_ids(f[5]);
            if (!f[6].empty()) p.reports_to_position_id = org_model::PositionId{f[6]};
            p.attributes = decode_attrs(f[7]);
            m.positions.insert_or_assign(p.id.value, std::move(p));
        } else if (tag == "ASN" && f.size() >= 9U) {
            org_model::EmployeeAssignment a;
            a.account_id = core::AccountId{f[1]};
            a.organisation_id = core::OrganisationId{f[2]};
            a.position_id = org_model::PositionId{f[3]};
            a.unit_id = org_model::UnitId{f[4]};
            a.primary = (f[5] == "1");
            a.active = (f[6] == "1");
            a.specific_responsibilities = split_ids(f[7]);
            a.attributes = decode_attrs(f[8]);
            const std::string key = a.account_id.value + ":" + a.position_id.value;
            m.employee_assignments.insert_or_assign(key, std::move(a));
        } else if (tag == "ACT" && f.size() >= 9U) {
            org_model::ActivityDefinition act;
            act.id = org_model::ActivityId{f[1]};
            act.organisation_id = core::OrganisationId{f[2]};
            act.owning_unit_id = org_model::UnitId{f[3]};
            act.name = f[4];
            act.description = f[5];
            act.is_core_operation = (f[6] == "1");
            for (const auto& cid : split_ids(f[7])) act.required_capabilities.push_back(org_model::CapabilityId{cid});
            act.attributes = decode_attrs(f[8]);
            m.activities.insert_or_assign(act.id.value, std::move(act));
        } else if (tag == "CAP" && f.size() >= 12U) {
            org_model::CapabilityEntry c;
            c.id = org_model::CapabilityId{f[1]};
            c.organisation_id = core::OrganisationId{f[2]};
            c.key = f[3];
            c.name = f[4];
            c.description = f[5];
            c.status = static_cast<org_model::CapabilityStatus>(parse_i64(f[6]));
            c.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[7]));
            c.implementation_available = (f[8] == "1");
            for (const auto& d : split_ids(f[9])) c.depends_on.push_back(org_model::CapabilityId{d});
            c.rationale = f[10];
            c.attributes = decode_attrs(f[11]);
            m.capabilities.insert_or_assign(c.id.value, std::move(c));
        } else if (tag == "REQ" && f.size() >= 11U) {
            org_model::RequirementEntry r;
            r.id = org_model::RequirementId{f[1]};
            r.organisation_id = core::OrganisationId{f[2]};
            r.title = f[3];
            r.description = f[4];
            r.confirmation_status = static_cast<org_model::CapabilityStatus>(parse_i64(f[5]));
            r.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[6]));
            r.mandatory = (f[7] == "1");
            if (!f[8].empty()) r.mapped_capability_id = org_model::CapabilityId{f[8]};
            r.evidence_or_source = f[9];
            r.attributes = decode_attrs(f[10]);
            m.requirements.insert_or_assign(r.id.value, std::move(r));
        } else if (tag == "CLAR" && f.size() >= 11U) {
            org_model::ClarificationRequest cl;
            cl.id = org_model::ClarificationId{f[1]};
            cl.organisation_id = core::OrganisationId{f[2]};
            cl.question = f[3];
            cl.context = f[4];
            if (!f[5].empty()) cl.related_requirement_id = org_model::RequirementId{f[5]};
            if (!f[6].empty()) cl.related_capability_id = org_model::CapabilityId{f[6]};
            cl.asked_by_origin = static_cast<org_model::InformationOrigin>(parse_i64(f[7]));
            cl.resolved = (f[8] == "1");
            cl.answer = f[9];
            if (!f[10].empty()) cl.resolved_by = core::AccountId{f[10]};
            m.clarifications.insert_or_assign(cl.id.value, std::move(cl));
        } else if (tag == "POL" && f.size() >= 11U) {
            org_model::PolicyRule pol;
            pol.id = org_model::PolicyId{f[1]};
            pol.organisation_id = core::OrganisationId{f[2]};
            pol.name = f[3];
            pol.description = f[4];
            pol.enforcement = static_cast<org_model::PolicyEnforcement>(parse_i64(f[5]));
            pol.scope_summary = f[6];
            pol.constraint_expression = f[7];
            pol.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[8]));
            pol.approval_status = static_cast<org_model::ApprovalStatus>(parse_i64(f[9]));
            pol.attributes = decode_attrs(f[10]);
            m.policies.insert_or_assign(pol.id.value, std::move(pol));
        } else if (tag == "FIN" && f.size() >= 15U) {
            org_model::FinancialOperatingModel fm;
            fm.id = org_model::FinancialModelId{f[1]};
            fm.organisation_id = core::OrganisationId{f[2]};
            fm.mode = static_cast<org_model::FinancialMode>(parse_i64(f[3]));
            fm.custom_mode_label = f[4];
            fm.currency_code = f[5];
            fm.billing_required = (f[6] == "1");
            fm.payment_processing_required = (f[7] == "1");
            fm.insurance_claims_required = (f[8] == "1");
            fm.accepts_grants_or_donations = (f[9] == "1");
            fm.departmental_budgets_required = (f[10] == "1");
            fm.payroll_required = (f[11] == "1");
            fm.human_approval_required_for_payments = (f[12] == "1");
            fm.funding_sources = split_ids(f[13]);
            fm.attributes = decode_attrs(f[14]);
            m.financial_model = std::move(fm);
        } else if (tag == "REL" && f.size() >= 11U) {
            org_model::EntityRelationship rel;
            rel.id = org_model::RelationshipId{f[1]};
            rel.organisation_id = core::OrganisationId{f[2]};
            rel.source = org_model::EntityRef{static_cast<org_model::EntityKind>(parse_i64(f[3])), f[4]};
            rel.target = org_model::EntityRef{static_cast<org_model::EntityKind>(parse_i64(f[5])), f[6]};
            rel.kind = static_cast<org_model::RelationshipKind>(parse_i64(f[7]));
            rel.custom_label = f[8];
            rel.description = f[9];
            rel.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[10]));
            m.relationships.insert_or_assign(rel.id.value, std::move(rel));
        } else if (tag == "RES" && f.size() >= 10U) {
            org_model::ResourceAsset res;
            res.id = org_model::ResourceId{f[1]};
            res.organisation_id = core::OrganisationId{f[2]};
            res.name = f[3];
            res.category = f[4];
            if (!f[5].empty()) res.custodian_unit_id = org_model::UnitId{f[5]};
            if (!f[6].empty()) res.custodian_account_id = core::AccountId{f[6]};
            res.quantity = parse_i64(f[7]);
            res.status = f[8];
            res.attributes = decode_attrs(f[9]);
            m.resources.insert_or_assign(res.id.value, std::move(res));
        } else if (tag == "DATA" && f.size() >= 11U) {
            org_model::DataAssetOwnership ds;
            ds.id = org_model::DatasetId{f[1]};
            ds.organisation_id = core::OrganisationId{f[2]};
            ds.name = f[3];
            ds.classification = f[4];
            ds.owner_unit_id = org_model::UnitId{f[5]};
            if (!f[6].empty()) ds.steward_account_id = core::AccountId{f[6]};
            for (const auto& cid : split_ids(f[7])) ds.consumer_unit_ids.push_back(org_model::UnitId{cid});
            ds.contains_sensitive_data = (f[8] == "1");
            ds.retention_policy = f[9];
            ds.attributes = decode_attrs(f[10]);
            m.data_assets.insert_or_assign(ds.id.value, std::move(ds));
        } else if (tag == "HIST" && f.size() >= 7U) {
            org_model::ModelChangeRecord h;
            h.version = parse_u64(f[1]);
            if (!f[2].empty()) h.actor_account_id = core::AccountId{f[2]};
            h.change_type = f[3];
            h.entity_id = f[4];
            h.summary = f[5];
            h.origin = static_cast<org_model::InformationOrigin>(parse_i64(f[6]));
            m.history.push_back(std::move(h));
        }
    }

    return core::Result<org_model::OrganisationalModel>::ok(std::move(m));
}

FileOrganisationalModelStore::FileOrganisationalModelStore(std::filesystem::path root_directory)
    : root_dir_(std::move(root_directory)) {}

std::filesystem::path FileOrganisationalModelStore::org_dir(
    const core::OrganisationId& org_id
) const {
    return root_dir_ / org_id.value;
}

std::filesystem::path FileOrganisationalModelStore::version_path(
    const core::OrganisationId& org_id,
    org_model::ModelVersionNumber version
) const {
    const std::string ver = std::to_string(version);
    std::string filename;
    filename.reserve(ver.size() + 7U);
    filename.push_back('v');
    filename.append(ver);
    filename.append(".mwmdl");
    return org_dir(org_id) / filename;
}

std::filesystem::path FileOrganisationalModelStore::latest_path(
    const core::OrganisationId& org_id
) const {
    return org_dir(org_id) / "latest.mwmdl";
}

core::VoidResult FileOrganisationalModelStore::save_model(
    const org_model::OrganisationalModel& model,
    org_model::ModelVersionNumber expected_version
) {
    if (!core::is_valid_key_part(model.organisation_id.value) ||
        !core::is_valid_key_part(model.model_id.value)) {
        return core::VoidResult::err(
            core::ErrorCode::InvalidArgument, "Model requires valid organisation_id and model_id"
        );
    }

    std::unique_lock lock(mutex_);
    const auto lpath = latest_path(model.organisation_id);
    const bool has_existing = std::filesystem::exists(lpath);
    if (expected_version == 0U) {
        if (has_existing) {
            return core::VoidResult::err(
                core::ErrorCode::AlreadyExists,
                "Durable model already exists for '" + model.organisation_id.value + "'"
            );
        }
    } else {
        if (!has_existing) {
            return core::VoidResult::err(
                core::ErrorCode::NotFound, "Durable model not found for optimistic update"
            );
        }
        auto existing_raw = read_entire_file(lpath);
        if (!existing_raw) {
            return core::VoidResult::err(existing_raw.error());
        }
        auto existing = deserialize_organisational_model(existing_raw.value());
        if (!existing) {
            return core::VoidResult::err(existing.error());
        }
        if (existing.value().version != expected_version) {
            return core::VoidResult::err(
                core::ErrorCode::InvalidStateTransition,
                "Optimistic concurrency conflict: expected " + std::to_string(expected_version) +
                    ", found " + std::to_string(existing.value().version)
            );
        }
    }

    const std::string serialized = serialize_organisational_model(model);
    if (auto vres = write_atomic_file(version_path(model.organisation_id, model.version), serialized);
        !vres) {
        return vres;
    }
    return write_atomic_file(lpath, serialized);
}

core::Result<org_model::OrganisationalModel> FileOrganisationalModelStore::load_model(
    const core::OrganisationId& organisation_id
) const {
    if (!core::is_valid_key_part(organisation_id.value)) {
        return core::Result<org_model::OrganisationalModel>::err(
            core::ErrorCode::InvalidArgument, "Invalid organisation_id"
        );
    }
    std::shared_lock lock(mutex_);
    auto raw = read_entire_file(latest_path(organisation_id));
    if (!raw) {
        return core::Result<org_model::OrganisationalModel>::err(raw.error());
    }
    return deserialize_organisational_model(raw.value());
}

bool FileOrganisationalModelStore::exists(const core::OrganisationId& organisation_id) const {
    std::shared_lock lock(mutex_);
    return std::filesystem::exists(latest_path(organisation_id));
}

std::vector<core::OrganisationId> FileOrganisationalModelStore::list_organisations() const {
    std::shared_lock lock(mutex_);
    std::vector<core::OrganisationId> out;
    if (!std::filesystem::exists(root_dir_)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(root_dir_)) {
        if (entry.is_directory() && std::filesystem::exists(entry.path() / "latest.mwmdl")) {
            out.push_back(core::OrganisationId{entry.path().filename().string()});
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.value < b.value; });
    return out;
}

std::vector<org_model::ModelVersionNumber> FileOrganisationalModelStore::list_versions(
    const core::OrganisationId& organisation_id
) const {
    std::shared_lock lock(mutex_);
    std::vector<org_model::ModelVersionNumber> versions;
    const auto dir = org_dir(organisation_id);
    if (!std::filesystem::exists(dir)) {
        return versions;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        const std::string name = entry.path().filename().string();
        if (name.starts_with("v") && name.ends_with(".mwmdl")) {
            const std::string_view num_sv(name.data() + 1U, name.size() - 7U);
            versions.push_back(parse_u64(num_sv));
        }
    }
    std::sort(versions.begin(), versions.end());
    return versions;
}

core::Result<org_model::OrganisationalModel> FileOrganisationalModelStore::load_version(
    const core::OrganisationId& organisation_id,
    org_model::ModelVersionNumber version
) const {
    std::shared_lock lock(mutex_);
    auto raw = read_entire_file(version_path(organisation_id, version));
    if (!raw) {
        return core::Result<org_model::OrganisationalModel>::err(raw.error());
    }
    return deserialize_organisational_model(raw.value());
}

} // namespace mindweave::persistence
