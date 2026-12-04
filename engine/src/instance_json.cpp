#include "cuecut/engine/instance_json.hpp"

#include <array>
#include <cstddef>
#include <exception>
#include <initializer_list>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "cuecut/engine/id_map.hpp"

namespace cuecut::engine {

namespace {

using nlohmann::json;

// ---- Names shared by load and dump -------------------------------------------------------------

constexpr std::array<std::string_view, 2> kInteriorExterior{"INTERIOR", "EXTERIOR"};
constexpr std::array<std::string_view, 2> kDayNight{"DAY", "NIGHT"};
// In Weekday value order.
constexpr std::array<std::string_view, 7> kWeekdays{"MONDAY", "TUESDAY",  "WEDNESDAY", "THURSDAY",
                                                    "FRIDAY", "SATURDAY", "SUNDAY"};

// ---- Reading -----------------------------------------------------------------------------------

Status json_error(StatusCode code, std::string message, const std::string& where) {
    return Status::error(code, std::move(message), "instance JSON: " + where);
}

// Keeps the first error. Readers carry on with placeholder values after it, and
// the caller discards everything read once an error is recorded.
class Errors {
public:
    [[nodiscard]] bool failed() const noexcept { return !status_.ok(); }
    [[nodiscard]] const Status& status() const noexcept { return status_; }

    void fail(StatusCode code, std::string message, const std::string& where) {
        if (!failed()) {
            status_ = json_error(code, std::move(message), where);
        }
    }
    void invalid(std::string message, const std::string& where) {
        fail(StatusCode::InvalidArgument, std::move(message), where);
    }
    // An error from a model's create(), prefixed with the field it came from.
    void model(const Status& status, const std::string& where) {
        fail(status.code(), status.message(),
             where + ": " + status.context().value_or("invalid value"));
    }

private:
    Status status_;
};

std::int32_t to_integer(Errors& errors, const json& value, const std::string& where) {
    using Limits = std::numeric_limits<std::int32_t>;
    // A float such as 60.0 is not an integer here, and neither is a boolean.
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number <= static_cast<std::uint64_t>(Limits::max())) {
            return static_cast<std::int32_t>(number);
        }
    } else if (value.is_number_integer()) {
        const auto number = value.get<std::int64_t>();
        if (number >= Limits::min() && number <= Limits::max()) {
            return static_cast<std::int32_t>(number);
        }
    }
    errors.invalid("field must be a 32-bit integer", where);
    return 0;
}

std::string to_text(Errors& errors, const json& value, const std::string& where) {
    if (!value.is_string()) {
        errors.invalid("field must be a string", where);
        return {};
    }
    return value.get<std::string>();
}

// One JSON object and its path. Construction rejects a value that is not an
// object and any field outside `known`.
class Object {
public:
    Object(Errors& errors, const json& value, std::string path,
           std::initializer_list<std::string_view> known)
        : errors_(errors), value_(value), path_(std::move(path)) {
        if (!value_.is_object()) {
            errors_.invalid("field must be an object", path_.empty() ? "(root)" : path_);
            return;
        }
        const std::set<std::string_view> names(known);
        for (const auto& item : value_.items()) {
            if (!names.contains(item.key())) {
                errors_.invalid("unknown field", path_of(item.key()));
            }
        }
    }

    [[nodiscard]] std::string path_of(std::string_view name) const {
        return path_.empty() ? std::string(name) : path_ + "." + std::string(name);
    }

    // nullptr when absent.
    [[nodiscard]] const json* find(const char* name) const {
        if (!value_.is_object()) {
            return nullptr;
        }
        const auto found = value_.find(name);
        return found == value_.end() ? nullptr : &*found;
    }
    // nullptr, with an error recorded, when absent.
    [[nodiscard]] const json* require(const char* name) const {
        const json* found = find(name);
        if (found == nullptr) {
            errors_.invalid("required field is missing", path_of(name));
        }
        return found;
    }

