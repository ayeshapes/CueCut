#include "cuecut/engine/soft_constraint.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace cuecut::engine {

namespace {

struct Finding {
    std::string text;
    std::int64_t points = 0;
};
using Findings = std::vector<Finding>;

Status internal(std::string message) {
    return Status::error(StatusCode::Internal, std::move(message), "soft constraint");
}

Status check_inputs(const Schedule& schedule, const ProblemInstance& instance) {
    if (schedule.scene_count() != instance.scene_count() ||
        schedule.day_count() != instance.day_count()) {
        return Status::error(StatusCode::InvalidArgument,
                             "schedule is not for this problem instance (scene or day count "
                             "differs)",
                             "soft constraint");
    }
    return Status{};
}

const Scene* scene_of(const Slot& slot, const ProblemInstance& instance) {
    if (!slot.scene.valid() || slot.scene.value() >= instance.scene_count()) {
        return nullptr;
    }
    return &instance.scenes()[slot.scene.index()];
}

std::string human_day(std::size_t day) { return std::to_string(day + 1); }

Result<Findings> shooting_days(const Schedule& schedule, const ProblemInstance& instance) {
    if (Status st = check_inputs(schedule, instance); !st.ok()) {
        return st;
    }
    std::int64_t used = 0;
    for (const ShootingDay& day : schedule.days()) {
        if (!day.slots.empty()) {
            ++used;
        }
    }
    Findings out;
    if (used > 0) {
        out.push_back(
            {"The shoot uses " + std::to_string(used) + " shooting day(s); each day costs 1 point.",
             used});
    }
    return out;
}

Result<Findings> location_grouping(const Schedule& schedule, const ProblemInstance& instance) {
    if (Status st = check_inputs(schedule, instance); !st.ok()) {
        return st;
    }
    std::vector<std::int32_t> days_used(instance.locations().size(), 0);
    std::vector<std::size_t> here;
    for (const ShootingDay& day : schedule.days()) {
        here.clear();
        for (const Slot& slot : day.slots) {
            const Scene* scene = scene_of(slot, instance);
            if (scene == nullptr || !scene->location.valid() ||
                scene->location.index() >= days_used.size()) {
                return internal("a placed scene refers to a scene or location that does not exist");
            }
            here.push_back(scene->location.index());
        }
        std::sort(here.begin(), here.end());
        here.erase(std::unique(here.begin(), here.end()), here.end());
        for (std::size_t loc : here) {
            ++days_used[loc];
        }
    }
    Findings out;
    for (std::size_t i = 0; i < days_used.size(); ++i) {
        if (days_used[i] > 1) {
            const std::int64_t extra = days_used[i] - 1;
            out.push_back({"Location '" + instance.locations()[i].external_id() + "' is used on " +
                               std::to_string(days_used[i]) + " different days; " +
                               std::to_string(extra) + " extra day(s) at 1 point each.",
                           extra});
        }
    }
    return out;
}

Result<Findings> actor_idle_gaps(const Schedule& schedule, const ProblemInstance& instance) {
    if (Status st = check_inputs(schedule, instance); !st.ok()) {
        return st;
    }
    using Call = std::pair<std::int32_t, std::int32_t>;  // [start, end) minutes
    std::vector<std::vector<Call>> calls(instance.actors().size());
    Findings out;
    for (std::size_t d = 0; d < schedule.days().size(); ++d) {
        for (auto& c : calls) {
            c.clear();
        }
        for (const Slot& slot : schedule.days()[d].slots) {
            const Scene* scene = scene_of(slot, instance);
            if (scene == nullptr) {
                return internal("a placed scene does not exist in the instance");
            }
            for (ActorIdx actor : scene->actors) {
                if (!actor.valid() || actor.index() >= calls.size()) {
                    return internal("a scene refers to an actor that does not exist");
                }
                calls[actor.index()].emplace_back(slot.start_minute, slot.end_minute);
            }
        }
        for (std::size_t a = 0; a < calls.size(); ++a) {
            std::vector<Call>& list = calls[a];
            if (list.size() < 2) {
                continue;
            }
            std::sort(list.begin(), list.end());
            std::int32_t running_end = list.front().second;
            std::int64_t points = 0;
            std::int64_t idle_minutes = 0;
            for (std::size_t i = 1; i < list.size(); ++i) {
                const std::int32_t gap = list[i].first - running_end;
                if (gap > 0) {
                    points += (gap + 59) / 60;  // started hours
                    idle_minutes += gap;
                }
                running_end = std::max(running_end, list[i].second);
            }
            if (points > 0) {
                out.push_back({"Actor '" + instance.actors()[a].external_id() + "' waits " +
                                   std::to_string(idle_minutes) +
                                   " minute(s) between scenes on shooting day " + human_day(d) +
                                   "; " + std::to_string(points) + " point(s).",
                               points});
            }
        }
    }
    return out;
}

Status invalid(std::string message) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), "soft constraint");
}

