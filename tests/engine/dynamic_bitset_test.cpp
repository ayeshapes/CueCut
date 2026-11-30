#include "cuecut/engine/dynamic_bitset.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

using cuecut::engine::DynamicBitset;

namespace {

// Sizes around the word boundaries, plus the project's day count (366) and a
// large one. None except 0, 64, 128 and 1024 is a multiple of 64.
const std::vector<std::size_t>& test_sizes() {
    static const std::vector<std::size_t> sizes{0,   1,   2,   63,  64,   65,  127,
                                                128, 129, 191, 366, 1000, 1024};
    return sizes;
}

// The reference model: a plain vector<bool>.
using Model = std::vector<bool>;

// Fixed seed (ADR 0004). Raw generator output only: the standard distributions
// differ across libraries, so reduce with a modulo instead.
class Rng {
public:
    explicit Rng(std::uint64_t seed) : engine_(seed) {}
    std::size_t below(std::size_t bound) { return static_cast<std::size_t>(engine_() % bound); }
    bool coin() { return (engine_() & 1U) != 0; }

private:
    std::mt19937_64 engine_;
};

Model random_model(Rng& rng, std::size_t size) {
    Model model(size);
    for (std::size_t i = 0; i < size; ++i) {
        model[i] = rng.coin();
    }
    return model;
}

DynamicBitset from_model(const Model& model) {
    DynamicBitset bits(model.size());
    for (std::size_t i = 0; i < model.size(); ++i) {
        if (model[i]) {
            bits.set(i);
        }
    }
    return bits;
}

std::size_t model_count(const Model& model) {
    std::size_t total = 0;
    for (const bool bit : model) {
        total += bit ? 1U : 0U;
    }
    return total;
}

// True when `bits` equals the model: same size, every bit, count, any/none/all, and
// operator== against a bitset built bit by bit (which catches stray tail bits,
// since == compares whole words).
::testing::AssertionResult matches(const DynamicBitset& bits, const Model& model) {
    if (bits.size() != model.size()) {
        return ::testing::AssertionFailure()
               << "size " << bits.size() << " != model " << model.size();
    }
    for (std::size_t i = 0; i < model.size(); ++i) {
        if (bits.test(i) != model[i]) {
            return ::testing::AssertionFailure() << "bit " << i << " differs";
        }
    }
    const std::size_t expected = model_count(model);
    if (bits.count() != expected) {
        return ::testing::AssertionFailure()
               << "count " << bits.count() << " != model " << expected;
    }
    if (bits.any() != (expected > 0) || bits.none() != (expected == 0) ||
        bits.all() != (expected == model.size())) {
        return ::testing::AssertionFailure() << "any/none/all disagree with the model";
    }
    if (!(bits == from_model(model))) {
        return ::testing::AssertionFailure() << "differs from a bitset built bit by bit";
    }
    return ::testing::AssertionSuccess();
}

std::vector<std::size_t> collect_set_bits(const DynamicBitset& bits) {
    std::vector<std::size_t> out;
    bits.for_each_set_bit([&out](std::size_t index) { out.push_back(index); });
    return out;
}

}  // namespace

// ---- construction, empty bitset -------------------------------------------

TEST(DynamicBitset, DefaultConstructedIsEmpty) {
    const DynamicBitset bits;
    EXPECT_EQ(bits.size(), 0U);
    EXPECT_TRUE(bits.empty());
    EXPECT_EQ(bits.count(), 0U);
}

TEST(DynamicBitset, EmptyBitsetHasNoBitsSet) {
    const DynamicBitset bits;
    EXPECT_FALSE(bits.any());
    EXPECT_TRUE(bits.none());
    EXPECT_TRUE(collect_set_bits(bits).empty());
}

TEST(DynamicBitset, AllIsVacuouslyTrueForAnEmptyBitset) {
    EXPECT_TRUE(DynamicBitset{}.all());
    EXPECT_TRUE(DynamicBitset(0, true).all());
}

TEST(DynamicBitset, EmptyBitsetsOperateAndCompareEqual) {
    DynamicBitset a;
    const DynamicBitset b;
    a &= b;
    a |= b;
    a -= b;
    a.set_all();
    a.flip_all();
    a.reset_all();
    EXPECT_EQ(a, b);
    EXPECT_EQ(a & b, b);
    EXPECT_EQ(a | b, b);
    EXPECT_EQ(a - b, b);
}

