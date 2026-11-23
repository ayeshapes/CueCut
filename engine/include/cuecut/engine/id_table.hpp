#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// Untyped core of IdMap: external string id <-> dense index in insertion order.
// Implementation detail; use IdMap<IdxT>.
class IdTable {
public:
    // Pre-allocates room for `capacity` ids in both directions.
    void reserve(std::size_t capacity);

    // Adds an id and returns its index (the previous size()).
    // InvalidArgument for an empty id, AlreadyExists for a duplicate.
    [[nodiscard]] Result<std::int32_t> insert(std::string_view external_id);

    // NotFound if the id was never inserted.
    [[nodiscard]] Result<std::int32_t> find(std::string_view external_id) const;

    // Reverse lookup. NotFound if the index is negative or >= size().
    // The view is valid until the next insert() or reserve().
    [[nodiscard]] Result<std::string_view> external_id(std::int32_t index) const;

    [[nodiscard]] bool contains(std::string_view external_id) const;
    [[nodiscard]] std::size_t size() const noexcept { return ids_.size(); }

private:
    struct StringHash {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept {
            return std::hash<std::string_view>{}(text);
        }
    };

    // Forward lookup only; its iteration order is never exposed.
    std::unordered_map<std::string, std::int32_t, StringHash, std::equal_to<>> index_;
    // Reverse lookup and insertion order.
    std::vector<std::string> ids_;
};

}  // namespace cuecut::engine
