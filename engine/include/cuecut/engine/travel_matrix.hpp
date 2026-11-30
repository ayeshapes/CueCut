#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// What it takes to go from one location to another: how long, and what it costs.
//
// There is no default TravelLeg: a cost always has a currency (money.hpp), and a leg
// that did not say which would be a free trip in no currency at all.
struct TravelLeg {
    std::int32_t duration_minutes;  // >= 0
    Money cost;                     // >= 0, in the matrix's currency

    friend constexpr bool operator==(const TravelLeg&, const TravelLeg&) noexcept = default;
};

// An ordered pair of locations whose travel was never stated.
struct MissingPair {
    LocationIdx from;
    LocationIdx to;

    friend constexpr bool operator==(const MissingPair&, const MissingPair&) noexcept = default;
};

// Travel time and cost between every ordered pair of locations 0..count-1.
//
// Travel is directional: from A to B may differ from B to A (a one-way road, a
// ferry). `set` states one direction; `set_symmetric` states both at once.
// A pair that nobody stated is MISSING: it is not zero, `leg` fails for it and
// `missing_pairs` lists it, so a gap in the input can never turn into free,
// instant travel (docs/specs/errors.md rule 4).
//
// The one exception is a location to itself: that is always {0 minutes, 0
// cost}, never missing, and cannot be given another value.
//
// A matrix has ONE currency, fixed when it is created: every cost in it is in that
// currency, so costs can be added along a route without conversion. Stating a leg in
// another currency is rejected, never converted.
//
// Mutators are not thread-safe; build the matrix, then share it read-only.
class TravelMatrix {
public:
    // A matrix over locations 0..location_count-1 with every pair missing,
    // except self travel (zero in `currency`). InvalidArgument when location_count
    // is negative. Zero locations is valid (and trivially complete).
    [[nodiscard]] static Result<TravelMatrix> create(std::int32_t location_count,
                                                     Currency currency) noexcept;

    [[nodiscard]] std::int32_t location_count() const noexcept { return location_count_; }
    [[nodiscard]] const Currency& currency() const noexcept { return currency_; }

    // States the travel from `from` to `to`, replacing any earlier value for
    // that pair only (the opposite direction is untouched).
    //
    // InvalidArgument, leaving the matrix unchanged, when `from` or `to` is not
    // a location of this matrix, when duration or cost is negative, when the cost
    // is not in the matrix's currency, or when `from == to` and the leg is not zero (a location to
    // itself costs nothing; stating that zero is accepted and changes nothing).
    [[nodiscard]] Status set(LocationIdx from, LocationIdx to, TravelLeg leg) noexcept;

    // States both directions with the same leg: from->to and to->from. Replaces
    // earlier values of both pairs. Same errors as `set`, and all-or-nothing:
    // on error neither direction changes. A later `set` can still make one
    // direction differ.
    [[nodiscard]] Status set_symmetric(LocationIdx a, LocationIdx b, TravelLeg leg) noexcept;

    // The stated leg from `from` to `to`; zero for `from == to`.
    // InvalidArgument when either index is not a location of this matrix,
    // NotFound when the pair is missing.
    [[nodiscard]] Result<TravelLeg> leg(LocationIdx from, LocationIdx to) const noexcept;

    // True when `from` and `to` are locations of this matrix and the pair is
    // stated (always true for `from == to`). False for an invalid index.
    [[nodiscard]] bool has_leg(LocationIdx from, LocationIdx to) const noexcept;

    // Every ordered pair (from != to) that was never stated, sorted by `from`
    // then `to`: a deterministic order, independent of the order of `set` calls.
    // Empty when the matrix is complete.
    [[nodiscard]] std::vector<MissingPair> missing_pairs() const;

    // True when no pair is missing.
    [[nodiscard]] bool is_complete() const noexcept;

private:
    TravelMatrix(std::int32_t location_count, Currency currency);

    [[nodiscard]] bool in_range(LocationIdx idx) const noexcept;
    // Row-major position of a pair. Precondition: both in range.
    [[nodiscard]] std::size_t slot(LocationIdx from, LocationIdx to) const noexcept;

    std::int32_t location_count_;
    Currency currency_;
    // count x count, row-major; nullopt = missing. The diagonal is always zero legs.
    std::vector<std::optional<TravelLeg>> legs_;
};

}  // namespace cuecut::engine
