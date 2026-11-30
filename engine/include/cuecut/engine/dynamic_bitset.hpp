#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <vector>

namespace cuecut::engine {

// A resizable set of bits stored in 64-bit words: availability by day, scene
// sets, conflict masks. Bit i lives in word i / 64 at position i % 64.
//
// Invariant: every bit at or beyond size() (the unused tail of the last word)
// is 0. Every mutator keeps it, so operator==, count(), any() and all() can
// work on whole words without masking.
//
// Contract: an index must be < size() and two operands of a binary operation
// must have the same size. A violation is a programming error and terminates
// (docs/specs/errors.md rule 6), like Result::value() on an error; it is never
// silently ignored, truncated or padded.
class DynamicBitset {
public:
    using Word = std::uint64_t;
    static constexpr std::size_t kBitsPerWord = 64;

    // An empty bitset (size 0).
    DynamicBitset() noexcept = default;

    // `size` bits, all equal to `value`.
    explicit DynamicBitset(std::size_t size, bool value = false);

    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    // Changes the size to `new_size`. Bits that stay keep their value; added
    // bits (when growing) get `value`; removed bits (when shrinking) are gone,
    // so growing again afterwards does not bring them back.
    void resize(std::size_t new_size, bool value = false);

    // Single bits. Precondition: index < size().
    void set(std::size_t index) noexcept {
        check_index(index);
        words_[index / kBitsPerWord] |= bit_mask(index);
    }
    void reset(std::size_t index) noexcept {
        check_index(index);
        words_[index / kBitsPerWord] &= ~bit_mask(index);
    }
    void flip(std::size_t index) noexcept {
        check_index(index);
        words_[index / kBitsPerWord] ^= bit_mask(index);
    }
    [[nodiscard]] bool test(std::size_t index) const noexcept {
        check_index(index);
        return (words_[index / kBitsPerWord] & bit_mask(index)) != 0;
    }

    // Whole bitset.
    void set_all() noexcept;
    void reset_all() noexcept;
    void flip_all() noexcept;

    // In place, bit by bit. Precondition: other.size() == size().
    DynamicBitset& operator&=(const DynamicBitset& other) noexcept;  // AND
    DynamicBitset& operator|=(const DynamicBitset& other) noexcept;  // OR
    // AND-NOT, i.e. set difference: keeps the bits of *this that are NOT set in
    // `other`. Written `-` because C++ has no AND-NOT operator.
    DynamicBitset& operator-=(const DynamicBitset& other) noexcept;

    // True when at least one bit is set. False for an empty bitset.
    [[nodiscard]] bool any() const noexcept;
    // True when no bit is set. True for an empty bitset.
    [[nodiscard]] bool none() const noexcept { return !any(); }
    // True when every bit is set. Vacuously TRUE for an empty bitset (like
    // std::all_of), so test empty() first when that matters.
    [[nodiscard]] bool all() const noexcept;

    // Number of set bits (popcount).
    [[nodiscard]] std::size_t count() const noexcept;

    // Calls `fn(index)` for every set bit, in increasing index order, skipping
    // zero words and finding bits with count-trailing-zeros. `fn` must not
    // change this bitset.
    template <typename Fn>
    void for_each_set_bit(Fn&& fn) const {
        for (std::size_t w = 0; w < words_.size(); ++w) {
            Word word = words_[w];
            while (word != 0) {
                const auto bit = static_cast<std::size_t>(std::countr_zero(word));
                fn(w * kBitsPerWord + bit);
                word &= word - 1;  // clear the lowest set bit
            }
        }
    }

    // Same size and same bits.
    friend bool operator==(const DynamicBitset&, const DynamicBitset&) noexcept = default;

private:
    static constexpr Word bit_mask(std::size_t index) noexcept {
        return Word{1} << (index % kBitsPerWord);
    }
    static constexpr std::size_t word_count(std::size_t size) noexcept {
        return (size + kBitsPerWord - 1) / kBitsPerWord;
    }

    void check_index(std::size_t index) const noexcept {
        if (index >= size_) {
            std::terminate();
        }
    }
    void check_same_size(const DynamicBitset& other) const noexcept {
        if (other.size_ != size_) {
            std::terminate();
        }
    }

    // Restores the invariant: clears the bits at or beyond size() in the last word.
    void clear_tail() noexcept;

    std::vector<Word> words_;
    std::size_t size_ = 0;
};

[[nodiscard]] inline DynamicBitset operator&(DynamicBitset lhs, const DynamicBitset& rhs) {
    lhs &= rhs;
    return lhs;
}
[[nodiscard]] inline DynamicBitset operator|(DynamicBitset lhs, const DynamicBitset& rhs) {
    lhs |= rhs;
    return lhs;
}
// AND-NOT: the bits of `lhs` that are not set in `rhs`.
[[nodiscard]] inline DynamicBitset operator-(DynamicBitset lhs, const DynamicBitset& rhs) {
    lhs -= rhs;
    return lhs;
}

}  // namespace cuecut::engine
