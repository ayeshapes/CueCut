#include "cuecut/engine/schedule_move.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

Status not_placed(SceneIdx scene) {
    return Status::error(StatusCode::NotFound, "the scene is not placed",
                         "scene index " + std::to_string(scene.value()));
}

Result<Move> apply_relocate(Schedule& schedule, const Relocate& move) {
    const std::optional<ScenePosition> from = schedule.locate(move.scene);
    if (!from.has_value()) {
        return not_placed(move.scene);
    }
    // move_scene is all-or-nothing and validates the day and the position.
    if (Status s = schedule.move_scene(move.scene, move.to_day, move.to_position); !s.ok()) {
        return s;
    }
    // Position in the old day after the scene left = its old position, so this puts it back.
    return Move{Relocate{move.scene, from->day, from->position}};
}

Result<Move> apply_swap(Schedule& schedule, const Swap& move) {
    if (move.a == move.b) {
        return invalid("a scene cannot be swapped with itself",
                       "scene index " + std::to_string(move.a.value()));
    }
    const std::optional<ScenePosition> pa = schedule.locate(move.a);
    if (!pa.has_value()) {
        return not_placed(move.a);
    }
    const std::optional<ScenePosition> pb = schedule.locate(move.b);
    if (!pb.has_value()) {
        return not_placed(move.b);
    }

    // Everything is checked now; the steps below cannot fail on a consistent schedule, so the
    // all-or-nothing promise holds. If one does fail, that is a bug: Internal, never silent.
    const Status broken = Status::error(
        StatusCode::Internal, "a swap failed half-way on a checked schedule",
        "scenes " + std::to_string(move.a.value()) + " and " + std::to_string(move.b.value()));
    Result<Slot> slot_a = schedule.remove_scene(move.a);
    if (!slot_a.ok()) {
        return broken;
    }
    Result<Slot> slot_b = schedule.remove_scene(move.b);
    if (!slot_b.ok()) {
        return broken;
    }

    // a goes where b was, b where a was. On one day, insert the smaller final position first:
    // then every slot before the second target is already in place when it is inserted.
    std::array<std::pair<Slot, ScenePosition>, 2> puts{
        {{slot_a.value(), *pb}, {slot_b.value(), *pa}}};
    if (puts[0].second.day == puts[1].second.day &&
        puts[1].second.position < puts[0].second.position) {
        std::swap(puts[0], puts[1]);
    }
    for (const auto& [slot, at] : puts) {
        if (Status s = schedule.add_scene(at.day, at.position, slot); !s.ok()) {
            return broken;
        }
    }
    return Move{Swap{move.a, move.b}};  // swapping again is the inverse
}

}  // namespace

Result<Move> apply_move(Schedule& schedule, const Move& move) noexcept {
    if (const auto* relocate = std::get_if<Relocate>(&move)) {
        return apply_relocate(schedule, *relocate);
    }
    return apply_swap(schedule, std::get<Swap>(move));
}

Result<std::vector<DayIdx>> affected_days(const Schedule& schedule, const Move& move) noexcept {
    std::vector<DayIdx> days;
    if (const auto* relocate = std::get_if<Relocate>(&move)) {
        const std::optional<ScenePosition> from = schedule.locate(relocate->scene);
        if (!from.has_value()) {
            return not_placed(relocate->scene);
        }
        if (!schedule.has_day(relocate->to_day)) {
            return invalid("the target day is outside the schedule",
                           "day index " + std::to_string(relocate->to_day.value()));
        }
        days = {from->day, relocate->to_day};
    } else {
        const auto& swap = std::get<Swap>(move);
        const std::optional<ScenePosition> pa = schedule.locate(swap.a);
        if (!pa.has_value()) {
            return not_placed(swap.a);
        }
        const std::optional<ScenePosition> pb = schedule.locate(swap.b);
        if (!pb.has_value()) {
            return not_placed(swap.b);
        }
        days = {pa->day, pb->day};
    }
    std::sort(days.begin(), days.end(), [](DayIdx x, DayIdx y) { return x.value() < y.value(); });
    days.erase(std::unique(days.begin(), days.end(),
                           [](DayIdx x, DayIdx y) { return x.value() == y.value(); }),
               days.end());
    return days;
}

}  // namespace cuecut::engine