TEST(DynamicBitset, ConstructsAllZeroOrAllOneAtAnySize) {
    for (const std::size_t size : test_sizes()) {
        EXPECT_TRUE(matches(DynamicBitset(size), Model(size, false))) << "size " << size;
        EXPECT_TRUE(matches(DynamicBitset(size, true), Model(size, true))) << "size " << size;
    }
}

// ---- single bits -----------------------------------------------------------

TEST(DynamicBitset, SetResetFlipAndTestSingleBits) {
    DynamicBitset bits(130);
    bits.set(0);
    bits.set(63);
    bits.set(64);
    bits.set(129);
    EXPECT_TRUE(bits.test(0));
    EXPECT_TRUE(bits.test(63));
    EXPECT_TRUE(bits.test(64));
    EXPECT_TRUE(bits.test(129));
    EXPECT_FALSE(bits.test(1));
    EXPECT_FALSE(bits.test(65));
    EXPECT_EQ(bits.count(), 4U);

    bits.reset(63);
    EXPECT_FALSE(bits.test(63));
    bits.flip(63);
    EXPECT_TRUE(bits.test(63));
    bits.flip(63);
    EXPECT_FALSE(bits.test(63));
    EXPECT_EQ(bits.count(), 3U);
}

TEST(DynamicBitset, SetAndResetAreIdempotent) {
    DynamicBitset bits(10);
    bits.set(3);
    bits.set(3);
    EXPECT_EQ(bits.count(), 1U);
    bits.reset(3);
    bits.reset(3);
    EXPECT_TRUE(bits.none());
}

// ---- whole-bitset operations -----------------------------------------------

::testing::AssertionResult whole_bitset_ops_match(std::size_t size) {
    DynamicBitset bits(size);
    bits.set_all();
    if (!matches(bits, Model(size, true))) {
        return ::testing::AssertionFailure() << "set_all";
    }
    bits.flip_all();
    if (!matches(bits, Model(size, false))) {
        return ::testing::AssertionFailure() << "flip_all of all ones";
    }
    bits.flip_all();
    if (!matches(bits, Model(size, true))) {
        return ::testing::AssertionFailure() << "flip_all of all zeros";
    }
    bits.reset_all();
    if (!matches(bits, Model(size, false))) {
        return ::testing::AssertionFailure() << "reset_all";
    }
    return ::testing::AssertionSuccess();
}

TEST(DynamicBitset, SetAllResetAllFlipAllAtAnySize) {
    for (const std::size_t size : test_sizes()) {
        EXPECT_TRUE(whole_bitset_ops_match(size)) << "size " << size;
    }
}

TEST(DynamicBitset, FlipAllLeavesTailBitsClearSoCountIsExact) {
    DynamicBitset bits(70);  // 6 used bits in the second word
    bits.flip_all();
    EXPECT_EQ(bits.count(), 70U);
    EXPECT_TRUE(bits.all());
}

// ---- resize ----------------------------------------------------------------

TEST(DynamicBitset, GrowingFillsNewBitsWithTheGivenValue) {
    DynamicBitset zeros(5);
    zeros.set(2);
    zeros.resize(200);
    EXPECT_EQ(zeros.size(), 200U);
    EXPECT_EQ(zeros.count(), 1U);
    EXPECT_TRUE(zeros.test(2));

    DynamicBitset ones(5);
    ones.set(2);
    ones.resize(200, true);
    EXPECT_EQ(ones.count(), 1U + 195U);
    EXPECT_FALSE(ones.test(0));
    EXPECT_TRUE(ones.test(2));
    EXPECT_TRUE(ones.test(5));
    EXPECT_TRUE(ones.test(199));
}

TEST(DynamicBitset, ShrinkingThenGrowingDoesNotBringBitsBack) {
    DynamicBitset bits(100, true);
    bits.resize(10);
    EXPECT_EQ(bits.count(), 10U);
    bits.resize(100);
    EXPECT_EQ(bits.count(), 10U);
    EXPECT_FALSE(bits.test(10));
    EXPECT_FALSE(bits.test(99));
}

