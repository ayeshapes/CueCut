#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// Every constraint type of the Technical Proposal: 5.1 (hard) then 5.2 (soft).
// The numeric values are not persisted; the stable names are `constraint_type_name`.
enum class ConstraintType : std::uint8_t {
    // 5.1 Hard constraints.
    Availability = 0,    // actor / location / resource availability: day in the availability bitset
    ContractWindow,      // contract start and stop: day within the contract interval
    FixedDateAndLocks,   // fixed scene date, locked day, time lock: equality or window test
    DailyHourLimit,      // scene time + setup + moves + meals within the day limit plus overtime
    Turnaround,          // gap between an actor's wrap and next call is at least the minimum rest
    Dependencies,        // predecessor on an earlier day or earlier slot
    DaylightWindow,      // scene slot inside the permissible window for that date
    PermitRestrictions,  // location used only on permitted dates and hours
    EquipmentCapacity,   // concurrent demand does not exceed supply
    // 5.2 Soft constraints (penalty function, weight, optional rank).
    ActorIdleTime,  // hold days and idle hours
    CompanyMoves,
    Overtime,
    PreferredDates,
    LocationGrouping,    // location grouping and unnecessary location splits
    ScheduleDisruption,  // disruption relative to a baseline
};

inline constexpr std::int32_t kConstraintTypeCount = 15;

// How a constraint is enforced: a hard constraint must hold, a soft one is a penalty.
enum class Strength : std::uint8_t { Hard = 0, Soft = 1 };

// Which strengths a type may be given.
enum class StrengthPolicy : std::uint8_t { HardOnly, SoftOnly, Either };

// Stable upper-snake name, e.g. "DAILY_HOUR_LIMIT"; "UNKNOWN" for values outside the enum.
[[nodiscard]] std::string_view constraint_type_name(ConstraintType type) noexcept;
[[nodiscard]] std::string_view strength_name(Strength strength) noexcept;

// What a type allows. Every 5.1 type is HardOnly and every 5.2 type is SoftOnly (see
// docs/specs/constraints.md); the table is the one place to change that.
// Values outside the enum are HardOnly (the stricter reading).
[[nodiscard]] StrengthPolicy strength_policy(ConstraintType type) noexcept;
[[nodiscard]] bool allows_strength(ConstraintType type, Strength strength) noexcept;
// True for a defined type.
[[nodiscard]] bool is_known_type(ConstraintType type) noexcept;

// Tags: 1..64 characters from [A-Za-z0-9_.:-], starting with a letter or digit. `what` names
// the thing being tagged for the message ("constraint", "lock"). InvalidArgument otherwise.
inline constexpr std::size_t kMaxTagLength = 64;
[[nodiscard]] Status validate_tag(std::string_view tag, std::string_view what) noexcept;

// ---- Parameter bag -------------------------------------------------------------------------
// A closed variant: one struct per parameterised type. Types without parameters use NoParams.

struct NoParams {
    friend constexpr bool operator==(const NoParams&, const NoParams&) noexcept = default;
};

enum class ResourceKind : std::uint8_t { Actor = 0, Location, Crew, Equipment };

// Availability: which kind of thing the constraint covers. One constraint per kind.
struct AvailabilityParams {
    ResourceKind kind = ResourceKind::Actor;
    friend constexpr bool operator==(const AvailabilityParams&,
                                     const AvailabilityParams&) noexcept = default;
};

// DailyHourLimit: shooting day length. 0 < max_minutes <= 1440, overtime >= 0, and
// max_minutes + allowed_overtime_minutes <= 1440 (a day has no more minutes).
struct DailyHourLimitParams {
    std::int32_t max_minutes = 0;
    std::int32_t allowed_overtime_minutes = 0;
    friend constexpr bool operator==(const DailyHourLimitParams&,
                                     const DailyHourLimitParams&) noexcept = default;
};