// 1 point per placed scene on a day outside its preferred days. A scene without an entry, or with
// an entry that lists no days, has no preference. Unplaced scenes count 0.
Result<Findings> preferred_dates(const Schedule& schedule, const ProblemInstance& instance,
                                 const SoftContext& context) {
    if (Status st = check_inputs(schedule, instance); !st.ok()) {
        return st;
    }
    Findings out;
    if (context.preferred_dates == nullptr) {
        return out;
    }
    // One entry per scene at most: two entries for one scene would have to be merged or ranked, and
    // neither is guessed.
    std::vector<const ScenePreferredDays*> by_scene(
        static_cast<std::size_t>(instance.scene_count()), nullptr);
    for (const ScenePreferredDays& entry : context.preferred_dates->scenes) {
        if (!entry.scene.valid() || entry.scene.value() >= instance.scene_count()) {
            return invalid("preferred dates name a scene that is not in the instance");
        }
        const ScenePreferredDays*& slot = by_scene[entry.scene.index()];
        if (slot != nullptr) {
            return invalid("preferred dates list scene '" +
                           instance.scenes()[entry.scene.index()].external_id + "' twice");
        }
        slot = &entry;
    }
    for (std::int32_t i = 0; i < instance.scene_count(); ++i) {
        const ScenePreferredDays* entry = by_scene[static_cast<std::size_t>(i)];
        const std::optional<ScenePosition> placed = schedule.locate(SceneIdx{i});
        if (entry == nullptr || entry->days.empty() || !placed.has_value()) {
            continue;
        }
        const bool preferred =
            std::any_of(entry->days.begin(), entry->days.end(),
                        [&](const DayRange& r) { return r.contains(placed->day); });
        if (preferred) {
            continue;
        }
        std::string wanted;
        for (const DayRange& r : entry->days) {
            wanted += (wanted.empty() ? "" : ", ") +
                      (r.end().value() - r.start().value() == 1
                           ? "day " + std::to_string(r.start().value() + 1)
                           : "days " + std::to_string(r.start().value() + 1) + " to " +
                                 std::to_string(r.end().value()));
        }
        out.push_back({"Scene '" + instance.scenes()[static_cast<std::size_t>(i)].external_id +
                           "' is on shooting day " + human_day(placed->day.index()) +
                           ", outside its preferred " + wanted + "; 1 point.",
                       1});
    }
    return out;
}

// 1 point per scene placed in both the schedule and the baseline, on different days. Times and
// positions inside a day are not compared.
Result<Findings> schedule_disruption(const Schedule& schedule, const ProblemInstance& instance,
                                     const SoftContext& context) {
    if (Status st = check_inputs(schedule, instance); !st.ok()) {
        return st;
    }
    if (context.baseline == nullptr) {
        return invalid("ScheduleDisruption needs a baseline schedule, and none was given");
    }
    if (Status st = check_inputs(*context.baseline, instance); !st.ok()) {
        return invalid(
            "the baseline schedule is not for this problem instance (scene or day count "
            "differs)");
    }
    Findings out;
    for (std::int32_t i = 0; i < instance.scene_count(); ++i) {
        const std::optional<ScenePosition> now = schedule.locate(SceneIdx{i});
        const std::optional<ScenePosition> before = context.baseline->locate(SceneIdx{i});
        if (!now.has_value() || !before.has_value() || now->day == before->day) {
            continue;
        }
        out.push_back({"Scene '" + instance.scenes()[static_cast<std::size_t>(i)].external_id +
                           "' is on shooting day " + human_day(now->day.index()) +
                           " but was on shooting day " + human_day(before->day.index()) +
                           " in the baseline; 1 point.",
                       1});
    }
    return out;
}

