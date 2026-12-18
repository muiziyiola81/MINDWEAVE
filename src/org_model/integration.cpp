#include "mindweave/org_model/integration.hpp"

namespace mindweave::org_model {

CapabilityReadinessSummary summarize_capability_readiness(const OrganisationalModel& model) {
    CapabilityReadinessSummary summary;
    for (const auto& [unused_id, cap] : model.capabilities) {
        (void)unused_id;
        switch (cap.status) {
            case CapabilityStatus::RequiredConfirmed:
                summary.required_confirmed.push_back(cap.id);
                break;
            case CapabilityStatus::RequiredUnconfirmed:
                summary.required_unconfirmed.push_back(cap.id);
                break;
            case CapabilityStatus::ExplicitlyExcluded:
                summary.explicitly_excluded.push_back(cap.id);
                break;
            case CapabilityStatus::SupportedNotImplemented:
                summary.supported_not_implemented.push_back(cap.id);
                break;
            case CapabilityStatus::Optional:
                summary.optional_capabilities.push_back(cap.id);
                break;
            case CapabilityStatus::Undetermined:
                summary.undetermined.push_back(cap.id);
                break;
        }
    }
    for (const auto& [unused_id, clar] : model.clarifications) {
        (void)unused_id;
        if (!clar.resolved) {
            summary.open_clarifications.push_back(clar.id);
        }
    }
    return summary;
}

} // namespace mindweave::org_model
