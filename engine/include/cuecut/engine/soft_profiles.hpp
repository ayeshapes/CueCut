#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/soft_constraint.hpp"

namespace cuecut::engine {

// ---- Rank-to-weight conversion ---------------------------------------------------------------
//
// The user ranks the n soft constraints they care about; rank 1 is the most important. Ranks
// must be in 1..n; ties are allowed and gaps are allowed (1, 1, 3 is fine).
//
//     weight(r) = (n - r + 1) * kRankWeightStep        (integers only, kRankWeightStep = 100)
//
// Examples: n = 3, ranks 1,2,3 -> 300,200,100.  Ranks 1,1,3 -> 300,300,100.  n = 1, rank 1 -> 100.
// The most important constraint weighs n times the least important one. The largest weight is
// n * 100, so n is limited to kMaxRankedConstraints = kMaxWeight / 100 and the result is always
// a valid soft weight (1..kMaxWeight). A constraint that is not ranked is not applied (weight 0).
inline constexpr std::int32_t kRankWeightStep = 100;
inline constexpr std::int32_t kMaxRankedConstraints = kMaxWeight / kRankWeightStep;

// One weight per rank, same order. InvalidArgument for a rank outside 1..n or n above the limit.
[[nodiscard]] Result<std::vector<std::int32_t>> ranks_to_weights(
    const std::vector<std::int32_t>& ranks) noexcept;

// ---- Weights and profiles --------------------------------------------------------------------

// One weight per soft kind. 0 = not applied, otherwise 1..kMaxWeight.
struct SoftWeights {
    std::int32_t shooting_days = 0;
    std::int32_t location_grouping = 0;
    std::int32_t actor_idle_gaps = 0;
    std::int32_t preferred_dates = 0;
    std::int32_t schedule_disruption = 0;

    [[nodiscard]] std::int32_t weight_of(SoftKind kind) const noexcept;

    friend constexpr bool operator==(const SoftWeights&, const SoftWeights&) noexcept = default;
};

// A named set of weights. A custom profile is just one of these.
struct SoftProfile {
    std::string name;
    SoftWeights weights;
};

inline constexpr std::size_t kMaxProfileNameLength = 64;

// InvalidArgument when the name is empty or longer than 64 characters, a weight is outside
// 0..kMaxWeight, or no weight is above 0.
[[nodiscard]] Status validate_profile(const SoftProfile& profile) noexcept;

// Per-kind user ranks; nullopt = not ranked (weight 0).
struct SoftRanks {
    std::optional<std::int32_t> shooting_days;
    std::optional<std::int32_t> location_grouping;
    std::optional<std::int32_t> actor_idle_gaps;
    std::optional<std::int32_t> preferred_dates;
    std::optional<std::int32_t> schedule_disruption;
};

// Weights from ranks: n = the number of ranked kinds, then ranks_to_weights. InvalidArgument
// when nothing is ranked or a rank is invalid.
[[nodiscard]] Result<SoftWeights> weights_from_ranks(const SoftRanks& ranks) noexcept;

// Budget Saver, Time Saver, Location Efficient, Cast Efficient, Balanced, in that order.
// Weights (days / location / idle):  6/3/6,  10/2/1,  2/10/1,  2/1/10,  5/5/5. The kinds
// PreferredDates and ScheduleDisruption weigh 0 in all five, so their scores do not change.
[[nodiscard]] const std::array<SoftProfile, 5>& builtin_profiles() noexcept;

// The built-in profile with this exact name, or nullptr.
[[nodiscard]] const SoftProfile* find_builtin_profile(std::string_view name) noexcept;

// ---- Scoring ---------------------------------------------------------------------------------

struct SoftPenaltyLine {
    SoftKind kind = SoftKind::ShootingDays;
    std::int64_t raw = 0;       // unweighted points
    std::int32_t weight = 0;    // the profile's weight
    std::int64_t weighted = 0;  // raw * weight
};

// Penalty points only; never money and never added to the monetary cost.
struct SoftScore {
    std::vector<SoftPenaltyLine> lines;  // kinds with weight > 0, in SoftKind order
    PenaltyTotal total;                  // sum of the weighted lines
};

// Scores `schedule` with every kind that has a weight above 0. InvalidArgument for an invalid
// weight, a schedule that is not for the instance, or a weighted value that would overflow int64
// (never wrapped, never clamped).
[[nodiscard]] Result<SoftScore> score_soft(const SoftWeights& weights, const Schedule& schedule,
                                           const ProblemInstance& instance) noexcept;

// The same, passing `context` to every kind (a baseline for ScheduleDisruption, preferred days for
// PreferredDates). The three-argument call above is this one with an empty context.
[[nodiscard]] Result<SoftScore> score_soft(const SoftWeights& weights, const Schedule& schedule,
                                           const ProblemInstance& instance,
                                           const SoftContext& context) noexcept;

}  // namespace cuecut::engine