class BuiltinSoftConstraint final : public SoftConstraint {
public:
    explicit BuiltinSoftConstraint(SoftKind kind) noexcept : kind_(kind) {}

    SoftKind kind() const noexcept override { return kind_; }

    using SoftConstraint::describe;
    using SoftConstraint::evaluate;

    Result<PenaltyTotal> evaluate(const Schedule& schedule, const ProblemInstance& instance,
                                  const SoftContext& context) const noexcept override {
        Result<Findings> findings = run(schedule, instance, context);
        if (!findings.ok()) {
            return findings.status();
        }
        PenaltyTotal total;
        for (const Finding& f : findings.value()) {
            total.points += f.points;
        }
        return total;
    }

    std::string describe(const Schedule& schedule, const ProblemInstance& instance,
                         const SoftContext& context) const noexcept override {
        Result<Findings> findings = run(schedule, instance, context);
        if (!findings.ok()) {
            return "cannot evaluate: " + findings.status().to_string();
        }
        std::string out;
        for (const Finding& f : findings.value()) {
            if (!out.empty()) {
                out += '\n';
            }
            out += f.text;
        }
        return out;
    }

private:
    Result<Findings> run(const Schedule& schedule, const ProblemInstance& instance,
                         const SoftContext& context) const {
        switch (kind_) {
            case SoftKind::ShootingDays:
                return shooting_days(schedule, instance);
            case SoftKind::LocationGrouping:
                return location_grouping(schedule, instance);
            case SoftKind::ActorIdleGaps:
                return actor_idle_gaps(schedule, instance);
            case SoftKind::PreferredDates:
                return preferred_dates(schedule, instance, context);
            case SoftKind::ScheduleDisruption:
                return schedule_disruption(schedule, instance, context);
        }
        return internal("unknown soft constraint kind");
    }

    SoftKind kind_;
};

}  // namespace

std::string_view soft_kind_name(SoftKind kind) noexcept {
    switch (kind) {
        case SoftKind::ShootingDays:
            return "SHOOTING_DAYS";
        case SoftKind::LocationGrouping:
            return "LOCATION_GROUPING";
        case SoftKind::ActorIdleGaps:
            return "ACTOR_IDLE_GAPS";
        case SoftKind::PreferredDates:
            return "PREFERRED_DATES";
        case SoftKind::ScheduleDisruption:
            return "SCHEDULE_DISRUPTION";
    }
    return "UNKNOWN";
}

std::optional<ConstraintType> soft_kind_constraint_type(SoftKind kind) noexcept {
    switch (kind) {
        case SoftKind::ShootingDays:
            return std::nullopt;
        case SoftKind::LocationGrouping:
            return ConstraintType::LocationGrouping;
        case SoftKind::ActorIdleGaps:
            return ConstraintType::ActorIdleTime;
        case SoftKind::PreferredDates:
            return ConstraintType::PreferredDates;
        case SoftKind::ScheduleDisruption:
            return ConstraintType::ScheduleDisruption;
    }
    return std::nullopt;
}

std::unique_ptr<SoftConstraint> make_soft_constraint(SoftKind kind) noexcept {
    switch (kind) {
        case SoftKind::ShootingDays:
        case SoftKind::LocationGrouping:
        case SoftKind::ActorIdleGaps:
        case SoftKind::PreferredDates:
        case SoftKind::ScheduleDisruption:
            return std::make_unique<BuiltinSoftConstraint>(kind);
    }
    return nullptr;
}

}  // namespace cuecut::engine
