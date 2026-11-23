#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/day_interval.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/status.hpp"

namespace cuecut::engine {

enum class InteriorExterior : std::uint8_t { Interior = 0, Exterior = 1 };
enum class DayNight : std::uint8_t { Day = 0, Night = 1 };

// Which days a scene may be shot on. Days are project-relative (DayIdx).
//   - `permitted` empty  : no restriction, every day is permitted.
//   - `permitted` set    : only days inside one of its ranges are permitted.
//   - `prohibited`       : days inside one of its ranges are never allowed,
//                          even when also permitted (prohibited wins).
// A set of individual dates is a list of one-day ranges.
// Note the contrast with Actor availability, where an empty list means "never".
struct DateRestrictions {
    std::vector<DayInterval> permitted;
    std::vector<DayInterval> prohibited;

    [[nodiscard]] bool allows(DayIdx day) const noexcept;
};

// The scene must be shot within the daylight of its day, trimmed at both ends:
// it may start no earlier than sunrise + minutes_after_sunrise and must end no
// later than sunset - minutes_before_sunset. Sunrise and sunset come from the
// calendar data of a later ticket; this type only carries the rule.
struct DaylightWindow {
    std::int32_t minutes_after_sunrise = 0;
    std::int32_t minutes_before_sunset = 0;
};

// One scene to be scheduled. References to other entities are dense indices
// (see IdMap); `external_id` is the id from the source data.
struct Scene {
    std::string external_id;
    std::string description;
    LocationIdx location;
    std::vector<ActorIdx> actors;   // actors needed in this scene; no duplicates
    std::int32_t page_eighths = 0;  // script length in eighths of a page: 11 = 1 3/8
    InteriorExterior interior_exterior = InteriorExterior::Interior;
    DayNight day_night = DayNight::Day;
    std::int32_t duration_minutes = 0;  // estimated shooting time, > 0
    DateRestrictions date_restrictions;
    // Plain integer. Which direction counts as more important is defined by the
    // objective in a later ticket; validate() does not constrain it.
    std::int32_t priority = 0;
    std::optional<DaylightWindow> daylight;
    std::vector<std::string> special_requirements;  // free-text tags, e.g. "stunt coordinator"
    std::vector<SceneIdx> dependencies;             // scenes that must be shot before this one

    // Checks this scene on its own and returns the first problem found, as an
    // InvalidArgument Status whose message names the field and whose context
    // names the scene. Cross-checks that need the whole problem (a dependency
    // pointing at a scene that exists, cycles, self-dependency) belong to
    // problem-level validation in a later ticket.
    [[nodiscard]] Status validate() const noexcept;
};

}  // namespace cuecut::engine
