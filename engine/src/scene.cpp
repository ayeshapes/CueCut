#include "cuecut/engine/scene.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_scene(const Scene& scene, std::string message, const std::string& detail) {
    std::string context = "scene ";
    context += scene.external_id.empty() ? "<no id>" : scene.external_id;
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

// First value that appears twice, or an invalid index when all are distinct.
template <typename IdxT>
IdxT first_duplicate(std::vector<IdxT> values) {
    std::sort(values.begin(), values.end());
    const auto same = std::adjacent_find(values.begin(), values.end());
    return same == values.end() ? IdxT{} : *same;
}

bool is_known(InteriorExterior value) noexcept {
    switch (value) {
        case InteriorExterior::Interior:
        case InteriorExterior::Exterior:
            return true;
    }
    return false;
}

bool is_known(DayNight value) noexcept {
    switch (value) {
        case DayNight::Day:
        case DayNight::Night:
            return true;
    }
    return false;
}

Status check_external_id(const Scene& scene) {
    if (scene.external_id.empty()) {
        return invalid_scene(scene, "external id must not be empty", "");
    }
    return Status{};
}

Status check_location(const Scene& scene) {
    if (!scene.location.valid()) {
        return invalid_scene(scene, "location reference must be set",
                             "location=" + std::to_string(scene.location.value()));
    }
    return Status{};
}

Status check_actors(const Scene& scene) {
    for (std::size_t i = 0; i < scene.actors.size(); ++i) {
        if (!scene.actors[i].valid()) {
            return invalid_scene(
                scene, "actor reference must be a valid index",
                "actors[" + std::to_string(i) + "]=" + std::to_string(scene.actors[i].value()));
        }
    }
    const ActorIdx duplicate = first_duplicate(scene.actors);
    if (duplicate.valid()) {
        return invalid_scene(scene, "actor must not be listed twice",
                             "actor=" + std::to_string(duplicate.value()));
    }
    return Status{};
}

Status check_page_count(const Scene& scene) {
    if (scene.page_eighths < 0) {
        return invalid_scene(scene, "page count must be non-negative eighths",
                             "page_eighths=" + std::to_string(scene.page_eighths));
    }
    return Status{};
}

Status check_interior_exterior(const Scene& scene) {
    if (!is_known(scene.interior_exterior)) {
        return invalid_scene(scene, "interior/exterior must be a known value",
                             "value=" + std::to_string(static_cast<int>(scene.interior_exterior)));
    }
    return Status{};
}

Status check_day_night(const Scene& scene) {
    if (!is_known(scene.day_night)) {
        return invalid_scene(scene, "day/night must be a known value",
                             "value=" + std::to_string(static_cast<int>(scene.day_night)));
    }
    return Status{};
}

Status check_duration(const Scene& scene) {
    if (scene.duration_minutes <= 0) {
        return invalid_scene(scene, "duration must be positive minutes",
                             "duration_minutes=" + std::to_string(scene.duration_minutes));
    }
    return Status{};
}

Status check_date_ranges(const Scene& scene, const std::vector<DayRange>& ranges,
                         const std::string& label) {
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        if (ranges[i].empty()) {
            return invalid_scene(scene,
                                 label + " date range must be a non-empty range of valid days",
                                 label + "[" + std::to_string(i) + "]={" +
                                     std::to_string(ranges[i].start().value()) + ", " +
                                     std::to_string(ranges[i].end().value()) + "}");
        }
    }
    return Status{};
}

Status check_date_restrictions(const Scene& scene) {
    Status status = check_date_ranges(scene, scene.date_restrictions.permitted, "permitted");
    if (!status.ok()) {
        return status;
    }
    return check_date_ranges(scene, scene.date_restrictions.prohibited, "prohibited");
}

Status check_daylight(const Scene& scene) {
    if (!scene.daylight.has_value()) {
        return Status{};
    }
    const DaylightWindow& window = *scene.daylight;
    const auto in_range = [](std::int32_t minutes) {
        return minutes >= 0 && minutes <= kMinutesPerDay;
    };
    if (!in_range(window.minutes_after_sunrise) || !in_range(window.minutes_before_sunset)) {
        return invalid_scene(
            scene, "daylight window offsets must be between 0 and 1440 minutes",
            "minutes_after_sunrise=" + std::to_string(window.minutes_after_sunrise) +
                ", minutes_before_sunset=" + std::to_string(window.minutes_before_sunset));
    }
    return Status{};
}

Status check_special_requirements(const Scene& scene) {
    for (std::size_t i = 0; i < scene.special_requirements.size(); ++i) {
        if (scene.special_requirements[i].empty()) {
            return invalid_scene(scene, "special requirement must not be empty",
                                 "special_requirements[" + std::to_string(i) + "]");
        }
    }
    return Status{};
}

Status check_dependencies(const Scene& scene) {
    for (std::size_t i = 0; i < scene.dependencies.size(); ++i) {
        if (!scene.dependencies[i].valid()) {
            return invalid_scene(scene, "dependency reference must be a valid index",
                                 "dependencies[" + std::to_string(i) +
                                     "]=" + std::to_string(scene.dependencies[i].value()));
        }
    }
    const SceneIdx duplicate = first_duplicate(scene.dependencies);
    if (duplicate.valid()) {
        return invalid_scene(scene, "dependency must not be listed twice",
                             "dependency=" + std::to_string(duplicate.value()));
    }
    return Status{};
}

}  // namespace

bool DateRestrictions::allows(DayIdx day) const noexcept {
    const auto contains_day = [day](const DayRange& range) { return range.contains(day); };
    if (std::any_of(prohibited.begin(), prohibited.end(), contains_day)) {
        return false;
    }
    return permitted.empty() || std::any_of(permitted.begin(), permitted.end(), contains_day);
}

Status Scene::validate() const noexcept {
    using Check = Status (*)(const Scene&);
    static constexpr std::array<Check, 11> kChecks{check_external_id,
                                                   check_location,
                                                   check_actors,
                                                   check_page_count,
                                                   check_interior_exterior,
                                                   check_day_night,
                                                   check_duration,
                                                   check_date_restrictions,
                                                   check_daylight,
                                                   check_special_requirements,
                                                   check_dependencies};
    for (const Check check : kChecks) {
        Status status = check(*this);
        if (!status.ok()) {
            return status;
        }
    }
    return Status{};
}

}  // namespace cuecut::engine
