#include "cuecut/engine/dynamic_bitset.hpp"

#include <algorithm>

namespace cuecut::engine {

namespace {
constexpr DynamicBitset::Word kAllOnes = ~DynamicBitset::Word{0};
}  // namespace

DynamicBitset::DynamicBitset(std::size_t size, bool value)
    : words_(word_count(size), value ? kAllOnes : Word{0}), size_(size) {
    clear_tail();
}

void DynamicBitset::clear_tail() noexcept {
    const std::size_t used = size_ % kBitsPerWord;
    if (used != 0) {
        words_.back() &= (Word{1} << used) - 1;
    }
}

void DynamicBitset::resize(std::size_t new_size, bool value) {
    if (value && new_size > size_ && size_ % kBitsPerWord != 0) {
        // Fill the rest of the current last word; its tail is 0 by the invariant.
        words_.back() |= kAllOnes << (size_ % kBitsPerWord);
    }
    words_.resize(word_count(new_size), value ? kAllOnes : Word{0});
    size_ = new_size;
    clear_tail();
}

void DynamicBitset::set_all() noexcept {
    std::fill(words_.begin(), words_.end(), kAllOnes);
    clear_tail();
}

void DynamicBitset::reset_all() noexcept { std::fill(words_.begin(), words_.end(), Word{0}); }

void DynamicBitset::flip_all() noexcept {
    for (Word& word : words_) {
        word = ~word;
    }
    clear_tail();
}

DynamicBitset& DynamicBitset::operator&=(const DynamicBitset& other) noexcept {
    check_same_size(other);
    for (std::size_t i = 0; i < words_.size(); ++i) {
        words_[i] &= other.words_[i];
    }
    return *this;
}

DynamicBitset& DynamicBitset::operator|=(const DynamicBitset& other) noexcept {
    check_same_size(other);
    for (std::size_t i = 0; i < words_.size(); ++i) {
        words_[i] |= other.words_[i];
    }
    return *this;
}

DynamicBitset& DynamicBitset::operator-=(const DynamicBitset& other) noexcept {
    check_same_size(other);
    for (std::size_t i = 0; i < words_.size(); ++i) {
        words_[i] &= ~other.words_[i];
    }
    return *this;
}

bool DynamicBitset::any() const noexcept {
    return std::any_of(words_.begin(), words_.end(), [](Word word) { return word != 0; });
}

bool DynamicBitset::all() const noexcept {
    if (words_.empty()) {
        return true;
    }
    // Every whole word must be full; the last word may be partial.
    for (std::size_t i = 0; i + 1 < words_.size(); ++i) {
        if (words_[i] != kAllOnes) {
            return false;
        }
    }
    const std::size_t used = size_ % kBitsPerWord;
    const Word last_full = used == 0 ? kAllOnes : (Word{1} << used) - 1;
    return words_.back() == last_full;
}

std::size_t DynamicBitset::count() const noexcept {
    std::size_t total = 0;
    for (const Word word : words_) {
        total += static_cast<std::size_t>(std::popcount(word));
    }
    return total;
}

}  // namespace cuecut::engine
