#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>

namespace cuecut::engine {

// Strongly typed dense index. Each Tag gives a distinct type, so a SceneIdx
// can never be passed where an ActorIdx is expected: there is no implicit
// conversion between tags, from or to integers, and comparisons exist only
// within one tag.
//
// A valid index is >= 0 and is the position in a vector. A default-constructed
// index is invalid (-1).
template <typename Tag>
class Idx {
public:
    using ValueType = std::int32_t;

    constexpr Idx() noexcept = default;
    constexpr explicit Idx(ValueType value) noexcept : value_(value) {}

    [[nodiscard]] constexpr ValueType value() const noexcept { return value_; }
    [[nodiscard]] constexpr bool valid() const noexcept { return value_ >= 0; }

    // Position for indexing a std::vector. Precondition: valid().
    [[nodiscard]] constexpr std::size_t index() const noexcept {
        return static_cast<std::size_t>(value_);
    }

    friend constexpr bool operator==(Idx, Idx) noexcept = default;
    friend constexpr std::strong_ordering operator<=>(Idx, Idx) noexcept = default;

private:
    ValueType value_ = -1;
};

struct SceneTag;
struct ActorTag;
struct LocationTag;
struct CrewTag;
struct EquipmentTag;
struct DayTag;

using SceneIdx = Idx<SceneTag>;
using ActorIdx = Idx<ActorTag>;
using LocationIdx = Idx<LocationTag>;
using CrewIdx = Idx<CrewTag>;
using EquipmentIdx = Idx<EquipmentTag>;

// Calendar days since the project start: day 0 is the start date, which is also
// the position in the schedule's day vector (ADR 0002, ADR 0003).
using DayIdx = Idx<DayTag>;

// Hash for any Idx, for std::unordered_map<SceneIdx, T, IdxHash>. Lookup only:
// never let the iteration order of such a map decide a result (ADR 0004).
struct IdxHash {
    template <typename Tag>
    [[nodiscard]] std::size_t operator()(Idx<Tag> idx) const noexcept {
        return static_cast<std::size_t>(idx.value());
    }
};

}  // namespace cuecut::engine