    [[nodiscard]] std::int32_t integer(const char* name) const {
        const json* found = require(name);
        return found == nullptr ? 0 : to_integer(errors_, *found, path_of(name));
    }
    [[nodiscard]] std::optional<std::int32_t> optional_integer(const char* name) const {
        const json* found = find(name);
        if (found == nullptr) {
            return std::nullopt;
        }
        return to_integer(errors_, *found, path_of(name));
    }
    [[nodiscard]] std::int32_t integer_or_zero(const char* name) const {
        return optional_integer(name).value_or(0);
    }
    [[nodiscard]] std::string text(const char* name) const {
        const json* found = require(name);
        return found == nullptr ? std::string{} : to_text(errors_, *found, path_of(name));
    }
    [[nodiscard]] std::string text_or_empty(const char* name) const {
        const json* found = find(name);
        return found == nullptr ? std::string{} : to_text(errors_, *found, path_of(name));
    }
    [[nodiscard]] bool boolean_or_false(const char* name) const {
        const json* found = find(name);
        if (found == nullptr) {
            return false;
        }
        if (!found->is_boolean()) {
            errors_.invalid("field must be a boolean", path_of(name));
            return false;
        }
        return found->get<bool>();
    }
    // The position of the string in `names`.
    template <std::size_t N>
    [[nodiscard]] std::size_t choice(const char* name,
                                     const std::array<std::string_view, N>& names) const {
        const std::string value = text(name);
        for (std::size_t i = 0; i < N; ++i) {
            if (names[i] == value) {
                return i;
            }
        }
        std::string allowed;
        for (const std::string_view candidate : names) {
            allowed += (allowed.empty() ? "" : ", ") + std::string(candidate);
        }
        errors_.invalid("field must be one of " + allowed, path_of(name));
        return 0;
    }

    // `read(element, path)` for each element of a required array.
    template <typename Read>
    void list(const char* name, const Read& read) const {
        if (require(name) != nullptr) {
            list_or_empty(name, read);
        }
    }
    // The same for an optional array: absent means empty.
    template <typename Read>
    void list_or_empty(const char* name, const Read& read) const {
        const json* found = find(name);
        if (found == nullptr) {
            return;
        }
        if (!found->is_array()) {
            errors_.invalid("field must be an array", path_of(name));
            return;
        }
        for (std::size_t i = 0; i < found->size(); ++i) {
            read((*found)[i], path_of(name) + "[" + std::to_string(i) + "]");
        }
    }

private:
    Errors& errors_;
    const json& value_;
    std::string path_;
};

// An empty range is rejected, not passed on: normalization would drop it, and a
// restriction list emptied that way means "no restriction".
auto day_ranges(Errors& errors, std::vector<DayRange>& out) {
    return [&errors, &out](const json& value, const std::string& path) {
        const Object object(errors, value, path, {"start_day", "end_day"});
        // Read in document order: function arguments have no defined evaluation order.
        const DayIdx start{object.integer("start_day")};
        const DayIdx end{object.integer("end_day")};
        const Result<DayRange> range = DayRange::create(start, end);
        if (!range.ok() || range.value().empty()) {
            errors.invalid("day range must satisfy 0 <= start_day < end_day", path);
            return;  // the document is rejected, so the range is never used
        }
        out.push_back(range.value());
    };
}

auto minute_windows(Errors& errors, std::vector<Interval>& out) {
    return [&errors, &out](const json& value, const std::string& path) {
        const Object object(errors, value, path, {"start_minute", "end_minute"});
        const Minute start{object.integer("start_minute")};
        const Minute end{object.integer("end_minute")};
        const Result<Interval> window = Interval::create(start, end);
        if (!window.ok() || window.value().empty()) {
            errors.invalid("time window must satisfy 0 <= start_minute < end_minute <= 1440", path);
            return;  // the document is rejected, so the window is never used
        }
        out.push_back(window.value());
    };
}

// Working hours for the calendar, from raw minutes. A bad window is reported exactly as
// ProductionCalendar::create reported it when it was handed the raw numbers: the window's own
// message, with "production calendar: <where>: start=..., end=..." as the detail.
std::optional<Interval> calendar_hours(Errors& errors, const std::string& what,
                                       const std::string& where, std::int32_t start,
                                       std::int32_t end, const std::string& path) {
    Result<Interval> window = make_interval(start, end, what, /*allow_empty=*/false);
    if (!window.ok()) {
        const Status& status = window.status();
        errors.model(
            Status::error(status.code(), status.message(),
                          "production calendar: " + where + ": " + status.context().value_or("")),
            path);
        return std::nullopt;
    }
    return std::move(window).value();
}

