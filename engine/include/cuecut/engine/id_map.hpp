#pragma once

#include <cstddef>
#include <string_view>
#include <type_traits>

#include "cuecut/engine/id_table.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// Maps external string ids (from files or the database) to dense typed indices
// in insertion order, with reverse lookup. The first id gets index 0, the next
// 1, and so on; an index never changes once assigned. Duplicates are rejected.
//
//   IdMap<SceneIdx> scenes;
//   scenes.reserve(500);
//   const Result<SceneIdx> idx = scenes.insert("S-101");
//
// Memory: ids are stored twice (once per direction). External ids are short
// in practice, so this is cheap; call reserve() up front to avoid rehashing.
template <typename IdxT>
class IdMap {
    static_assert(std::is_same_v<typename IdxT::ValueType, std::int32_t>,
                  "IdMap<IdxT> requires an Idx<Tag> type");

public:
    void reserve(std::size_t capacity) { table_.reserve(capacity); }

    // InvalidArgument for an empty id, AlreadyExists for a duplicate (the map is unchanged).
    [[nodiscard]] Result<IdxT> insert(std::string_view external_id) {
        const Result<std::int32_t> index = table_.insert(external_id);
        if (!index.ok()) {
            return index.status();
        }
        return IdxT{index.value()};
    }

    // NotFound if the id is unknown.
    [[nodiscard]] Result<IdxT> find(std::string_view external_id) const {
        const Result<std::int32_t> index = table_.find(external_id);
        if (!index.ok()) {
            return index.status();
        }
        return IdxT{index.value()};
    }

    // Reverse lookup. NotFound for an invalid or out-of-range index.
    // The view is valid until the next insert() or reserve().
    [[nodiscard]] Result<std::string_view> external_id(IdxT idx) const {
        return table_.external_id(idx.value());
    }

    [[nodiscard]] bool contains(std::string_view external_id) const {
        return table_.contains(external_id);
    }
    [[nodiscard]] std::size_t size() const noexcept { return table_.size(); }
    [[nodiscard]] bool empty() const noexcept { return table_.size() == 0; }

private:
    IdTable table_;
};

}  // namespace cuecut::engine
