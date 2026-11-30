#include "render.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

namespace cuecut::cli {

std::string render_text(const std::vector<validator::Violation>& violations) {
    if (violations.empty()) {
        return "The schedule is valid.\n";
    }
    std::string text = "The schedule has " + std::to_string(violations.size()) +
                       (violations.size() == 1 ? " violation" : " violations") + ":\n";
    for (const validator::Violation& violation : violations) {
        text += "  - " + violation.explain + "\n";
    }
    return text;
}

std::string render_json(const std::vector<validator::Violation>& violations) {
    using json = nlohmann::json;
    json list = json::array();
    for (const validator::Violation& violation : violations) {
        json item = json::object();
        item["message"] = violation.explain;
        item["scene"] = violation.scene_id;
        item["tag"] = violation.tag;
        list.push_back(std::move(item));
    }
    json doc = json::object();
    doc["valid"] = violations.empty();
    doc["violation_count"] = violations.size();
    doc["violations"] = std::move(list);
    // `replace` keeps the output deterministic, and never throws, on text that is not UTF-8.
    return doc.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

}  // namespace cuecut::cli
