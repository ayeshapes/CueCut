#include "cuecut/engine/constraint.hpp"

#include <algorithm>
#include <utility>

#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string_view tag) {
    std::string context = "constraint";
    if (!tag.empty()) {
        context += " '";
        context += tag;
        context += "'";
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

Status wrong_params(ConstraintType type, std::string_view tag) {
    return invalid(
        "parameters do not match constraint type " + std::string(constraint_type_name(type)), tag);
}

Status check_params(ConstraintType type, const ConstraintParams& params, std::string_view tag) {
    switch (type) {
        case ConstraintType::Availability: {
            const auto* p = std::get_if<AvailabilityParams>(&params);
            if (p == nullptr) {
                return wrong_params(type, tag);
            }
            if (p->kind > ResourceKind::Equipment) {
                return invalid("availability resource kind is not a known kind", tag);
            }
            return Status{};
        }
        case ConstraintType::DailyHourLimit: {
            const auto* p = std::get_if<DailyHourLimitParams>(&params);
            if (p == nullptr) {
                return wrong_params(type, tag);
            }
            if (p->max_minutes <= 0 || p->max_minutes > kMinutesPerDay) {
                return invalid("daily hour limit max_minutes must be in 1..1440, got " +
                                   std::to_string(p->max_minutes),
                               tag);
            }
            if (p->allowed_overtime_minutes < 0) {
                return invalid("daily hour limit allowed_overtime_minutes must not be negative",
                               tag);
            }
            if (p->allowed_overtime_minutes > kMinutesPerDay - p->max_minutes) {
                return invalid(
                    "daily hour limit plus allowed overtime exceeds the 1440 minutes "
                    "of a day",
                    tag);
            }
            return Status{};
        }
        case ConstraintType::Turnaround: {
            const auto* p = std::get_if<TurnaroundParams>(&params);
            if (p == nullptr) {
                return wrong_params(type, tag);
            }
            if (p->min_rest_minutes <= 0 || p->min_rest_minutes > kMinutesPerDay) {
                return invalid("turnaround min_rest_minutes must be in 1..1440, got " +
                                   std::to_string(p->min_rest_minutes),
                               tag);
            }
            return Status{};
        }
        case ConstraintType::ActorIdleTime: {
            const auto* p = std::get_if<ActorIdleTimeParams>(&params);
            if (p == nullptr) {
                return wrong_params(type, tag);
            }
            if (!p->count_hold_days && !p->count_idle_hours) {
                return invalid("actor idle time must count hold days, idle hours or both", tag);
            }
            return Status{};
        }
        case ConstraintType::ContractWindow:
        case ConstraintType::FixedDateAndLocks:
        case ConstraintType::Dependencies:
        case ConstraintType::DaylightWindow:
        case ConstraintType::PermitRestrictions:
        case ConstraintType::EquipmentCapacity:
        case ConstraintType::CompanyMoves:
        case ConstraintType::Overtime:
        case ConstraintType::PreferredDates:
        case ConstraintType::LocationGrouping:
        case ConstraintType::ScheduleDisruption:
            if (!std::holds_alternative<NoParams>(params)) {
                return invalid("constraint type " + std::string(constraint_type_name(type)) +
                                   " takes no parameters",
                               tag);
            }
            return Status{};
    }
    return invalid("unknown constraint type", tag);
}

}  // namespace

std::string_view constraint_type_name(ConstraintType type) noexcept {
    switch (type) {
        case ConstraintType::Availability:
            return "AVAILABILITY";
        case ConstraintType::ContractWindow:
            return "CONTRACT_WINDOW";
        case ConstraintType::FixedDateAndLocks:
            return "FIXED_DATE_AND_LOCKS";
        case ConstraintType::DailyHourLimit:
            return "DAILY_HOUR_LIMIT";
        case ConstraintType::Turnaround:
            return "TURNAROUND";
        case ConstraintType::Dependencies:
            return "DEPENDENCIES";
        case ConstraintType::DaylightWindow:
            return "DAYLIGHT_WINDOW";
        case ConstraintType::PermitRestrictions:
            return "PERMIT_RESTRICTIONS";
        case ConstraintType::EquipmentCapacity:
            return "EQUIPMENT_CAPACITY";
        case ConstraintType::ActorIdleTime:
            return "ACTOR_IDLE_TIME";
        case ConstraintType::CompanyMoves:
            return "COMPANY_MOVES";
        case ConstraintType::Overtime:
            return "OVERTIME";
        case ConstraintType::PreferredDates:
            return "PREFERRED_DATES";
        case ConstraintType::LocationGrouping:
            return "LOCATION_GROUPING";
        case ConstraintType::ScheduleDisruption:
            return "SCHEDULE_DISRUPTION";
    }
    return "UNKNOWN";
}

std::string_view strength_name(Strength strength) noexcept {
    switch (strength) {
        case Strength::Hard:
            return "HARD";
        case Strength::Soft:
            return "SOFT";
    }
    return "UNKNOWN";
}

bool is_known_type(ConstraintType type) noexcept {
    return static_cast<std::uint8_t>(type) < static_cast<std::uint8_t>(kConstraintTypeCount);
}