// Turnaround: minimum rest between an actor's wrap and next call. 0 < min_rest_minutes <= 1440.
struct TurnaroundParams {
    std::int32_t min_rest_minutes = 0;
    friend constexpr bool operator==(const TurnaroundParams&,
                                     const TurnaroundParams&) noexcept = default;
};

// ActorIdleTime: what counts as idle. At least one must be set.
struct ActorIdleTimeParams {
    bool count_hold_days = true;
    bool count_idle_hours = true;
    friend constexpr bool operator==(const ActorIdleTimeParams&,
                                     const ActorIdleTimeParams&) noexcept = default;
};

using ConstraintParams = std::variant<NoParams, AvailabilityParams, DailyHourLimitParams,
                                      TurnaroundParams, ActorIdleTimeParams>;

// The parameters a type takes, with their defaults where a default is meaningful: NoParams for
// types without parameters. DailyHourLimit and Turnaround have no sensible default, so theirs
// are zero and fail validation until filled in.
[[nodiscard]] ConstraintParams default_params(ConstraintType type);

// Largest soft weight. Keeps weight * penalty inside int64 for any realistic penalty.
inline constexpr std::int32_t kMaxWeight = 1'000'000;

// One constraint of a scheduling problem: its type, whether it is hard or soft, its typed
// parameters, and for soft ones a weight and optional rank.
//
//   hard: weight must be 0 and rank absent (they have no meaning).
//   soft: 1 <= weight <= kMaxWeight; rank, if present, >= 0 (lower rank = more important;
//         how ranks and weights combine is the objective's business, a later ticket).
//   tag:  unique stable id; conflicts are reported by tag.
class ConstraintSpec {
public:
    struct Spec {
        ConstraintType type = ConstraintType::Availability;
        Strength strength = Strength::Hard;
        ConstraintParams params;  // must match the type, see default_params()
        std::int32_t weight = 0;
        std::optional<std::int32_t> rank;
        std::string tag;
    };

    // InvalidArgument when the tag is malformed, the type is unknown, the type does not allow
    // the strength, the parameters are the wrong kind for the type or have invalid values, or
    // weight/rank break the rules above. The message names the field and the context the tag.
    [[nodiscard]] static Result<ConstraintSpec> create(Spec spec) noexcept;

    [[nodiscard]] ConstraintType type() const noexcept { return type_; }
    [[nodiscard]] Strength strength() const noexcept { return strength_; }
    [[nodiscard]] bool is_hard() const noexcept { return strength_ == Strength::Hard; }
    [[nodiscard]] const ConstraintParams& params() const noexcept { return params_; }
    [[nodiscard]] std::int32_t weight() const noexcept { return weight_; }
    [[nodiscard]] const std::optional<std::int32_t>& rank() const noexcept { return rank_; }
    [[nodiscard]] const std::string& tag() const noexcept { return tag_; }

    // The parameters as one struct type; nullptr when the type has a different kind.
    template <typename P>
    [[nodiscard]] const P* params_as() const noexcept {
        return std::get_if<P>(&params_);
    }

private:
    explicit ConstraintSpec(Spec spec);

    ConstraintType type_;
    Strength strength_;
    ConstraintParams params_;
    std::int32_t weight_;
    std::optional<std::int32_t> rank_;
    std::string tag_;
};

// Constraints in insertion order, with unique tags.
class ConstraintSet {
public:
    // AlreadyExists when a constraint with the same tag is in the set; the set is unchanged.
    [[nodiscard]] Status add(ConstraintSpec spec);

    // The constraint with this tag, or nullptr.
    [[nodiscard]] const ConstraintSpec* find(std::string_view tag) const noexcept;

    [[nodiscard]] const std::vector<ConstraintSpec>& constraints() const noexcept {
        return constraints_;
    }
    [[nodiscard]] std::size_t size() const noexcept { return constraints_.size(); }

private:
    std::vector<ConstraintSpec> constraints_;
};

}  // namespace cuecut::engine
