#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// Whether an actor may be dropped from the schedule and picked up again later
// (paying a pickup fee), instead of being held for every day in between.
struct DropAndPickupPolicy {
    bool allowed = false;
    // Reference to the pickup fee, resolved later by the cost model. Empty = none.
    std::string pickup_fee_ref;
};

// An actor and when they can work. Days are project-relative (DayIdx).
//
// Availability is a list of day ranges that is always normalized: sorted,
// merged and non-overlapping. An EMPTY availability list means the actor is
// never available: availability must be stated, not assumed. (Scene date
// restrictions behave the other way round: no permitted ranges means any day.)
//
// Contract days are inclusive at both ends: the contract start day and the
// contract stop day are both within the contract. A missing start or stop
// leaves that side open; with neither, the actor has no contract limit.
// Availability and contract are separate questions: callers combine them.
class Actor {
public:
    struct Spec {
        std::string external_id;
        std::vector<DayRange> availability;  // any order, may overlap; normalized by create()
        std::optional<DayIdx> contract_start;
        std::optional<DayIdx> contract_stop;
        std::string rate_card_ref;  // resolved later by the cost model; empty = unresolved
        DropAndPickupPolicy drop_and_pickup;
        std::string name;  // display name, free text, may be empty
    };

    // InvalidArgument when the id is empty, a contract day is not a valid day,
    // the contract stops before it starts, or an availability range is invalid.
    [[nodiscard]] static Result<Actor> create(Spec spec) noexcept;

    [[nodiscard]] const std::string& external_id() const noexcept { return external_id_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    // Normalized: sorted by start, merged, no empty or overlapping ranges.
    [[nodiscard]] const std::vector<DayRange>& availability() const noexcept {
        return availability_;
    }
    [[nodiscard]] const std::optional<DayIdx>& contract_start() const noexcept {
        return contract_start_;
    }
    [[nodiscard]] const std::optional<DayIdx>& contract_stop() const noexcept {
        return contract_stop_;
    }
    [[nodiscard]] const std::string& rate_card_ref() const noexcept { return rate_card_ref_; }
    [[nodiscard]] const DropAndPickupPolicy& drop_and_pickup() const noexcept {
        return drop_and_pickup_;
    }

    // True when `day` lies in the availability. An invalid day is never available.
    [[nodiscard]] bool is_available(DayIdx day) const noexcept;

    // True when `day` is on or after the contract start and on or before the
    // contract stop (each only if set). An invalid day is never within contract.
    [[nodiscard]] bool is_within_contract(DayIdx day) const noexcept;

    // The first available day on or after `day` (`day` itself when available),
    // or nothing when there is none. Nothing for an invalid `day`.
    [[nodiscard]] std::optional<DayIdx> next_available_day(DayIdx day) const noexcept;

private:
    Actor(Spec spec, std::vector<DayRange> availability);

    std::string external_id_;
    std::vector<DayRange> availability_;
    std::optional<DayIdx> contract_start_;
    std::optional<DayIdx> contract_stop_;
    std::string rate_card_ref_;
    DropAndPickupPolicy drop_and_pickup_;
    std::string name_;
};

}  // namespace cuecut::engine
