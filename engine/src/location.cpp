#include "cuecut/engine/location.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_location(const Location::Spec& spec, std::string message,
                        const std::string& detail) {
    std::string context = "location ";
    context += spec.external_id.empty() ? "<no id>" : spec.external_id;
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

Status check_setup_minutes(const Location::Spec& spec) {
    if (spec.setup_minutes.has_value() &&
        (*spec.setup_minutes < 0 || *spec.setup_minutes > kMinutesPerDay)) {
        return invalid_location(spec, "setup time must be between 0 and 1440 minutes",
                                "setup_minutes=" + std::to_string(*spec.setup_minutes));
    }
    return Status{};
}

Status check_daylight(const Location::Spec& spec) {
    if (!spec.daylight.has_value()) {
        return Status{};
    }
    const DaylightWindow& window = *spec.daylight;
    const auto in_range = [](std::int32_t minutes) {
        return minutes >= 0 && minutes <= kMinutesPerDay;
    };
    if (!in_range(window.minutes_after_sunrise) || !in_range(window.minutes_before_sunset)) {
        return invalid_location(
            spec, "daylight window offsets must be between 0 and 1440 minutes",
            "minutes_after_sunrise=" + std::to_string(window.minutes_after_sunrise) +
                ", minutes_before_sunset=" + std::to_string(window.minutes_before_sunset));
    }
    return Status{};
}

}  // namespace

Location::Location(Spec spec, std::vector<DayInterval> availability, PermitRules permit)
    : external_id_(std::move(spec.external_id)),
      name_(std::move(spec.name)),
      address_(std::move(spec.address)),
      availability_(std::move(availability)),
      permit_(std::move(permit)),
      setup_minutes_(spec.setup_minutes),
      daylight_(spec.daylight),
      rate_card_ref_(std::move(spec.rate_card_ref)) {}

Result<Location> Location::create(Spec spec) noexcept {
    if (spec.external_id.empty()) {
        return invalid_location(spec, "external id must not be empty", "");
    }
    if (const Status status = check_setup_minutes(spec); !status.ok()) {
        return status;
    }
    if (const Status status = check_daylight(spec); !status.ok()) {
        return status;
    }

    // Day ranges reuse the actor model's normalization, not a copy of it.
    Result<std::vector<DayInterval>> availability = normalize_day_intervals(spec.availability);
    if (!availability.ok()) {
        return invalid_location(spec, "availability " + availability.status().message(),
                                availability.status().context().value_or(""));
    }
    Result<std::vector<DayInterval>> dates = normalize_day_intervals(spec.permit.permitted_dates);
    if (!dates.ok()) {
        return invalid_location(spec, "permitted date " + dates.status().message(),
                                dates.status().context().value_or(""));
    }
    // Check the windows here, rather than only in normalize_minute_windows, so
    // the message says "permit time window" and names the offending one.
    for (std::size_t i = 0; i < spec.permit.time_windows.size(); ++i) {
        const Status status = check_minute_window(spec.permit.time_windows[i], "permit time window",
                                                  /*allow_empty=*/true);
        if (!status.ok()) {
            return invalid_location(
                spec, status.message(),
                "time_windows[" + std::to_string(i) + "]: " + status.context().value_or(""));
        }
    }
    Result<std::vector<MinuteWindow>> windows = normalize_minute_windows(spec.permit.time_windows);
    if (!windows.ok()) {
        return windows.status();  // unreachable: every window was checked above
    }

    PermitRules permit{std::move(dates).value(), std::move(windows).value()};
    return Location{std::move(spec), std::move(availability).value(), std::move(permit)};
}

bool Location::is_available(DayIdx day) const noexcept { return contains_day(availability_, day); }

bool Location::is_permitted(DayIdx day, MinuteWindow window) const noexcept {
    if (!day.valid() || !window.valid() || window.empty()) {
        return false;
    }
    if (!permit_.permitted_dates.empty() && !contains_day(permit_.permitted_dates, day)) {
        return false;
    }
    if (permit_.time_windows.empty()) {
        return true;
    }
    // Windows are sorted and disjoint: the only candidate is the last one that
    // starts at or before the requested start.
    const auto after = std::upper_bound(
        permit_.time_windows.begin(), permit_.time_windows.end(), window.start,
        [](std::int32_t start, const MinuteWindow& candidate) { return start < candidate.start; });
    return after != permit_.time_windows.begin() && std::prev(after)->contains(window);
}

}  // namespace cuecut::engine