StrengthPolicy strength_policy(ConstraintType type) noexcept {
    switch (type) {
        case ConstraintType::Availability:
        case ConstraintType::ContractWindow:
        case ConstraintType::FixedDateAndLocks:
        case ConstraintType::DailyHourLimit:
        case ConstraintType::Turnaround:
        case ConstraintType::Dependencies:
        case ConstraintType::DaylightWindow:
        case ConstraintType::PermitRestrictions:
        case ConstraintType::EquipmentCapacity:
            return StrengthPolicy::HardOnly;
        case ConstraintType::ActorIdleTime:
        case ConstraintType::CompanyMoves:
        case ConstraintType::Overtime:
        case ConstraintType::PreferredDates:
        case ConstraintType::LocationGrouping:
        case ConstraintType::ScheduleDisruption:
            return StrengthPolicy::SoftOnly;
    }
    return StrengthPolicy::HardOnly;
}

bool allows_strength(ConstraintType type, Strength strength) noexcept {
    if (!is_known_type(type)) {
        return false;
    }
    switch (strength_policy(type)) {
        case StrengthPolicy::HardOnly:
            return strength == Strength::Hard;
        case StrengthPolicy::SoftOnly:
            return strength == Strength::Soft;
        case StrengthPolicy::Either:
            return true;
    }
    return false;
}

Status validate_tag(std::string_view tag, std::string_view what) noexcept {
    const auto fail = [&](std::string message) {
        return Status::error(StatusCode::InvalidArgument,
                             std::string(what) + " tag " + std::move(message),
                             std::string(what) + " tag '" + std::string(tag) + "'");
    };
    if (tag.empty()) {
        return fail("must not be empty");
    }
    if (tag.size() > kMaxTagLength) {
        return fail("is longer than 64 characters");
    }
    const auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    if (!alnum(tag.front())) {
        return fail("must start with a letter or digit");
    }
    const bool all_ok = std::all_of(tag.begin(), tag.end(), [&](char c) {
        return alnum(c) || c == '_' || c == '.' || c == ':' || c == '-';
    });
    if (!all_ok) {
        return fail("may only contain letters, digits and _ . : -");
    }
    return Status{};
}

ConstraintParams default_params(ConstraintType type) {
    switch (type) {
        case ConstraintType::Availability:
            return AvailabilityParams{};
        case ConstraintType::DailyHourLimit:
            return DailyHourLimitParams{};
        case ConstraintType::Turnaround:
            return TurnaroundParams{};
        case ConstraintType::ActorIdleTime:
            return ActorIdleTimeParams{};
        default:
            return NoParams{};
    }
}

ConstraintSpec::ConstraintSpec(Spec spec)
    : type_(spec.type),
      strength_(spec.strength),
      params_(std::move(spec.params)),
      weight_(spec.weight),
      rank_(spec.rank),
      tag_(std::move(spec.tag)) {}

Result<ConstraintSpec> ConstraintSpec::create(Spec spec) noexcept {
    if (Status tag = validate_tag(spec.tag, "constraint"); !tag.ok()) {
        return tag;
    }
    if (!is_known_type(spec.type)) {
        return invalid("unknown constraint type", spec.tag);
    }
    if (spec.strength != Strength::Hard && spec.strength != Strength::Soft) {
        return invalid("unknown strength", spec.tag);
    }
    if (!allows_strength(spec.type, spec.strength)) {
        return invalid(std::string(constraint_type_name(spec.type)) + " cannot be " +
                           (spec.strength == Strength::Hard ? "hard" : "soft") + "; it is " +
                           (spec.strength == Strength::Hard ? "soft only" : "hard only"),
                       spec.tag);
    }
    if (Status params = check_params(spec.type, spec.params, spec.tag); !params.ok()) {
        return params;
    }
    if (spec.strength == Strength::Hard) {
        if (spec.weight != 0) {
            return invalid("a hard constraint has no weight; weight must be 0, got " +
                               std::to_string(spec.weight),
                           spec.tag);
        }
        if (spec.rank.has_value()) {
            return invalid("a hard constraint has no rank", spec.tag);
        }
    } else {
        if (spec.weight < 1 || spec.weight > kMaxWeight) {
            return invalid("a soft constraint weight must be in 1.." + std::to_string(kMaxWeight) +
                               ", got " + std::to_string(spec.weight),
                           spec.tag);
        }
        if (spec.rank.has_value() && *spec.rank < 0) {
            return invalid("rank must not be negative, got " + std::to_string(*spec.rank),
                           spec.tag);
        }
    }
    return ConstraintSpec{std::move(spec)};
}

Status ConstraintSet::add(ConstraintSpec spec) {
    if (find(spec.tag()) != nullptr) {
        return Status::error(StatusCode::AlreadyExists, "constraint tag is already in the set",
                             "constraint '" + spec.tag() + "'");
    }
    constraints_.push_back(std::move(spec));
    return Status{};
}

const ConstraintSpec* ConstraintSet::find(std::string_view tag) const noexcept {
    for (const ConstraintSpec& c : constraints_) {
        if (c.tag() == tag) {
            return &c;
        }
    }
    return nullptr;
}

}  // namespace cuecut::engine
