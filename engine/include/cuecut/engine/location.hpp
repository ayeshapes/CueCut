#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/day_interval.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/minute_window.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/scene.hpp"

namespace cuecut::engine {

// What a location's permit allows. Days are project-relative (DayIdx).
//
// A permit is a restriction, so an empty list means "no restriction", the same
// convention as a scene's date restrictions and the OPPOSITE of availability:
//   - `permitted_dates` empty : every date is permitted.
//   - `permitted_dates` set   : only days inside one of its ranges.
//   - `time_windows` empty    : any time of day is permitted.
//   - `time_windows` set      : a shoot must fit entirely inside ONE window.
// The time windows apply on every permitted date.
//
// Time windows never cross midnight; a window with end before start is
// REJECTED by Location::create, not split (docs/specs/domain-model.md).
struct PermitRules {
    std::vector<DayInterval> permitted_dates;  // any order, may overlap; normalized by create()
    std::vector<MinuteWindow> time_windows;    // any order, may overlap; normalized by create()
};

// A place where scenes are shot.
//
// Availability is a list of day ranges, always normalized (sorted, merged,
// non-overlapping). An EMPTY availability means the location is never
// available: availability must be stated, not assumed (same rule as Actor).
// Availability and permit are separate questions: callers combine them.
class Location {
public:
    // Setup time used when a location does not state its own.
    static constexpr std::int32_t kDefaultSetupMinutes = 0;

    struct Spec {
        std::string external_id;
        std::string name;                       // free text, may be empty
        std::string address;                    // free text, may be empty
        std::vector<DayInterval> availability;  // any order, may overlap; normalized by create()
        PermitRules permit;
        // Minutes needed to set up here. Unset = kDefaultSetupMinutes.
        std::optional<std::int32_t> setup_minutes;
        // Optional: shoot only within daylight (same rule type as Scene).
        std::optional<DaylightWindow> daylight;
        std::string rate_card_ref;  // resolved later by the cost model; empty = unresolved
    };

    // InvalidArgument when the id is empty, an availability range or permit
    // date range is invalid, a permit time window is invalid (outside the day,
    // or crossing midnight), setup time is not within 0..1440, or the daylight
    // offsets are not within 0..1440.
    [[nodiscard]] static Result<Location> create(Spec spec) noexcept;

    [[nodiscard]] const std::string& external_id() const noexcept { return external_id_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const std::string& address() const noexcept { return address_; }
    // Normalized: sorted by start, merged, no empty or overlapping ranges.
    [[nodiscard]] const std::vector<DayInterval>& availability() const noexcept {
        return availability_;
    }
    // Both lists normalized.
    [[nodiscard]] const PermitRules& permit() const noexcept { return permit_; }
    [[nodiscard]] const std::optional<DaylightWindow>& daylight() const noexcept {
        return daylight_;
    }
    [[nodiscard]] const std::string& rate_card_ref() const noexcept { return rate_card_ref_; }

    // True when `day` lies in the availability. An invalid day is never available.
    [[nodiscard]] bool is_available(DayIdx day) const noexcept;

    // True when a shoot in `window` on `day` is covered by the permit: the day
    // is permitted AND the window lies inside one permit time window. Adjacent
    // permit windows count as one (08:00-12:00 plus 12:00-17:00 is 08:00-17:00).
    // False for an invalid day, an invalid window (outside the day or crossing
    // midnight) and an empty window: nothing is being shot, so nothing is
    // permitted. Says nothing about availability.
    [[nodiscard]] bool is_permitted(DayIdx day, MinuteWindow window) const noexcept;

    // Minutes of setup needed at this location: the stated value, or
    // kDefaultSetupMinutes when none was stated.
    [[nodiscard]] std::int32_t setup_minutes() const noexcept {
        return setup_minutes_.value_or(kDefaultSetupMinutes);
    }
    // The stated value only, so a caller can substitute its own default (for
    // example the calendar's) when the location did not say.
    [[nodiscard]] const std::optional<std::int32_t>& stated_setup_minutes() const noexcept {
        return setup_minutes_;
    }

private:
    Location(Spec spec, std::vector<DayInterval> availability, PermitRules permit);

    std::string external_id_;
    std::string name_;
    std::string address_;
    std::vector<DayInterval> availability_;
    PermitRules permit_;
    std::optional<std::int32_t> setup_minutes_;
    std::optional<DaylightWindow> daylight_;
    std::string rate_card_ref_;
};

}  // namespace cuecut::engine