TEST(DynamicBitset, ShrinkWithinAWordClearsTheTail) {
    DynamicBitset bits(64, true);
    bits.resize(60);
    EXPECT_EQ(bits.count(), 60U);
    EXPECT_TRUE(bits.all());
    EXPECT_EQ(bits, DynamicBitset(60, true));
}

TEST(DynamicBitset, ResizeToZeroAndBack) {
    DynamicBitset bits(130, true);
    bits.resize(0);
    EXPECT_TRUE(bits.empty());
    EXPECT_EQ(bits, DynamicBitset{});
    bits.resize(130);
    EXPECT_TRUE(bits.none());
}

TEST(DynamicBitset, ResizeMatchesVectorBoolRandomly) {
    Rng rng(1);
    Model model = random_model(rng, 100);
    DynamicBitset bits = from_model(model);
    for (int step = 0; step < 300; ++step) {
        const std::size_t new_size = rng.below(400);
        const bool fill = rng.coin();
        model.resize(new_size, fill);
        bits.resize(new_size, fill);
        ASSERT_TRUE(matches(bits, model)) << "step " << step << ", new size " << new_size;
    }
}

// ---- randomized comparison with vector<bool> ---------------------------------

TEST(DynamicBitset, RandomSingleBitOperationsMatchVectorBool) {
    Rng rng(2);
    for (const std::size_t size : test_sizes()) {
        if (size == 0) {
            continue;
        }
        Model model = random_model(rng, size);
        DynamicBitset bits = from_model(model);
        for (int step = 0; step < 400; ++step) {
            const std::size_t index = rng.below(size);
            switch (rng.below(3)) {
                case 0:
                    bits.set(index);
                    model[index] = true;
                    break;
                case 1:
                    bits.reset(index);
                    model[index] = false;
                    break;
                default:
                    bits.flip(index);
                    model[index] = !model[index];
                    break;
            }
            ASSERT_EQ(bits.test(index), model[index]) << "size " << size << ", step " << step;
        }
        EXPECT_TRUE(matches(bits, model)) << "size " << size;
    }
}

// Checks &, |, - (as operators and in place) for one pair of inputs against the model.
::testing::AssertionResult binary_ops_match(const Model& a, const Model& b) {
    const std::size_t size = a.size();
    Model and_model(size);
    Model or_model(size);
    Model and_not_model(size);
    for (std::size_t i = 0; i < size; ++i) {
        and_model[i] = a[i] && b[i];
        or_model[i] = a[i] || b[i];
        and_not_model[i] = a[i] && !b[i];
    }
    const DynamicBitset bits_a = from_model(a);
    const DynamicBitset bits_b = from_model(b);

    // Operators build a new bitset and leave their operands alone.
    if (!matches(bits_a & bits_b, and_model)) {
        return ::testing::AssertionFailure() << "&";
    }
    if (!matches(bits_a | bits_b, or_model)) {
        return ::testing::AssertionFailure() << "|";
    }
    if (!matches(bits_a - bits_b, and_not_model)) {
        return ::testing::AssertionFailure() << "-";
    }
    if (!matches(bits_a, a) || !matches(bits_b, b)) {
        return ::testing::AssertionFailure() << "an operator changed an operand";
    }

    DynamicBitset in_and = bits_a;
    DynamicBitset in_or = bits_a;
    DynamicBitset in_and_not = bits_a;
    in_and &= bits_b;
    in_or |= bits_b;
    in_and_not -= bits_b;
    if (!matches(in_and, and_model)) {
        return ::testing::AssertionFailure() << "&=";
    }
    if (!matches(in_or, or_model)) {
        return ::testing::AssertionFailure() << "|=";
    }
    if (!matches(in_and_not, and_not_model)) {
        return ::testing::AssertionFailure() << "-=";
    }
    return ::testing::AssertionSuccess();
}

TEST(DynamicBitset, RandomBinaryOperationsMatchVectorBool) {
    Rng rng(3);
    for (const std::size_t size : test_sizes()) {
        for (int round = 0; round < 25; ++round) {
            const Model a = random_model(rng, size);
            const Model b = random_model(rng, size);
            EXPECT_TRUE(binary_ops_match(a, b)) << "size " << size << ", round " << round;
        }
    }
}

TEST(DynamicBitset, AndNotOfASetWithItselfIsEmpty) {
    DynamicBitset bits(200, true);
    bits -= bits;
    EXPECT_TRUE(bits.none());
}

