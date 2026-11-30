#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// A lock pins part of a schedule so the optimizer may not move it. Each kind has a target (what
// is pinned) and a value (what it is pinned to):
//
//   kind      target                value
//   Scene     SceneIdx              DayIdx          the scene is shot on that day
//   Day       DayIdx                vector<SceneIdx> the day holds exactly these scenes (any
//                                                   order; empty = no shooting that day)
//   Location  DayIdx                LocationIdx     the unit is at that location that day
//   Actor     ActorIdx              DayIdx          the actor works that day
//   Time      SceneIdx              Interval    the scene's time slot lies inside the window
//                                                   (non-empty, within one day)
//   Sequence  SceneIdx              int32           the scene is at that 0-based position in
//                                                   its day
//   Schedule  string (baseline ref) DayIdx          everything before this day (days
//                                                   [0, value)) is frozen as in the baseline
//
// Locks are hard by nature: they become the FixedDateAndLocks hard constraint. They carry a tag,
// like constraints, to trace conflicts.
enum class LockKind : std::uint8_t { Scene = 0, Day, Location, Actor, Time, Sequence, Schedule };

[[nodiscard]] std::string_view lock_kind_name(LockKind kind) noexcept;  // "SCENE", ...

using LockTarget = std::variant<SceneIdx, DayIdx, ActorIdx, std::string>;
using LockValue = std::variant<DayIdx, std::vector<SceneIdx>, LocationIdx, Interval, std::int32_t>;

class LockSpec {
public:
    struct Spec {
        LockKind kind = LockKind::Scene;
        LockTarget target;
        LockValue value;
        std::string tag;
    };

    // InvalidArgument when the tag is malformed, the kind is unknown, the target or value is not
    // the type the kind needs, an index is not valid() (negative), a day lock lists a scene twice
    // or an invalid scene, a time window is invalid or empty, a sequence position is negative, a
    // schedule lock has an empty baseline ref or freezes no day (value < 1).
    [[nodiscard]] static Result<LockSpec> create(Spec spec) noexcept;

    [[nodiscard]] LockKind kind() const noexcept { return kind_; }
    [[nodiscard]] const LockTarget& target() const noexcept { return target_; }
    [[nodiscard]] const LockValue& value() const noexcept { return value_; }
    [[nodiscard]] const std::string& tag() const noexcept { return tag_; }

private:
    explicit LockSpec(Spec spec);

    LockKind kind_;
    LockTarget target_;
    LockValue value_;
    std::string tag_;
};

}  // namespace cuecut::engine
