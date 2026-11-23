#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cuecut/engine/day_interval.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// STUB. Release 2 backlog: equipment scheduling (equipment availability and
// capacity as scheduling constraints, equipment cost).
// The MVP scheduler ignores equipment entirely. This type only holds and
// validates data. There is deliberately no is_available() and no capacity
// accounting: what an empty or missing availability means, and how capacity is
// consumed, are Release 2 decisions.
//
// Days are project-relative (DayIdx). Availability is stored normalized
// (sorted, merged, non-overlapping).
class Equipment {
public:
    struct Spec {
        std::string external_id;
        std::vector<DayInterval> availability;  // any order, may overlap; normalized by create()
        std::string rate_card_ref;              // resolved later by the cost model; empty = none
        // How many units exist (for example 2 identical cameras). At least 1.
        std::int32_t capacity = 1;
    };

    // InvalidArgument when the id is empty, an availability range is invalid or
    // the capacity is below 1.
    [[nodiscard]] static Result<Equipment> create(Spec spec) noexcept;

    [[nodiscard]] const std::string& external_id() const noexcept { return external_id_; }
    [[nodiscard]] const std::vector<DayInterval>& availability() const noexcept {
        return availability_;
    }
    [[nodiscard]] const std::string& rate_card_ref() const noexcept { return rate_card_ref_; }
    [[nodiscard]] std::int32_t capacity() const noexcept { return capacity_; }

private:
    Equipment(Spec spec, std::vector<DayInterval> availability);

    std::string external_id_;
    std::vector<DayInterval> availability_;
    std::string rate_card_ref_;
    std::int32_t capacity_;
};

}  // namespace cuecut::engine
