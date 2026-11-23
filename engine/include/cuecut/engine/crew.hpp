#pragma once

#include <string>
#include <vector>

#include "cuecut/engine/day_interval.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// STUB. Release 2 backlog: crew scheduling (crew calls, crew availability as a
// scheduling constraint, crew cost).
// The MVP scheduler ignores crew entirely. This type only holds and validates
// data so importers and the API have somewhere to put it. There is deliberately
// no is_available() or any other query: what an empty or missing availability
// means is a Release 2 decision.
//
// Days are project-relative (DayIdx). Availability is stored normalized
// (sorted, merged, non-overlapping).
class Crew {
public:
    struct Spec {
        std::string external_id;
        std::vector<DayInterval> availability;  // any order, may overlap; normalized by create()
        std::string rate_card_ref;              // resolved later by the cost model; empty = none
    };

    // InvalidArgument when the id is empty or an availability range is invalid.
    [[nodiscard]] static Result<Crew> create(Spec spec) noexcept;

    [[nodiscard]] const std::string& external_id() const noexcept { return external_id_; }
    [[nodiscard]] const std::vector<DayInterval>& availability() const noexcept {
        return availability_;
    }
    [[nodiscard]] const std::string& rate_card_ref() const noexcept { return rate_card_ref_; }

private:
    Crew(Spec spec, std::vector<DayInterval> availability);

    std::string external_id_;
    std::vector<DayInterval> availability_;
    std::string rate_card_ref_;
};

}  // namespace cuecut::engine