std::optional<DaylightWindow> read_daylight(Errors& errors, const Object& parent) {
    const json* value = parent.find("daylight");
    if (value == nullptr) {
        return std::nullopt;
    }
    const Object object(errors, *value, parent.path_of("daylight"),
                        {"minutes_after_sunrise", "minutes_before_sunset"});
    return DaylightWindow{object.integer_or_zero("minutes_after_sunrise"),
                          object.integer_or_zero("minutes_before_sunset")};
}

std::optional<ProductionCalendar> read_calendar(Errors& errors, const json& value) {
    const std::string path = "production_calendar";
    const Object object(
        errors, value, path,
        {"day_zero_weekday", "weekly_hours", "non_working_dates", "exceptional_working_days",
         "meal_breaks", "max_daily_working_minutes", "overtime_limit_minutes",
         "min_turnaround_minutes", "buffers", "daylight_periods"});
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = static_cast<Weekday>(object.choice("day_zero_weekday", kWeekdays));
    object.list_or_empty("weekly_hours", [&](const json& entry, const std::string& where) {
        const Object hours(errors, entry, where, {"weekday", "start_minute", "end_minute"});
        const auto weekday = static_cast<Weekday>(hours.choice("weekday", kWeekdays));
        const std::int32_t start = hours.integer("start_minute");
        const std::int32_t end = hours.integer("end_minute");
        const std::string name{weekday_name(weekday)};
        if (const std::optional<Interval> window = calendar_hours(
                errors, name + " working hours", "weekday=" + name, start, end, path)) {
            spec.weekly_hours.push_back({weekday, *window});
        }
    });
    object.list_or_empty("non_working_dates", day_ranges(errors, spec.non_working_dates));
    object.list_or_empty(
        "exceptional_working_days", [&](const json& entry, const std::string& where) {
            const Object day(errors, entry, where, {"day", "start_minute", "end_minute"});
            const DayIdx index{day.integer("day")};
            const std::int32_t start = day.integer("start_minute");
            const std::int32_t end = day.integer("end_minute");
            const std::string number = std::to_string(index.value());
            if (const std::optional<Interval> window =
                    calendar_hours(errors, "exceptional working hours on day " + number,
                                   "day=" + number, start, end, path)) {
                spec.exceptional_working_days.push_back({index, *window});
            }
        });
    object.list_or_empty("meal_breaks", [&](const json& entry, const std::string& where) {
        const Object meal(errors, entry, where,
                          {"earliest_start_minute", "latest_start_minute", "length_minutes"});
        spec.meal_breaks.push_back({meal.integer("earliest_start_minute"),
                                    meal.integer("latest_start_minute"),
                                    meal.integer("length_minutes")});
    });
    object.list_or_empty("daylight_periods", [&](const json& entry, const std::string& where) {
        const Object period(errors, entry, where,
                            {"start_day", "end_day", "sunrise_minute", "sunset_minute"});
        // Read in document order: function arguments have no defined evaluation order.
        const DayIdx first{period.integer("start_day")};
        const DayIdx end{period.integer("end_day")};
        const std::int32_t sunrise = period.integer("sunrise_minute");
        const std::int32_t sunset = period.integer("sunset_minute");
        const Result<DayRange> days = DayRange::create(first, end);
        if (!days.ok() || days.value().empty()) {
            errors.invalid("day range must satisfy 0 <= start_day < end_day", where);
            return;  // the document is rejected, so the period is never used
        }
        const std::string text =
            "days " + std::to_string(first.value()) + " to " + std::to_string(end.value());
        if (const std::optional<Interval> light =
                calendar_hours(errors, "daylight on " + text, text, sunrise, sunset, path)) {
            spec.daylight_periods.push_back({days.value(), *light});
        }
    });
    spec.max_daily_working_minutes = object.optional_integer("max_daily_working_minutes");
    spec.overtime_limit_minutes = object.integer_or_zero("overtime_limit_minutes");
    spec.min_turnaround_minutes = object.integer_or_zero("min_turnaround_minutes");
    if (const json* buffers = object.find("buffers"); buffers != nullptr) {
        const Object inner(errors, *buffers, object.path_of("buffers"),
                           {"setup_minutes", "transition_minutes"});
        spec.buffers = {inner.integer_or_zero("setup_minutes"),
                        inner.integer_or_zero("transition_minutes")};
    }
    if (errors.failed()) {
        return std::nullopt;
    }
    Result<ProductionCalendar> calendar = ProductionCalendar::create(std::move(spec));
    if (!calendar.ok()) {
        errors.model(calendar.status(), path);
        return std::nullopt;
    }
    return std::move(calendar).value();
}

