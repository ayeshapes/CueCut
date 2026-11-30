#include "cuecut/engine/schedule.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string detail) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "schedule: " + std::move(detail));
}

std::string day_detail(DayIdx day) { return "day=" + std::to_string(day.value()); }

Status bad_day(DayIdx day, std::int32_t day_count) {
    return invalid(
        "day is not part of this schedule; valid days are 0.." + std::to_string(day_count - 1),
        day_detail(day));
}

Status bad_position(DayIdx day, std::int32_t position, std::size_t max_position) {
    return invalid("position must be in 0.." + std::to_string(max_position) + " for this day",
                   day_detail(day) + ", position=" + std::to_string(position));
}

Status bad_scene(SceneIdx scene, std::int32_t scene_count) {
    return invalid("scene is not part of this schedule; valid scenes are 0.." +
                       std::to_string(scene_count - 1),
                   "scene=" + std::to_string(scene.value()));
}

// FNV-1a, fed with fixed-width values byte by byte, least significant byte first, so the result
// does not depend on the platform's endianness or integer sizes.
constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void mix(std::uint64_t& h, std::uint32_t value) noexcept {
    for (int i = 0; i < 4; ++i) {
        h ^= (value >> (8 * i)) & 0xFFU;
        h *= kFnvPrime;
    }
}

}  // namespace

Schedule::Schedule(std::int32_t day_count, std::int32_t scene_count)
    : days_(static_cast<std::size_t>(day_count)),
      index_(static_cast<std::size_t>(scene_count), ScenePosition{DayIdx{}, 0}) {}

Result<Schedule> Schedule::create(std::int32_t day_count, std::int32_t scene_count) noexcept {
    if (day_count < 0 || scene_count < 0) {
        return invalid("day and scene counts must not be negative",
                       "day_count=" + std::to_string(day_count) +
                           ", scene_count=" + std::to_string(scene_count));
    }
    return Schedule{day_count, scene_count};
}

void Schedule::reindex_day(DayIdx day, std::size_t from) noexcept {
    const std::vector<Slot>& slots = days_[day.index()].slots;
    for (std::size_t i = from; i < slots.size(); ++i) {
        index_[slots[i].scene.index()] = ScenePosition{day, static_cast<std::int32_t>(i)};
    }
}

Status Schedule::add_scene(DayIdx day, std::int32_t position, Slot slot) noexcept {
    if (!has_day(day)) {
        return bad_day(day, day_count());
    }
    if (!scene_in_range(slot.scene)) {
        return bad_scene(slot.scene, scene_count());
    }
    std::vector<Slot>& slots = days_[day.index()].slots;
    if (position < 0 || static_cast<std::size_t>(position) > slots.size()) {
        return bad_position(day, position, slots.size());
    }
    if (const Result<Interval> times =
            make_interval(slot.start_minute, slot.end_minute, "slot time window", false);
        !times.ok()) {
        return invalid(times.status().message(), "scene=" + std::to_string(slot.scene.value()));
    }
    if (index_[slot.scene.index()].day.valid()) {
        return Status::error(StatusCode::AlreadyExists, "scene is already scheduled",
                             "schedule: scene=" + std::to_string(slot.scene.value()) +
                                 " is on day " +
                                 std::to_string(index_[slot.scene.index()].day.value()));
    }
    slots.insert(slots.begin() + position, slot);
    ++total_scenes_;
    reindex_day(day, static_cast<std::size_t>(position));
    return Status{};
}

Result<Slot> Schedule::remove_scene(SceneIdx scene) noexcept {
    if (!scene_in_range(scene)) {
        return bad_scene(scene, scene_count());
    }
    const ScenePosition at = index_[scene.index()];
    if (!at.day.valid()) {
        return Status::error(StatusCode::NotFound, "scene is not scheduled",
                             "schedule: scene=" + std::to_string(scene.value()));
    }
    std::vector<Slot>& slots = days_[at.day.index()].slots;
    const auto position = static_cast<std::size_t>(at.position);
    const Slot removed = slots[position];
    slots.erase(slots.begin() + at.position);
    index_[scene.index()] = ScenePosition{DayIdx{}, 0};
    --total_scenes_;
    reindex_day(at.day, position);
    return removed;
}

