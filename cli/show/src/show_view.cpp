#include "show_view.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/scene.hpp"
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

// "dates": one entry per day, a string or null. Printed as given: no calendar arithmetic here.
// Returns what is wrong, or an empty string.
std::string read_dates(const json& doc, std::size_t day_count, ShowView& view) {
    const auto found = doc.find("dates");
    if (found == doc.end()) {
        return {};
    }
    if (!found->is_array() || found->size() != day_count) {
        return "\"dates\" must be an array with one entry per day";
    }
    for (std::size_t i = 0; i < day_count; ++i) {
        const json& entry = (*found)[i];
        if (entry.is_string()) {
            view.days[i].date = entry.get<std::string>();
        } else if (!entry.is_null()) {
            return "day " + std::to_string(i + 1) + ": a date must be a string or null";
        }
    }
    return {};
}

// "validator": the answer of `cuecut validate --format json`. Only each violation's message is
// read: it is already the plain-language text of the M4-29 templates. Tags are not printed.
// Returns what is wrong, or an empty string.
std::string read_validator(const json& doc, ShowView& view) {
    const auto found = doc.find("validator");
    if (found == doc.end()) {
        return {};
    }
    if (!found->is_object()) {
        return "\"validator\" must be an object";
    }
    const auto list = found->find("violations");
    if (list == found->end() || !list->is_array()) {
        return "\"validator\" needs a \"violations\" array";
    }
    std::vector<std::string> messages;
    for (const json& item : *list) {
        if (!item.is_object() || !item.contains("message") || !item["message"].is_string()) {
            return "every violation needs a \"message\" text";
        }
        messages.push_back(item["message"].get<std::string>());
    }
    view.violations = std::move(messages);
    return {};
}

}  // namespace

engine::Result<ShowView> read_show_view(const std::string& text,
                                        const engine::ProblemInstance* problem) {
    const json doc = json::parse(text, nullptr, false);
    if (doc.is_discarded()) {
        return bad("the file is not valid JSON");
    }
    if (!doc.is_object() || !doc.contains("days") || !doc["days"].is_array()) {
        return bad("expected an object with a \"days\" array");
    }
    const json& days = doc["days"];
    if (problem != nullptr && static_cast<std::int64_t>(days.size()) != problem->day_count()) {
        return bad("the schedule has " + std::to_string(days.size()) +
                   " days but the instance has " + std::to_string(problem->day_count()));
    }

    std::map<std::string, std::size_t> scene_index;
    if (problem != nullptr) {
        for (std::size_t i = 0; i < static_cast<std::size_t>(problem->scene_count()); ++i) {
            scene_index[problem->scenes()[i].external_id] = i;
        }
    }

    ShowView view;
    view.days.resize(days.size());
    for (std::size_t day = 0; day < days.size(); ++day) {
        const json& slots = days[day];
        const std::string where = "day " + std::to_string(day + 1);
        if (!slots.is_array()) {
            return bad(where + " must be an array of scenes");
        }
        for (const json& slot : slots) {
            if (!slot.is_object() || !slot.contains("scene") || !slot["scene"].is_string()) {
                return bad(where + ": every entry needs a \"scene\" id");
            }
            ShowSlot shown;
            shown.scene = slot["scene"].get<std::string>();
            if (!slot.contains("start") || !as_minute(slot["start"], shown.start) ||
                !slot.contains("end") || !as_minute(slot["end"], shown.end)) {
                return bad(where + ", scene " + shown.scene +
                           ": \"start\" and \"end\" must be whole minutes");
            }
            if (slot.contains("locked")) {
                if (!slot["locked"].is_boolean()) {
                    return bad(where + ", scene " + shown.scene +
                               ": \"locked\" must be true or false");
                }
                shown.locked = slot["locked"].get<bool>();
            }
            if (problem != nullptr) {
                const auto found = scene_index.find(shown.scene);
                if (found == scene_index.end()) {
                    return bad(where + ": the instance has no scene " + shown.scene);
                }
                const engine::Scene& scene = problem->scenes()[found->second];
                shown.has_detail = true;
                shown.location =
                    std::string(problem->locations()[scene.location.index()].external_id());
                for (const engine::ActorIdx actor : scene.actors) {
                    shown.actors.emplace_back(problem->actors()[actor.index()].external_id());
                }
            }
            view.days[day].slots.push_back(std::move(shown));
        }
    }

    if (const std::string wrong = read_dates(doc, days.size(), view); !wrong.empty()) {
        return bad(wrong);
    }
    if (const std::string wrong = read_validator(doc, view); !wrong.empty()) {
        return bad(wrong);
    }
    return view;
}

}  // namespace cuecut::cli