TEST(DynamicBitset, AndNotWithAFullBitsetNeverSetsTailBits) {
    // ~other has ones in the tail; the AND with *this must keep the tail clear.
    DynamicBitset a(70, true);
    const DynamicBitset none(70);
    a -= none;
    EXPECT_EQ(a.count(), 70U);
    EXPECT_EQ(a, DynamicBitset(70, true));
}

TEST(DynamicBitset, CountAnyNoneAllMatchVectorBoolRandomly) {
    Rng rng(4);
    for (const std::size_t size : test_sizes()) {
        for (int round = 0; round < 20; ++round) {
            // Mix dense, sparse, all-set and all-clear inputs.
            Model model = random_model(rng, size);
            if (round % 5 == 1) {
                model.assign(size, true);
            } else if (round % 5 == 2) {
                model.assign(size, false);
            } else if (round % 5 == 3 && size > 0) {
                model.assign(size, true);
                model[rng.below(size)] = false;  // all but one
            }
            EXPECT_TRUE(matches(from_model(model), model)) << "size " << size << " round " << round;
        }
    }
}

// ---- iteration -------------------------------------------------------------

TEST(DynamicBitset, ForEachSetBitVisitsSetBitsInIncreasingOrder) {
    DynamicBitset bits(300);
    const std::vector<std::size_t> expected{0, 5, 63, 64, 65, 127, 128, 200, 299};
    for (const std::size_t index : expected) {
        bits.set(index);
    }
    EXPECT_EQ(collect_set_bits(bits), expected);
}

TEST(DynamicBitset, ForEachSetBitMatchesVectorBoolRandomly) {
    Rng rng(5);
    for (const std::size_t size : test_sizes()) {
        const Model model = random_model(rng, size);
        std::vector<std::size_t> expected;
        for (std::size_t i = 0; i < size; ++i) {
            if (model[i]) {
                expected.push_back(i);
            }
        }
        EXPECT_EQ(collect_set_bits(from_model(model)), expected) << "size " << size;
    }
}

TEST(DynamicBitset, ForEachSetBitOnAFullBitsetVisitsEveryIndexOnce) {
    const DynamicBitset bits(131, true);
    const std::vector<std::size_t> visited = collect_set_bits(bits);
    ASSERT_EQ(visited.size(), 131U);
    for (std::size_t i = 0; i < visited.size(); ++i) {
        EXPECT_EQ(visited[i], i);
    }
}

// ---- equality --------------------------------------------------------------

TEST(DynamicBitset, EqualityComparesSizeAndBits) {
    EXPECT_EQ(DynamicBitset(10), DynamicBitset(10));
    EXPECT_NE(DynamicBitset(10), DynamicBitset(11));  // same bits, different size

    DynamicBitset a(10);
    DynamicBitset b(10);
    a.set(3);
    EXPECT_NE(a, b);
    b.set(3);
    EXPECT_EQ(a, b);
}

TEST(DynamicBitset, EqualityIgnoresHowTheSameBitsWereReached) {
    // Reached by shrinking, by flipping and by building directly: all equal.
    DynamicBitset shrunk(200, true);
    shrunk.resize(67);
    DynamicBitset flipped(67);
    flipped.flip_all();
    EXPECT_EQ(shrunk, flipped);
    EXPECT_EQ(shrunk, DynamicBitset(67, true));
}

// ---- contract violations terminate -----------------------------------------

TEST(DynamicBitsetDeathTest, TerminatesOnAnIndexOutOfRange) {
    DynamicBitset bits(10);
    EXPECT_DEATH(bits.set(10), "");
    EXPECT_DEATH(static_cast<void>(bits.test(10)), "");
    EXPECT_DEATH(bits.reset(1000), "");
    EXPECT_DEATH(bits.flip(10), "");
}

TEST(DynamicBitsetDeathTest, TerminatesOnAnyIndexOfAnEmptyBitset) {
    const DynamicBitset bits;
    EXPECT_DEATH(static_cast<void>(bits.test(0)), "");
}

TEST(DynamicBitsetDeathTest, TerminatesWhenSizesDiffer) {
    DynamicBitset a(10);
    const DynamicBitset b(11);
    EXPECT_DEATH(a &= b, "");
    EXPECT_DEATH(a |= b, "");
    EXPECT_DEATH(a -= b, "");
}