// Adds `id` to `ids`; a repeated or empty id is an error at `where`.
template <typename IdxT>
void register_id(Errors& errors, IdMap<IdxT>& ids, const std::string& id,
                 const std::string& where) {
    const Result<IdxT> added = ids.insert(id);
    if (!added.ok()) {
        errors.fail(added.status().code(), added.status().message(), where + ": '" + id + "'");
    }
}

// The index of the entity called `id`; NotFound at `where` otherwise.
template <typename IdxT>
IdxT resolve(Errors& errors, const IdMap<IdxT>& ids, const std::string& id, const char* kind,
             const std::string& where) {
    const Result<IdxT> found = ids.find(id);
    if (!found.ok()) {
        errors.fail(StatusCode::NotFound, std::string("unknown ") + kind + " id",
                    where + ": '" + id + "'");
        return IdxT{};
    }
    return found.value();
}

void read_location(Errors& errors, const json& value, const std::string& path,
                   IdMap<LocationIdx>& ids, std::vector<Location>& out) {
    const Object object(errors, value, path,
                        {"id", "name", "address", "availability", "permit", "setup_minutes",
                         "daylight", "rate_card_ref"});
    Location::Spec spec;
    spec.external_id = object.text("id");
    spec.name = object.text_or_empty("name");
    spec.address = object.text_or_empty("address");
    object.list("availability", day_ranges(errors, spec.availability));
    if (const json* permit = object.find("permit"); permit != nullptr) {
        const Object inner(errors, *permit, object.path_of("permit"),
                           {"permitted_dates", "time_windows"});
        inner.list_or_empty("permitted_dates", day_ranges(errors, spec.permit.permitted_dates));
        inner.list_or_empty("time_windows", minute_windows(errors, spec.permit.time_windows));
    }
    spec.setup_minutes = object.optional_integer("setup_minutes");
    spec.daylight = read_daylight(errors, object);
    spec.rate_card_ref = object.text_or_empty("rate_card_ref");
    if (errors.failed()) {
        return;
    }
    register_id(errors, ids, spec.external_id, object.path_of("id"));
    Result<Location> location = Location::create(std::move(spec));
    if (!location.ok()) {
        errors.model(location.status(), path);
        return;
    }
    out.push_back(std::move(location).value());
}

void read_actor(Errors& errors, const json& value, const std::string& path, IdMap<ActorIdx>& ids,
                std::vector<Actor>& out) {
    const Object object(errors, value, path,
                        {"id", "name", "availability", "contract_start_day", "contract_stop_day",
                         "rate_card_ref", "drop_and_pickup"});
    Actor::Spec spec;
    spec.external_id = object.text("id");
    spec.name = object.text_or_empty("name");
    object.list("availability", day_ranges(errors, spec.availability));
    if (const auto day = object.optional_integer("contract_start_day"); day.has_value()) {
        spec.contract_start = DayIdx{*day};
    }
    if (const auto day = object.optional_integer("contract_stop_day"); day.has_value()) {
        spec.contract_stop = DayIdx{*day};
    }
    spec.rate_card_ref = object.text_or_empty("rate_card_ref");
    if (const json* drop = object.find("drop_and_pickup"); drop != nullptr) {
        const Object inner(errors, *drop, object.path_of("drop_and_pickup"),
                           {"allowed", "pickup_fee_ref"});
        spec.drop_and_pickup = {inner.boolean_or_false("allowed"),
                                inner.text_or_empty("pickup_fee_ref")};
    }
    if (errors.failed()) {
        return;
    }
    register_id(errors, ids, spec.external_id, object.path_of("id"));
    Result<Actor> actor = Actor::create(std::move(spec));
    if (!actor.ok()) {
        errors.model(actor.status(), path);
        return;
    }
    out.push_back(std::move(actor).value());
}

