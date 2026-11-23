#include "cuecut/engine/page_count.hpp"

#include <limits>

namespace cuecut::engine {

namespace {

constexpr std::int32_t kEighthsPerPage = 8;
// Largest whole-page count whose eighths (plus up to 7 more) still fit in int32.
constexpr std::int32_t kMaxWholePages = std::numeric_limits<std::int32_t>::max() / kEighthsPerPage;

Status bad_page_text(std::string_view text) {
    return Status::error(StatusCode::InvalidArgument,
                         "page count must be written as N, a/8 or N a/8 (a from 1 to 7)",
                         std::string{text});
}

// Decimal digits only, at most kMaxWholePages.
Result<std::int32_t> parse_whole_pages(std::string_view digits) {
    if (digits.empty()) {
        return bad_page_text(digits);
    }
    std::int32_t value = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return bad_page_text(digits);
        }
        const std::int32_t next = (value * 10) + (digit - '0');
        if (value > kMaxWholePages / 10 || next > kMaxWholePages) {
            return bad_page_text(digits);
        }
        value = next;
    }
    return value;
}

// Exactly "a/8" with a from 1 to 7. Returns a.
Result<std::int32_t> parse_fraction_eighths(std::string_view text) {
    constexpr std::size_t kFractionLength = 3;
    if (text.size() != kFractionLength || text[1] != '/' || text[2] != '8' || text[0] < '1' ||
        text[0] > '7') {
        return bad_page_text(text);
    }
    return text[0] - '0';
}

}  // namespace

Result<std::string> format_page_eighths(std::int32_t eighths) noexcept {
    if (eighths < 0) {
        return Status::error(StatusCode::InvalidArgument, "page count must be non-negative eighths",
                             "eighths=" + std::to_string(eighths));
    }
    const std::int32_t whole = eighths / kEighthsPerPage;
    const std::int32_t fraction = eighths % kEighthsPerPage;
    if (fraction == 0) {
        return std::to_string(whole);
    }
    const std::string fraction_text = std::to_string(fraction) + "/8";
    if (whole == 0) {
        return fraction_text;
    }
    return std::to_string(whole) + " " + fraction_text;
}

Result<std::int32_t> parse_page_eighths(std::string_view text) noexcept {
    if (text.find('/') == std::string_view::npos) {
        const Result<std::int32_t> whole = parse_whole_pages(text);
        if (!whole.ok()) {
            return bad_page_text(text);
        }
        return whole.value() * kEighthsPerPage;
    }

    const std::size_t space = text.find(' ');
    const bool has_whole = space != std::string_view::npos;
    const Result<std::int32_t> fraction =
        parse_fraction_eighths(has_whole ? text.substr(space + 1) : text);
    if (!fraction.ok()) {
        return bad_page_text(text);
    }
    if (!has_whole) {
        return fraction.value();
    }
    const Result<std::int32_t> whole = parse_whole_pages(text.substr(0, space));
    if (!whole.ok()) {
        return bad_page_text(text);
    }
    return (whole.value() * kEighthsPerPage) + fraction.value();
}

}  // namespace cuecut::engine
