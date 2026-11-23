#include "cuecut/engine/id_table.hpp"

namespace cuecut::engine {

void IdTable::reserve(std::size_t capacity) {
    ids_.reserve(capacity);
    index_.reserve(capacity);
}

Result<std::int32_t> IdTable::insert(std::string_view external_id) {
    if (external_id.empty()) {
        return Status::error(StatusCode::InvalidArgument, "external id must not be empty");
    }
    if (contains(external_id)) {
        return Status::error(StatusCode::AlreadyExists, "duplicate external id",
                             std::string{external_id});
    }
    const auto index = static_cast<std::int32_t>(ids_.size());
    ids_.emplace_back(external_id);
    index_.emplace(ids_.back(), index);
    return index;
}

Result<std::int32_t> IdTable::find(std::string_view external_id) const {
    const auto found = index_.find(external_id);
    if (found == index_.end()) {
        return Status::error(StatusCode::NotFound, "unknown external id", std::string{external_id});
    }
    return found->second;
}

Result<std::string_view> IdTable::external_id(std::int32_t index) const {
    if (index < 0 || static_cast<std::size_t>(index) >= ids_.size()) {
        return Status::error(StatusCode::NotFound, "index out of range",
                             "index=" + std::to_string(index));
    }
    return std::string_view{ids_[static_cast<std::size_t>(index)]};
}

bool IdTable::contains(std::string_view external_id) const {
    return index_.find(external_id) != index_.end();
}

}  // namespace cuecut::engine