struct Ids {
    IdMap<SceneIdx> scenes;
    IdMap<ActorIdx> actors;
    IdMap<LocationIdx> locations;
};

// Registers every scene id first, so a dependency may name a later scene. A scene
// without a string id is skipped here and reported by read_scene.
void register_scene_ids(Errors& errors, const json& root, IdMap<SceneIdx>& ids) {
    const auto scenes = root.find("scenes");
    if (scenes == root.end() || !scenes->is_array()) {
        return;
    }
    for (std::size_t i = 0; i < scenes->size(); ++i) {
        const json& scene = (*scenes)[i];
        const auto id = scene.is_object() ? scene.find("id") : scene.end();
        if (scene.is_object() && id != scene.end() && id->is_string()) {
            register_id(errors, ids, id->get<std::string>(),
                        "scenes[" + std::to_string(i) + "].id");
        }
    }
}

Scene read_scene(Errors& errors, const json& value, const std::string& path, const Ids& ids) {
    const Object object(errors, value, path,
                        {"id", "description", "location_id", "actor_ids", "page_eighths",
                         "interior_exterior", "day_night", "duration_minutes", "priority",
                         "date_restrictions", "daylight", "special_requirements", "dependencies"});
    Scene scene;
    scene.external_id = object.text("id");
    scene.description = object.text_or_empty("description");
    scene.location = resolve(errors, ids.locations, object.text("location_id"), "location",
                             object.path_of("location_id"));
    object.list("actor_ids", [&](const json& entry, const std::string& where) {
        scene.actors.push_back(
            resolve(errors, ids.actors, to_text(errors, entry, where), "actor", where));
    });
    scene.page_eighths = object.integer("page_eighths");
    scene.interior_exterior =
        static_cast<InteriorExterior>(object.choice("interior_exterior", kInteriorExterior));
    scene.day_night = static_cast<DayNight>(object.choice("day_night", kDayNight));
    scene.duration_minutes = object.integer("duration_minutes");
    scene.priority = object.integer("priority");
    if (const json* dates = object.find("date_restrictions"); dates != nullptr) {
        const Object inner(errors, *dates, object.path_of("date_restrictions"),
                           {"permitted", "prohibited"});
        inner.list_or_empty("permitted", day_ranges(errors, scene.date_restrictions.permitted));
        inner.list_or_empty("prohibited", day_ranges(errors, scene.date_restrictions.prohibited));
    }
    scene.daylight = read_daylight(errors, object);
    object.list_or_empty("special_requirements", [&](const json& entry, const std::string& where) {
        scene.special_requirements.push_back(to_text(errors, entry, where));
    });
    object.list_or_empty("dependencies", [&](const json& entry, const std::string& where) {
        scene.dependencies.push_back(
            resolve(errors, ids.scenes, to_text(errors, entry, where), "scene", where));
    });
    return scene;
}

// `calendar` maps day indices to dates for the API. The engine knows no dates
// (ADR 0002), so its shape is checked and its content is not used.
void check_calendar_mapping(Errors& errors, const Object& root) {
    if (const json* value = root.find("calendar"); value != nullptr) {
        const Object mapping(errors, *value, "calendar", {"start_date", "time_zone"});
        static_cast<void>(mapping.text("start_date"));
        static_cast<void>(mapping.text("time_zone"));
    }
}

