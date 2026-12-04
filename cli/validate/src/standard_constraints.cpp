#include "standard_constraints.hpp"

#include <string>
#include <utility>

#include "cuecut/engine/status.hpp"

namespace cuecut::cli {

namespace {

using engine::ConstraintParams;
using engine::ConstraintSet;
using engine::ConstraintSpec;
using engine::ConstraintType;
using engine::Status;
using engine::Strength;

Status add_hard(ConstraintSet& set, ConstraintType type, std::string tag, ConstraintParams params) {
    ConstraintSpec::Spec spec;
    spec.type = type;
    spec.strength = Strength::Hard;
    spec.params = std::move(params);
    spec.weight = 0;
    spec.tag = std::move(tag);
    engine::Result<ConstraintSpec> made = ConstraintSpec::create(std::move(spec));
    if (!made.ok()) {
        return made.status();
    }
    return set.add(std::move(made).value());
}

}  // namespace

engine::Result<ConstraintSet> standard_constraints() {
    ConstraintSet set;
    const Status results[] = {
        add_hard(set, ConstraintType::Availability, "actor-availability",
                 engine::AvailabilityParams{engine::ResourceKind::Actor}),
        add_hard(set, ConstraintType::Availability, "location-availability",
                 engine::AvailabilityParams{engine::ResourceKind::Location}),
        add_hard(set, ConstraintType::ContractWindow, "contract-window", engine::NoParams{}),
        add_hard(set, ConstraintType::Dependencies, "dependencies", engine::NoParams{}),
        // The calendar defines the limit; the spec's own figures are validated and carried, so the
        // widest valid ones are given (docs/specs/constraints.md, "Daily hour limit").
        add_hard(set, ConstraintType::DailyHourLimit, "daily-hour-limit",
                 engine::DailyHourLimitParams{1440, 0}),
        // Likewise: the calendar's min_turnaround_minutes is the minimum (0: no rule); the spec's
        // figure is validated and carried, so the least valid one is given.
        add_hard(set, ConstraintType::Turnaround, "turnaround", engine::TurnaroundParams{1}),
        // No figures: sunrise and sunset come from the calendar, the offsets from each scene or
        // location (docs/specs/constraints.md, "Daylight window rule").
        add_hard(set, ConstraintType::DaylightWindow, "daylight-window", engine::NoParams{}),
        // No figures: the permitted dates and hours are the location's own.
        add_hard(set, ConstraintType::PermitRestrictions, "permit-restrictions",
                 engine::NoParams{}),
    };
    for (const Status& status : results) {
        if (!status.ok()) {
            return status;
        }
    }
    return set;
}

}  // namespace cuecut::cli
