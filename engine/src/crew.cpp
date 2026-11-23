#include "cuecut/engine/crew.hpp"

#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_crew(const Crew::Spec& spec, std::string message, const std::string& detail) {
    std::string context = "crew ";
    context += spec.external_id.empty() ? "<no id>" : spec.external_id;
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

}  // namespace

Crew::Crew(Spec spec, std::vector<DayInterval> availability)
    : external_id_(std::move(spec.external_id)),
      availability_(std::move(availability)),
      rate_card_ref_(std::move(spec.rate_card_ref)) {}

Result<Crew> Crew::create(Spec spec) noexcept {
    if (spec.external_id.empty()) {
        return invalid_crew(spec, "external id must not be empty", "");
    }
    Result<std::vector<DayInterval>> normalized = normalize_day_intervals(spec.availability);
    if (!normalized.ok()) {
        return invalid_crew(spec, "availability " + normalized.status().message(),
                            normalized.status().context().value_or(""));
    }
    return Crew{std::move(spec), std::move(normalized).value()};
}

}  // namespace cuecut::engine
