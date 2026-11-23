#include "cuecut/engine/equipment.hpp"

#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_equipment(const Equipment::Spec& spec, std::string message,
                         const std::string& detail) {
    std::string context = "equipment ";
    context += spec.external_id.empty() ? "<no id>" : spec.external_id;
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

}  // namespace

Equipment::Equipment(Spec spec, std::vector<DayInterval> availability)
    : external_id_(std::move(spec.external_id)),
      availability_(std::move(availability)),
      rate_card_ref_(std::move(spec.rate_card_ref)),
      capacity_(spec.capacity) {}

Result<Equipment> Equipment::create(Spec spec) noexcept {
    if (spec.external_id.empty()) {
        return invalid_equipment(spec, "external id must not be empty", "");
    }
    if (spec.capacity < 1) {
        return invalid_equipment(spec, "capacity must be at least 1",
                                 "capacity=" + std::to_string(spec.capacity));
    }
    Result<std::vector<DayInterval>> normalized = normalize_day_intervals(spec.availability);
    if (!normalized.ok()) {
        return invalid_equipment(spec, "availability " + normalized.status().message(),
                                 normalized.status().context().value_or(""));
    }
    return Equipment{std::move(spec), std::move(normalized).value()};
}

}  // namespace cuecut::engine
