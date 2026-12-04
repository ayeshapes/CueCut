#include "cuecut/engine/soft_profiles.hpp"

#include <limits>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

}  // namespace

Result<std::vector<std::int32_t>> ranks_to_weights(
    const std::vector<std::int32_t>& ranks) noexcept {
    const std::size_t n = ranks.size();
    if (n > static_cast<std::size_t>(kMaxRankedConstraints)) {
        return invalid("too many ranked constraints: " + std::to_string(n) + ", limit " +
                           std::to_string(kMaxRankedConstraints),
                       "rank to weight");
    }
    const auto count = static_cast<std::int32_t>(n);
    std::vector<std::int32_t> weights;
    weights.reserve(n);
    for (std::int32_t rank : ranks) {
        if (rank < 1 || rank > count) {
            return invalid(
                "rank must be in 1.." + std::to_string(count) + ", got " + std::to_string(rank),
                "rank to weight");
        }
        weights.push_back((count - rank + 1) * kRankWeightStep);
    }
    return weights;
}

std::int32_t SoftWeights::weight_of(SoftKind kind) const noexcept {
    switch (kind) {
        case SoftKind::ShootingDays:
            return shooting_days;
        case SoftKind::LocationGrouping:
            return location_grouping;
        case SoftKind::ActorIdleGaps:
            return actor_idle_gaps;
        case SoftKind::PreferredDates:
            return preferred_dates;
        case SoftKind::ScheduleDisruption:
            return schedule_disruption;
    }
    return 0;
}

Status validate_profile(const SoftProfile& profile) noexcept {
    const std::string context = "soft profile '" + profile.name + "'";
    if (profile.name.empty() || profile.name.size() > kMaxProfileNameLength) {
        return invalid("profile name must be 1..64 characters", context);
    }
    bool any = false;
    for (std::int32_t k = 0; k < kSoftKindCount; ++k) {
        const auto kind = static_cast<SoftKind>(k);
        const std::int32_t w = profile.weights.weight_of(kind);
        if (w < 0 || w > kMaxWeight) {
            return invalid("weight of " + std::string(soft_kind_name(kind)) + " must be in 0.." +
                               std::to_string(kMaxWeight) + ", got " + std::to_string(w),
                           context);
        }
        any = any || w > 0;
    }
    if (!any) {
        return invalid("at least one weight must be above 0", context);
    }
    return Status{};
}

Result<SoftWeights> weights_from_ranks(const SoftRanks& ranks) noexcept {
    const std::array<const std::optional<std::int32_t>*, kSoftKindCount> by_kind = {
        &ranks.shooting_days, &ranks.location_grouping, &ranks.actor_idle_gaps,
        &ranks.preferred_dates, &ranks.schedule_disruption};
    std::vector<std::int32_t> given;
    for (const auto* r : by_kind) {
        if (r->has_value()) {
            given.push_back(**r);
        }
    }
    if (given.empty()) {
        return invalid("at least one soft constraint must be ranked", "rank to weight");
    }
    Result<std::vector<std::int32_t>> converted = ranks_to_weights(given);
    if (!converted.ok()) {
        return converted.status();
    }
    std::array<std::int32_t, kSoftKindCount> w{};
    std::size_t next = 0;
    for (std::size_t k = 0; k < by_kind.size(); ++k) {
        if (by_kind[k]->has_value()) {
            w[k] = converted.value()[next++];
        }
    }
    SoftWeights out;
    out.shooting_days = w[0];
    out.location_grouping = w[1];
    out.actor_idle_gaps = w[2];
    out.preferred_dates = w[3];
    out.schedule_disruption = w[4];
    return out;
}

const std::array<SoftProfile, 5>& builtin_profiles() noexcept {
    static const std::array<SoftProfile, 5> profiles = {{
        {"Budget Saver", {6, 3, 6, 0, 0}},
        {"Time Saver", {10, 2, 1, 0, 0}},
        {"Location Efficient", {2, 10, 1, 0, 0}},
        {"Cast Efficient", {2, 1, 10, 0, 0}},
        {"Balanced", {5, 5, 5, 0, 0}},
    }};
    return profiles;
}

const SoftProfile* find_builtin_profile(std::string_view name) noexcept {
    for (const SoftProfile& p : builtin_profiles()) {
        if (p.name == name) {
            return &p;
        }
    }
    return nullptr;
}

Result<SoftScore> score_soft(const SoftWeights& weights, const Schedule& schedule,
                             const ProblemInstance& instance) noexcept {
    return score_soft(weights, schedule, instance, SoftContext{});
}

Result<SoftScore> score_soft(const SoftWeights& weights, const Schedule& schedule,
                             const ProblemInstance& instance, const SoftContext& context) noexcept {
    SoftScore out;
    for (std::int32_t k = 0; k < kSoftKindCount; ++k) {
        const auto kind = static_cast<SoftKind>(k);
        const std::int32_t w = weights.weight_of(kind);
        if (w < 0 || w > kMaxWeight) {
            return invalid("weight of " + std::string(soft_kind_name(kind)) + " must be in 0.." +
                               std::to_string(kMaxWeight) + ", got " + std::to_string(w),
                           "soft score");
        }
        if (w == 0) {
            continue;
        }
        const std::unique_ptr<SoftConstraint> constraint = make_soft_constraint(kind);
        Result<PenaltyTotal> raw = constraint->evaluate(schedule, instance, context);
        if (!raw.ok()) {
            return raw.status();
        }
        const std::int64_t points = raw.value().points;
        if (points > std::numeric_limits<std::int64_t>::max() / w) {
            return invalid("weighted penalty of " + std::string(soft_kind_name(kind)) +
                               " does not fit in int64",
                           "soft score");
        }
        const std::int64_t weighted = points * w;
        if (out.total.points > std::numeric_limits<std::int64_t>::max() - weighted) {
            return invalid("total penalty does not fit in int64", "soft score");
        }
        out.total.points += weighted;
        out.lines.push_back({kind, points, w, weighted});
    }
    return out;
}

}  // namespace cuecut::engine
