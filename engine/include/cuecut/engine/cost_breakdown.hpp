#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/money.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// What a monetary line pays for.
//
// The numeric values are stable (they fix the order of per-component totals and of diffs): add
// new components at the end.
enum class CostComponent : std::uint8_t {
    ActorWorking = 0,    // an actor's pay for a day they work
    ActorHold = 1,       // an actor's hold pay for a day in a gap, not worked
    ActorPickupFee = 2,  // the fee for picking an actor up again after a release
    Location = 3,        // a location's fee
    CompanyMove = 4,     // moving the whole company between locations
    Overtime = 5,        // overtime on a working day
};

inline constexpr std::array<CostComponent, 6> kCostComponents{
    CostComponent::ActorWorking, CostComponent::ActorHold,   CostComponent::ActorPickupFee,
    CostComponent::Location,     CostComponent::CompanyMove, CostComponent::Overtime,
};

// Stable upper-snake name, e.g. "ACTOR_HOLD". "UNKNOWN" for a value outside the enum.
[[nodiscard]] std::string_view component_name(CostComponent component) noexcept;

// What `CostBreakdown::add_line` takes.
struct CostLineSpec {
    CostComponent component;
    // External id of the resource the amount is charged for: the actor for the three actor
    // components and for overtime, the location for Location, and the location the company
    // moves TO for CompanyMove. Not empty. The breakdown does not know the instance, so it
    // does not check that the id exists.
    std::string resource_id;
    // The days the amount covers, half-open and not empty. One day is [d, d + 1).
    DayRange days;
    // May be negative (a credit, or a line of a subtracted breakdown).
    Money amount;
    // What this line is, in plain language, for a person reading the breakdown. Free text; may
    // be empty.
    std::string note;
};

// One priced line. It cannot be built outside a CostBreakdown: the only way in is
// `CostBreakdown::add_line`, which checks it, so every CostLine you hold is valid and is in its
// breakdown's currency.
class CostLine {
public:
    [[nodiscard]] CostComponent component() const noexcept { return component_; }
    [[nodiscard]] const std::string& resource_id() const noexcept { return resource_id_; }
    [[nodiscard]] const DayRange& days() const noexcept { return days_; }
    [[nodiscard]] const Money& amount() const noexcept { return amount_; }
    [[nodiscard]] const std::string& note() const noexcept { return note_; }

    friend bool operator==(const CostLine&, const CostLine&) noexcept = default;

private:
    friend class CostBreakdown;
    explicit CostLine(CostLineSpec spec)
        : component_(spec.component),
          resource_id_(std::move(spec.resource_id)),
          days_(spec.days),
          amount_(spec.amount),
          note_(std::move(spec.note)) {}

    CostComponent component_;
    std::string resource_id_;
    DayRange days_;
    Money amount_;
    std::string note_;
};

struct ComponentTotal {
    CostComponent component;
    Money amount;

    friend bool operator==(const ComponentTotal&, const ComponentTotal&) noexcept = default;
};

struct ResourceTotal {
    std::string resource_id;
    Money amount;

    friend bool operator==(const ResourceTotal&, const ResourceTotal&) noexcept = default;
};

// The monetary cost of a schedule, as lines.
//
// ONLY money. Preference penalties are unitless points from soft constraints, they are not
// `Money`, and they live in their own structure. Nothing here takes or returns them and no
// function sums them in, so a monetary total can never contain a penalty (and the type system
// would not allow it).
//
// A breakdown has ONE currency, fixed at construction; a line in another currency is rejected,
// never converted. Totals are computed on demand, by `add` from money.hpp (the only way money
// is added here), so an overflow is an error and never a wrapped number. Lines are kept in the
// order they were added.
class CostBreakdown {
public:
    // An empty breakdown in `currency`.
    explicit CostBreakdown(Currency currency) noexcept : currency_(currency) {}

    [[nodiscard]] const Currency& currency() const noexcept { return currency_; }
    [[nodiscard]] const std::vector<CostLine>& lines() const noexcept { return lines_; }
    [[nodiscard]] bool empty() const noexcept { return lines_.empty(); }

    // Adds a line. InvalidArgument, leaving the breakdown unchanged, when the amount is not in
    // this breakdown's currency, the resource id is empty, the day range is empty, or the
    // component is not an enumerator.
    [[nodiscard]] Status add_line(CostLineSpec spec) noexcept;

    // Sum of every line; zero (in the currency) for an empty breakdown. InvalidArgument on
    // overflow.
    [[nodiscard]] Result<Money> total() const noexcept;

    // Sum of the lines of one component or of one resource; zero when there are none.
    // `total_for` is InvalidArgument for a value outside the enum.
    [[nodiscard]] Result<Money> total_for(CostComponent component) const noexcept;
    [[nodiscard]] Result<Money> total_for_resource(std::string_view resource_id) const noexcept;

    // One entry per component that has at least one line (even if its lines sum to zero), in
    // enumerator order. Their amounts add up to `total()`.
    [[nodiscard]] Result<std::vector<ComponentTotal>> component_totals() const noexcept;

    // One entry per resource that has at least one line, sorted by resource id (byte order).
    // Their amounts add up to `total()`.
    [[nodiscard]] Result<std::vector<ResourceTotal>> resource_totals() const noexcept;

private:
    Currency currency_;
    std::vector<CostLine> lines_;
};

// All lines of `a` then all lines of `b`. total(add(a, b)) = total(a) + total(b), per component
// and per resource too. InvalidArgument when the currencies differ.
[[nodiscard]] Result<CostBreakdown> add(const CostBreakdown& a, const CostBreakdown& b) noexcept;

// The lines of `a`, then the lines of `b` with their amounts negated (same component, resource,
// days and note: they are credits). total(subtract(a, b)) = total(a) - total(b), per component
// and per resource too. InvalidArgument when the currencies differ or a negation overflows.
[[nodiscard]] Result<CostBreakdown> subtract(const CostBreakdown& a,
                                             const CostBreakdown& b) noexcept;

// How one component's total moved. delta = after - before.
struct ComponentDelta {
    CostComponent component;
    Money before;
    Money after;
    Money delta;

    friend bool operator==(const ComponentDelta&, const ComponentDelta&) noexcept = default;
};

// How one resource's total moved. delta = after - before.
struct ResourceDelta {
    std::string resource_id;
    Money before;
    Money after;
    Money delta;

    friend bool operator==(const ResourceDelta&, const ResourceDelta&) noexcept = default;
};

// What changed between two breakdowns, for explaining why one schedule costs more than another.
// Only components and resources whose totals differ are listed, components in enumerator order
// and resources by id. `total_delta` = after_total - before_total.
struct CostDiff {
    Money before_total;
    Money after_total;
    Money total_delta;
    std::vector<ComponentDelta> components;
    std::vector<ResourceDelta> resources;

    friend bool operator==(const CostDiff&, const CostDiff&) noexcept = default;
};

// Compares `before` with `after`. InvalidArgument when the currencies differ or a total or a
// difference overflows.
[[nodiscard]] Result<CostDiff> diff(const CostBreakdown& before,
                                    const CostBreakdown& after) noexcept;

}  // namespace cuecut::engine