// `shooting_days` is the calendar's working days spelled out for the API. When
// given it must say exactly what the production calendar says.
void check_shooting_days(Errors& errors, const Object& root, const ProductionCalendar& calendar,
                         std::int32_t day_count) {
    std::int32_t count = 0;
    root.list_or_empty("shooting_days", [&](const json& value, const std::string& path) {
        const Object object(errors, value, path,
                            {"day", "date", "working", "start_minute", "end_minute"});
        const std::int32_t day = count++;
        if (object.integer("day") != day) {
            errors.invalid("entry i must describe day i", object.path_of("day"));
        }
        static_cast<void>(object.text_or_empty("date"));  // display only
        static_cast<void>(object.require("working"));
        const std::vector<Interval> hours = calendar.windows_for_day(DayIdx{day});
        if (object.boolean_or_false("working") != !hours.empty()) {
            errors.invalid("working disagrees with production_calendar", path + ".working");
        }
        const auto check = [&](const char* name, std::optional<std::int32_t> expected) {
            if (object.optional_integer(name) != expected) {
                errors.invalid("hours disagree with production_calendar", object.path_of(name));
            }
        };
        check("start_minute",
              hours.empty() ? std::nullopt : std::optional{hours.front().start().value()});
        check("end_minute",
              hours.empty() ? std::nullopt : std::optional{hours.front().end().value()});
    });
    if (root.find("shooting_days") != nullptr && count != day_count) {
        errors.invalid("there must be one entry per day of the horizon", "shooting_days");
    }
}

// Parses `text`, refusing duplicate keys: the parser would keep only the last
// value, silently losing the others.
Result<json> parse_strictly(std::string_view text) {
    std::vector<std::set<std::string>> open_objects;
    std::string duplicate;
    const auto watch = [&](int /*depth*/, json::parse_event_t event, json& parsed) {
        if (event == json::parse_event_t::object_start) {
            open_objects.emplace_back();
        } else if (event == json::parse_event_t::object_end) {
            open_objects.pop_back();
        } else if (event == json::parse_event_t::key) {
            const auto key = parsed.get<std::string>();
            if (!open_objects.back().insert(key).second && duplicate.empty()) {
                duplicate = key;
            }
        }
        return true;
    };
    json document = json::parse(text.begin(), text.end(), watch, /*allow_exceptions=*/false);
    if (document.is_discarded()) {
        return json_error(StatusCode::InvalidArgument, "text is not valid JSON", "(root)");
    }
    if (!duplicate.empty()) {
        return json_error(StatusCode::InvalidArgument, "duplicate field", "'" + duplicate + "'");
    }
    return document;
}

// ---- Writing -----------------------------------------------------------------------------------

void put_text(json& object, const char* name, const std::string& value) {
    if (!value.empty()) {
        object[name] = value;
    }
}

json ranges_json(const std::vector<DayRange>& ranges) {
    json result = json::array();
    for (const DayRange& range : ranges) {
        result.push_back({{"start_day", range.start().value()}, {"end_day", range.end().value()}});
    }
    return result;
}

void put_ranges(json& object, const char* name, const std::vector<DayRange>& ranges) {
    if (!ranges.empty()) {
        object[name] = ranges_json(ranges);
    }
}

json window_json(const Interval& window) {
    return {{"start_minute", window.start().value()}, {"end_minute", window.end().value()}};
}

void put_daylight(json& object, const std::optional<DaylightWindow>& daylight) {
    if (daylight.has_value()) {
        object["daylight"] = {{"minutes_after_sunrise", daylight->minutes_after_sunrise},
                              {"minutes_before_sunset", daylight->minutes_before_sunset}};
    }
}

json calendar_json(const ProductionCalendar& calendar) {
    const auto weekday = [](Weekday day) { return kWeekdays[static_cast<std::size_t>(day)]; };
    json result;
    result["day_zero_weekday"] = weekday(calendar.day_zero_weekday());
    for (const WeekdayHours& entry : calendar.weekly_hours()) {
        json hours = window_json(entry.hours);
        hours["weekday"] = weekday(entry.weekday);
        result["weekly_hours"].push_back(std::move(hours));
    }
    put_ranges(result, "non_working_dates", calendar.non_working_dates());
    for (const ExceptionalWorkingDay& entry : calendar.exceptional_working_days()) {
        json day = window_json(entry.hours);
        day["day"] = entry.day.value();
        result["exceptional_working_days"].push_back(std::move(day));
    }
    for (const MealBreak& meal : calendar.meal_breaks()) {
        result["meal_breaks"].push_back({{"earliest_start_minute", meal.earliest_start},
                                         {"latest_start_minute", meal.latest_start},
                                         {"length_minutes", meal.length_minutes}});
    }
    for (const DaylightPeriod& period : calendar.daylight_periods()) {
        result["daylight_periods"].push_back({{"start_day", period.days.start().value()},
                                              {"end_day", period.days.end().value()},
                                              {"sunrise_minute", period.daylight.start().value()},
                                              {"sunset_minute", period.daylight.end().value()}});
    }
    if (calendar.max_daily_working_minutes().has_value()) {
        result["max_daily_working_minutes"] = *calendar.max_daily_working_minutes();
    }
    if (calendar.overtime_limit_minutes() != 0) {
        result["overtime_limit_minutes"] = calendar.overtime_limit_minutes();
    }
    if (calendar.min_turnaround_minutes() != 0) {
        result["min_turnaround_minutes"] = calendar.min_turnaround_minutes();
    }
    const SetupBuffers& buffers = calendar.buffers();
    if (buffers.setup_minutes != 0 || buffers.transition_minutes != 0) {
        result["buffers"] = {{"setup_minutes", buffers.setup_minutes},
                             {"transition_minutes", buffers.transition_minutes}};
    }
    return result;
}

