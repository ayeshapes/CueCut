#include "cuecut/engine/actor.hpp"

#include <algorithm>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_actor(const Actor::Spec& spec, std::string message, const std::string& detail) {
    std::string context = "actor ";
    context += spec.external_id.empty() ? "<no id>" : spec.external_id;
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

Status check_contract(const Actor::Spec& spec) {
    if (spec.contract_start.has_value() && !spec.contract_start->valid()) {
        return invalid_actor(spec, "contract start must be a valid day",
                             "contract_start=" + std::to_string(spec.contract_start->value()));
    }
    if (spec.contract_stop.has_value() && !spec.contract_stop->valid()) {
        return invalid_actor(spec, "contract stop must be a valid day",
                             "contract_stop=" + std::to_string(spec.contract_stop->value()));
    }
    if (spec.contract_start.has_value() && spec.contract_stop.has_value() &&
        *spec.contract_stop < *spec.contract_start) {
        return invalid_actor(spec, "contract stop must not be before contract start",
                             "contract_start=" + std::to_string(spec.contract_start->value()) +
                                 ", contract_stop=" + std::to_string(spec.contract_stop->value()));
    }
    return Status{};
}

}  // namespace

Actor::Actor(Spec spec, std::vector<DayInterval> availability)
    : external_id_(std::move(spec.external_id)),
      availability_(std::move(availability)),
      contract_start_(spec.contract_start),
      contract_stop_(spec.contract_stop),
      rate_card_ref_(std::move(spec.rate_card_ref)),
      drop_and_pickup_(std::move(spec.drop_and_pickup)) {}

Result<Actor> Actor::create(Spec spec) noexcept {
    if (spec.external_id.empty()) {
        return invalid_actor(spec, "external id must not be empty", "");
    }
    const Status contract = check_contract(spec);
    if (!contract.ok()) {
        return contract;
    }
    Result<std::vector<DayInterval>> normalized = normalize_day_intervals(spec.availability);
    if (!normalized.ok()) {
        return invalid_actor(spec, "availability " + normalized.status().message(),
                             normalized.status().context().value_or(""));
    }
    return Actor{std::move(spec), std::move(normalized).value()};
}

std::optional<DayIdx> Actor::next_available_day(DayIdx day) const noexcept {
    if (!day.valid()) {
        return std::nullopt;
    }
    // Ranges are sorted and disjoint, so their ends are sorted too: find the
    // first range that ends after `day`.
    const auto range = std::lower_bound(
        availability_.begin(), availability_.end(), day,
        [](const DayInterval& interval, DayIdx target) { return interval.end <= target; });
    if (range == availability_.end()) {
        return std::nullopt;
    }
    return range->start <= day ? day : range->start;
}

bool Actor::is_available(DayIdx day) const noexcept {
    const std::optional<DayIdx> next = next_available_day(day);
    return next.has_value() && *next == day;
}

bool Actor::is_within_contract(DayIdx day) const noexcept {
    if (!day.valid()) {
        return false;
    }
    if (contract_start_.has_value() && day < *contract_start_) {
        return false;
    }
    return !(contract_stop_.has_value() && *contract_stop_ < day);
}

}  // namespace cuecut::engine
