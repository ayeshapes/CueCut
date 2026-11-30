#include "show_render.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "cuecut/validator/explain.hpp"

namespace cuecut::cli {

namespace {

// ANSI styles, used only when the caller asked for colour.
constexpr const char* kBold = "\x1b[1m";
constexpr const char* kYellow = "\x1b[33m";
constexpr const char* kRed = "\x1b[31m";
constexpr const char* kReset = "\x1b[0m";

std::string styled(const std::string& text, const char* style, bool color) {
    return color ? style + text + kReset : text;
}

std::string two_digits(std::int64_t value) {
    const std::string text = std::to_string(value);
    return text.size() < 2 ? "0" + text : text;
}

// "Day 3" for the day index 2. The number comes from explain::day_text, the one place that turns a
// DayIdx into a day number; only the first letter is raised here.
std::string day_title(std::size_t day_index) {
    std::string text = validator::explain::day_text(static_cast<std::int32_t>(day_index));
    if (!text.empty() && text.front() >= 'a' && text.front() <= 'z') {
        text.front() = static_cast<char>(text.front() - 'a' + 'A');
    }
    return text;
}

std::string join(const std::vector<std::string>& parts, const std::string& separator) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        out += (i == 0 ? "" : separator) + parts[i];
    }
    return out;
}

// "  09:00-10:00  S1 at LOC1 with A1, A2  [locked]"
std::string slot_line(const ShowSlot& slot, bool color) {
    std::string line =
        "  " + format_time(slot.start) + "-" + format_time(slot.end) + "  " + slot.scene;
    if (slot.has_detail) {
        line += " at " + slot.location;
        line += slot.actors.empty() ? " with no actors" : " with " + join(slot.actors, ", ");
    }
    if (slot.locked) {
        line += "  " + styled("[locked]", kYellow, color);
    }
    return line + "\n";
}

std::string violations_text(const std::vector<std::string>& messages, bool color) {
    if (messages.empty()) {
        return "The schedule is valid.\n";
    }
    std::string text = "The schedule has " + std::to_string(messages.size()) +
                       (messages.size() == 1 ? " violation" : " violations") + ":\n";
    for (const std::string& message : messages) {
        text += styled("  - " + message, kRed, color) + "\n";
    }
    return text;
}

}  // namespace

std::string format_time(std::int32_t minutes) {
    std::int64_t value = minutes;  // wide enough to negate any int32
    const bool negative = value < 0;
    if (negative) {
        value = -value;
    }
    return std::string(negative ? "-" : "") + two_digits(value / 60) + ":" + two_digits(value % 60);
}

std::string render_show(const ShowView& view, bool color) {
    std::string text;
    if (view.days.empty()) {
        text += "The schedule has no days.\n";
    }
    for (std::size_t i = 0; i < view.days.size(); ++i) {
        const ShowDay& day = view.days[i];
        text += i == 0 ? "" : "\n";
        std::string title = day_title(i);
        if (day.date) {
            title += " (" + *day.date + ")";
        }
        text += styled(title, kBold, color) + "\n";
        if (day.slots.empty()) {
            text += "  (no scenes)\n";
        }
        for (const ShowSlot& slot : day.slots) {
            text += slot_line(slot, color);
        }
    }
    if (view.violations) {
        text += "\n" + violations_text(*view.violations, color);
    }
    return text;
}

}  // namespace cuecut::cli