Status Schedule::move_scene(SceneIdx scene, DayIdx new_day, std::int32_t new_position) noexcept {
    if (!scene_in_range(scene)) {
        return bad_scene(scene, scene_count());
    }
    const ScenePosition from = index_[scene.index()];
    if (!from.day.valid()) {
        return Status::error(StatusCode::NotFound, "scene is not scheduled",
                             "schedule: scene=" + std::to_string(scene.value()));
    }
    if (!has_day(new_day)) {
        return bad_day(new_day, day_count());
    }
    // The position counts the target day's slots as they are once the scene has left.
    const std::size_t target_size =
        days_[new_day.index()].slots.size() - (new_day == from.day ? 1U : 0U);
    if (new_position < 0 || static_cast<std::size_t>(new_position) > target_size) {
        return bad_position(new_day, new_position, target_size);
    }
    // All checks passed: nothing below can fail, so the move is all-or-nothing.
    std::vector<Slot>& source = days_[from.day.index()].slots;
    const Slot slot = source[static_cast<std::size_t>(from.position)];
    source.erase(source.begin() + from.position);
    std::vector<Slot>& target = days_[new_day.index()].slots;
    target.insert(target.begin() + new_position, slot);

    if (new_day == from.day) {
        reindex_day(from.day, static_cast<std::size_t>(std::min(from.position, new_position)));
    } else {
        reindex_day(from.day, static_cast<std::size_t>(from.position));
        reindex_day(new_day, static_cast<std::size_t>(new_position));
    }
    return Status{};
}

std::optional<ScenePosition> Schedule::locate(SceneIdx scene) const noexcept {
    if (!scene_in_range(scene) || !index_[scene.index()].day.valid()) {
        return std::nullopt;
    }
    return index_[scene.index()];
}

std::optional<DayIdx> Schedule::day_of(SceneIdx scene) const noexcept {
    const std::optional<ScenePosition> at = locate(scene);
    return at.has_value() ? std::optional<DayIdx>{at->day} : std::nullopt;
}

std::optional<std::int32_t> Schedule::position_of(SceneIdx scene) const noexcept {
    const std::optional<ScenePosition> at = locate(scene);
    return at.has_value() ? std::optional<std::int32_t>{at->position} : std::nullopt;
}

const std::vector<Slot>& Schedule::slots_of(DayIdx day) const noexcept {
    if (!has_day(day)) {
        std::terminate();
    }
    return days_[day.index()].slots;
}

Status Schedule::check_consistency() const noexcept {
    const auto broken = [](std::string message) {
        return Status::error(StatusCode::Internal, std::move(message), "schedule invariant");
    };
    std::vector<bool> seen(index_.size(), false);
    std::int32_t placed = 0;
    for (std::size_t d = 0; d < days_.size(); ++d) {
        const std::vector<Slot>& slots = days_[d].slots;
        for (std::size_t p = 0; p < slots.size(); ++p) {
            const Slot& slot = slots[p];
            if (!scene_in_range(slot.scene)) {
                return broken("a slot holds a scene outside the schedule (day " +
                              std::to_string(d) + ")");
            }
            if (seen[slot.scene.index()]) {
                return broken("scene " + std::to_string(slot.scene.value()) +
                              " appears in two places");
            }
            seen[slot.scene.index()] = true;
            ++placed;
            const ScenePosition expected{DayIdx{static_cast<std::int32_t>(d)},
                                         static_cast<std::int32_t>(p)};
            if (!(index_[slot.scene.index()] == expected)) {
                return broken("the reverse index of scene " + std::to_string(slot.scene.value()) +
                              " does not point at its slot");
            }
        }
    }
    for (std::size_t s = 0; s < index_.size(); ++s) {
        if (!seen[s] && (index_[s].day.valid())) {
            return broken("the reverse index points scene " + std::to_string(s) +
                          " at a slot that does not hold it");
        }
    }
    if (placed != total_scenes_) {
        return broken("total_scenes is " + std::to_string(total_scenes_) + " but " +
                      std::to_string(placed) + " scenes are placed");
    }
    return Status{};
}

std::uint64_t Schedule::hash() const noexcept {
    std::uint64_t h = kFnvOffset;
    mix(h, static_cast<std::uint32_t>(days_.size()));
    for (const ShootingDay& day : days_) {
        mix(h, static_cast<std::uint32_t>(day.slots.size()));
        for (const Slot& slot : day.slots) {
            mix(h, static_cast<std::uint32_t>(slot.scene.value()));
            mix(h, static_cast<std::uint32_t>(slot.start_minute));
            mix(h, static_cast<std::uint32_t>(slot.end_minute));
            mix(h, slot.locked ? 1U : 0U);
        }
    }
    return h;
}

}  // namespace cuecut::engine
