#include "schedule_reader.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/status.hpp"

namespace cuecut::cli {

namespace {

using json = nlohmann::json;

engine::Status bad(std::string what) {
    return engine::Status::error(engine::StatusCode::InvalidArgument, std::move(what),
                                 "schedule file");
}

// A whole number of minutes that fits the engine's type; fractions and huge numbers are refused.
bool as_minute(const json& value, std::int32_t& out) {
    if (!value.is_number_integer()) {
        return false;
    }
    constexpr std::int64_t kMax = std::numeric_limits<std::int32_t>::max();
    constexpr std::int64_t kMin = std::numeric_limits<std::int32_t>::min();
    if (value.is_number_unsigned()) {
        const std::uint64_t unsigned_value = value.get<std::uint64_t>();
        if (unsigned_value > static_cast<std::uint64_t>(kMax)) {
            return false;
        }
        out = static_cast<std::int32_t>(unsigned_value);
        return true;
    }
    const std::int64_t signed_value = value.get<std::int64_t>();
    if (signed_value < kMin || signed_value > kMax) {
        return false;
    }
    out = static_cast<std::int32_t>(signed_value);
    return true;
}

}  // namespace

engine::Result<engine::Schedule> read_schedule(const engine::ProblemInstance& problem,
                                               const std::string& text) {
    const json doc = json::parse(text, nullptr, false);
    if (doc.is_discarded()) {
        return bad("the file is not valid JSON");
    }
    if (!doc.is_object() || !doc.contains("days") || !doc["days"].is_array()) {
        return bad("expected an object with a \"days\" array");
    }
    const json& days = doc["days"];
    if (static_cast<std::int64_t>(days.size()) != problem.day_count()) {
        return bad("the schedule has " + std::to_string(days.size()) +
                   " days but the instance has " + std::to_string(problem.day_count()));
    }

    std::map<std::string, std::int32_t> scene_index;
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        scene_index[problem.scenes()[static_cast<std::size_t>(i)].external_id] = i;
    }

    engine::Result<engine::Schedule> created =
        engine::Schedule::create(problem.day_count(), problem.scene_count());
    if (!created.ok()) {
        return created.status();
    }
    engine::Schedule schedule = std::move(created).value();

    for (std::int32_t day = 0; day < problem.day_count(); ++day) {
        const json& slots = days[static_cast<std::size_t>(day)];
        const std::string where = "day " + std::to_string(day + 1);
        if (!slots.is_array()) {
            return bad(where + " must be an array of scenes");
        }
        for (const json& slot : slots) {
            if (!slot.is_object() || !slot.contains("scene") || !slot["scene"].is_string()) {
                return bad(where + ": every entry needs a \"scene\" id");
            }
            const std::string scene_id = slot["scene"].get<std::string>();
            const auto found = scene_index.find(scene_id);
            if (found == scene_index.end()) {
                return bad(where + ": the instance has no scene " + scene_id);
            }
            std::int32_t start = 0;
            std::int32_t end = 0;
            if (!slot.contains("start") || !as_minute(slot["start"], start) ||
                !slot.contains("end") || !as_minute(slot["end"], end)) {
                return bad(where + ", scene " + scene_id +
                           ": \"start\" and \"end\" must be whole minutes");
            }
            const auto position =
                static_cast<std::int32_t>(schedule.slots_of(engine::DayIdx{day}).size());
            const engine::Status added = schedule.add_scene(
                engine::DayIdx{day}, position,
                engine::Slot{engine::SceneIdx{found->second}, start, end, false});
            if (!added.ok()) {
                return bad(where + ", scene " + scene_id + ": " + added.to_string());
            }
        }
    }
    return schedule;
}

}  // namespace cuecut::cli