json location_json(const Location& location) {
    json result{{"id", location.external_id()},
                {"availability", ranges_json(location.availability())}};
    put_text(result, "name", location.name());
    put_text(result, "address", location.address());
    json permit = json::object();
    put_ranges(permit, "permitted_dates", location.permit().permitted_dates);
    for (const Interval& window : location.permit().time_windows) {
        permit["time_windows"].push_back(window_json(window));
    }
    if (!permit.empty()) {
        result["permit"] = std::move(permit);
    }
    if (const auto& setup = location.stated_setup_minutes(); setup.has_value()) {
        result["setup_minutes"] = *setup;
    }
    put_daylight(result, location.daylight());
    put_text(result, "rate_card_ref", location.rate_card_ref());
    return result;
}

json actor_json(const Actor& actor) {
    json result{{"id", actor.external_id()}, {"availability", ranges_json(actor.availability())}};
    put_text(result, "name", actor.name());
    if (const auto& day = actor.contract_start(); day.has_value()) {
        result["contract_start_day"] = day->value();
    }
    if (const auto& day = actor.contract_stop(); day.has_value()) {
        result["contract_stop_day"] = day->value();
    }
    put_text(result, "rate_card_ref", actor.rate_card_ref());
    const DropAndPickupPolicy& drop = actor.drop_and_pickup();
    if (drop.allowed || !drop.pickup_fee_ref.empty()) {
        json policy{{"allowed", drop.allowed}};
        put_text(policy, "pickup_fee_ref", drop.pickup_fee_ref);
        result["drop_and_pickup"] = std::move(policy);
    }
    return result;
}

// Every index in a built ProblemInstance refers to an existing entity.
json scene_json(const Scene& scene, const ProblemInstance& instance) {
    json result{
        {"id", scene.external_id},
        {"location_id", instance.locations()[scene.location.index()].external_id()},
        {"actor_ids", json::array()},
        {"page_eighths", scene.page_eighths},
        {"interior_exterior", kInteriorExterior[static_cast<std::size_t>(scene.interior_exterior)]},
        {"day_night", kDayNight[static_cast<std::size_t>(scene.day_night)]},
        {"duration_minutes", scene.duration_minutes},
        {"priority", scene.priority}};
    for (const ActorIdx actor : scene.actors) {
        result["actor_ids"].push_back(instance.actors()[actor.index()].external_id());
    }
    put_text(result, "description", scene.description);
    json dates = json::object();
    put_ranges(dates, "permitted", scene.date_restrictions.permitted);
    put_ranges(dates, "prohibited", scene.date_restrictions.prohibited);
    if (!dates.empty()) {
        result["date_restrictions"] = std::move(dates);
    }
    put_daylight(result, scene.daylight);
    if (!scene.special_requirements.empty()) {
        result["special_requirements"] = scene.special_requirements;
    }
    for (const SceneIdx dependency : scene.dependencies) {
        result["dependencies"].push_back(instance.scenes()[dependency.index()].external_id);
    }
    return result;
}

template <typename IdxT, typename Items, typename IdOf>
Status check_unique_ids(const Items& items, const char* list, const IdOf& id_of) {
    IdMap<IdxT> ids;
    for (const auto& item : items) {
        const Result<IdxT> added = ids.insert(id_of(item));
        if (!added.ok()) {
            return json_error(added.status().code(), added.status().message(),
                              std::string(list) + ": '" + id_of(item) + "'");
        }
    }
    return Status{};
}

