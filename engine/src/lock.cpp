#include "cuecut/engine/lock.hpp"

#include <algorithm>
#include <utility>

#include "cuecut/engine/constraint.hpp"

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string_view tag) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "lock '" + std::string(tag) + "'");
}

template <typename T, typename V>
const T* as(const V& variant) noexcept {
    return std::get_if<T>(&variant);
}

Status check(const LockSpec::Spec& s) {
    const std::string kind(lock_kind_name(s.kind));
    const auto bad_types = [&] {
        return invalid(kind + " lock has a target or value of the wrong type for its kind", s.tag);
    };
    switch (s.kind) {
        case LockKind::Scene: {
            const auto* scene = as<SceneIdx>(s.target);
            const auto* day = as<DayIdx>(s.value);
            if (scene == nullptr || day == nullptr) return bad_types();
            if (!scene->valid()) return invalid("scene lock target scene is not valid", s.tag);
            if (!day->valid()) return invalid("scene lock day is not valid", s.tag);
            return Status{};
        }
        case LockKind::Day: {
            const auto* day = as<DayIdx>(s.target);
            const auto* scenes = as<std::vector<SceneIdx>>(s.value);
            if (day == nullptr || scenes == nullptr) return bad_types();
            if (!day->valid()) return invalid("day lock target day is not valid", s.tag);
            if (!std::all_of(scenes->begin(), scenes->end(),
                             [](SceneIdx i) { return i.valid(); })) {
                return invalid("day lock lists a scene that is not valid", s.tag);
            }
            std::vector<SceneIdx> sorted = *scenes;
            std::sort(sorted.begin(), sorted.end());
            if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
                return invalid("day lock lists the same scene twice", s.tag);
            }
            return Status{};
        }
        case LockKind::Location: {
            const auto* day = as<DayIdx>(s.target);
            const auto* location = as<LocationIdx>(s.value);
            if (day == nullptr || location == nullptr) return bad_types();
            if (!day->valid()) return invalid("location lock target day is not valid", s.tag);
            if (!location->valid()) return invalid("location lock location is not valid", s.tag);
            return Status{};
        }
        case LockKind::Actor: {
            const auto* actor = as<ActorIdx>(s.target);
            const auto* day = as<DayIdx>(s.value);
            if (actor == nullptr || day == nullptr) return bad_types();
            if (!actor->valid()) return invalid("actor lock target actor is not valid", s.tag);
            if (!day->valid()) return invalid("actor lock day is not valid", s.tag);
            return Status{};
        }
        case LockKind::Time: {
            const auto* scene = as<SceneIdx>(s.target);
            const auto* window = as<Interval>(s.value);
            if (scene == nullptr || window == nullptr) return bad_types();
            if (!scene->valid()) return invalid("time lock target scene is not valid", s.tag);
            if (Status w = check_not_empty(*window, "time lock window"); !w.ok()) {
                return invalid(w.message(), s.tag);
            }
            return Status{};
        }
        case LockKind::Sequence: {
            const auto* scene = as<SceneIdx>(s.target);
            const auto* position = as<std::int32_t>(s.value);
            if (scene == nullptr || position == nullptr) return bad_types();
            if (!scene->valid()) return invalid("sequence lock target scene is not valid", s.tag);
            if (*position < 0) {
                return invalid(
                    "sequence lock position must not be negative, got " + std::to_string(*position),
                    s.tag);
            }
            return Status{};
        }
        case LockKind::Schedule: {
            const auto* baseline = as<std::string>(s.target);
            const auto* frozen_until = as<DayIdx>(s.value);
            if (baseline == nullptr || frozen_until == nullptr) return bad_types();
            if (baseline->empty()) return invalid("schedule lock baseline ref is empty", s.tag);
            if (!frozen_until->valid() || frozen_until->value() < 1) {
                return invalid("schedule lock must freeze at least day 0 (value >= 1)", s.tag);
            }
            return Status{};
        }
    }
    return invalid("unknown lock kind", s.tag);
}

}  // namespace

std::string_view lock_kind_name(LockKind kind) noexcept {
    switch (kind) {
        case LockKind::Scene:
            return "SCENE";
        case LockKind::Day:
            return "DAY";
        case LockKind::Location:
            return "LOCATION";
        case LockKind::Actor:
            return "ACTOR";
        case LockKind::Time:
            return "TIME";
        case LockKind::Sequence:
            return "SEQUENCE";
        case LockKind::Schedule:
            return "SCHEDULE";
    }
    return "UNKNOWN";
}

LockSpec::LockSpec(Spec spec)
    : kind_(spec.kind),
      target_(std::move(spec.target)),
      value_(std::move(spec.value)),
      tag_(std::move(spec.tag)) {}

Result<LockSpec> LockSpec::create(Spec spec) noexcept {
    if (Status tag = validate_tag(spec.tag, "lock"); !tag.ok()) {
        return tag;
    }
    if (Status s = check(spec); !s.ok()) {
        return s;
    }
    return LockSpec{std::move(spec)};
}

}  // namespace cuecut::engine