Status check_dumpable(const ProblemInstance& instance) {
    if (instance.day_count() > kMaxInstanceDayCount) {
        return json_error(StatusCode::InvalidArgument, "day count is more than the format carries",
                          "day_count=" + std::to_string(instance.day_count()));
    }
    const auto id = [](const auto& entity) -> const std::string& { return entity.external_id(); };
    if (Status status = check_unique_ids<LocationIdx>(instance.locations(), "locations", id);
        !status.ok()) {
        return status;
    }
    if (Status status = check_unique_ids<ActorIdx>(instance.actors(), "actors", id); !status.ok()) {
        return status;
    }
    return check_unique_ids<SceneIdx>(
        instance.scenes(), "scenes",
        [](const Scene& scene) -> const std::string& { return scene.external_id; });
}

Result<ProblemInstance> load_document(std::string_view text) {
    const Result<json> document = parse_strictly(text);
    if (!document.ok()) {
        return document.status();
    }
    Errors errors;
    const Object root(errors, document.value(), "",
                      {"$comment", "calendar", "shooting_days", "day_count", "production_calendar",
                       "scenes", "actors", "locations"});
    const std::int32_t day_count = root.integer("day_count");
    if (day_count < 0 || day_count > kMaxInstanceDayCount) {
        errors.invalid("day count must be 0.." + std::to_string(kMaxInstanceDayCount), "day_count");
    }
    std::optional<ProductionCalendar> calendar;
    if (const json* value = root.require("production_calendar"); value != nullptr) {
        calendar = read_calendar(errors, *value);
    }

    Ids ids;
    std::vector<Location> locations;
    root.list("locations", [&](const json& value, const std::string& path) {
        read_location(errors, value, path, ids.locations, locations);
    });
    std::vector<Actor> actors;
    root.list("actors", [&](const json& value, const std::string& path) {
        read_actor(errors, value, path, ids.actors, actors);
    });
    std::vector<Scene> scenes;
    if (!errors.failed()) {
        register_scene_ids(errors, document.value(), ids.scenes);
    }
    root.list("scenes", [&](const json& value, const std::string& path) {
        scenes.push_back(read_scene(errors, value, path, ids));
    });

    check_calendar_mapping(errors, root);
    if (errors.failed() || !calendar.has_value()) {
        return errors.status();
    }
    check_shooting_days(errors, root, *calendar, day_count);
    if (errors.failed()) {
        return errors.status();
    }
    return ProblemInstance::create({std::move(scenes), std::move(actors), std::move(locations),
                                    std::move(*calendar), day_count});
}

Result<std::string> dump_document(const ProblemInstance& instance) {
    if (Status status = check_dumpable(instance); !status.ok()) {
        return status;
    }
    json document{{"day_count", instance.day_count()},
                  {"production_calendar", calendar_json(instance.calendar())},
                  {"locations", json::array()},
                  {"actors", json::array()},
                  {"scenes", json::array()}};
    for (const Location& location : instance.locations()) {
        document["locations"].push_back(location_json(location));
    }
    for (const Actor& actor : instance.actors()) {
        document["actors"].push_back(actor_json(actor));
    }
    for (const Scene& scene : instance.scenes()) {
        document["scenes"].push_back(scene_json(scene, instance));
    }
    return document.dump(2) + "\n";
}

}  // namespace

// nlohmann can throw; nothing may leave the engine (docs/specs/errors.md).

Result<ProblemInstance> load_instance_json(std::string_view text) noexcept {
    try {
        return load_document(text);
    } catch (const std::exception& error) {
        return json_error(StatusCode::Internal, "loading failed", error.what());
    }
}

Result<std::string> dump_instance_json(const ProblemInstance& instance) noexcept {
    try {
        return dump_document(instance);
    } catch (const json::type_error&) {
        // The one way dumping a built instance throws: nlohmann rejects the bytes.
        return json_error(StatusCode::InvalidArgument, "a string is not valid UTF-8", "(dump)");
    } catch (const std::exception& error) {
        return json_error(StatusCode::Internal, "dumping failed", error.what());
    }
}

}  // namespace cuecut::engine
