#include <gtest/gtest.h>

#include <random>
#include <set>

#include "orderbook/level_mask.hpp"

using ob::LevelMask;

namespace {

constexpr std::size_t kLevels = 200000;

TEST(LevelMask, EmptyMaskFindsNothing) {
    LevelMask m(kLevels);
    EXPECT_EQ(m.findFirst(), LevelMask::npos);
    EXPECT_FALSE(m.test(0));
    EXPECT_FALSE(m.test(kLevels - 1));
}

TEST(LevelMask, SetThenTestThenFind) {
    LevelMask m(kLevels);
    m.set(12345);
    EXPECT_TRUE(m.test(12345));
    EXPECT_FALSE(m.test(12344));
    EXPECT_EQ(m.findFirst(), 12345u);
}

TEST(LevelMask, FindFirstReturnsTheLowest) {
    LevelMask m(kLevels);
    m.set(90000);
    m.set(173);
    m.set(64);
    EXPECT_EQ(m.findFirst(), 64u);
}

TEST(LevelMask, ClearingTheLowestExposesTheNext) {
    LevelMask m(kLevels);
    m.set(64);
    m.set(173);
    m.set(90000);

    m.clear(64);
    EXPECT_EQ(m.findFirst(), 173u);
    m.clear(173);
    EXPECT_EQ(m.findFirst(), 90000u);
    m.clear(90000);
    EXPECT_EQ(m.findFirst(), LevelMask::npos);
}

TEST(LevelMask, ClearingSomethingElseDoesNotMoveTheFirst) {
    LevelMask m(kLevels);
    m.set(100);
    m.set(50000);
    m.clear(50000);
    EXPECT_EQ(m.findFirst(), 100u);
    EXPECT_FALSE(m.test(50000));
}

TEST(LevelMask, WordBoundaries) {
    // 63/64/65 straddle a level-0 word; 4095/4096 straddle a level-1 word.
    for (std::size_t i : {std::size_t{0}, std::size_t{63}, std::size_t{64},
                          std::size_t{65}, std::size_t{4095}, std::size_t{4096},
                          std::size_t{4097}, kLevels - 1}) {
        LevelMask m(kLevels);
        m.set(i);
        EXPECT_TRUE(m.test(i)) << "at " << i;
        EXPECT_EQ(m.findFirst(), i) << "at " << i;
        m.clear(i);
        EXPECT_FALSE(m.test(i)) << "at " << i;
        EXPECT_EQ(m.findFirst(), LevelMask::npos) << "at " << i;
    }
}

TEST(LevelMask, AHighSlotIsFoundWithoutScanning) {
    // The motivating case: bids map price 10,000 to index 190,000, which lives
    // in level-0 word 2,968. A flat scan would touch every word below it.
    LevelMask m(kLevels);
    m.set(190000);
    EXPECT_EQ(m.findFirst(), 190000u);
}

TEST(LevelMask, SettingTwiceIsHarmlessAndClearingIsNotPrematurely) {
    LevelMask m(kLevels);
    m.set(500);
    m.set(500);
    m.set(501);

    m.clear(500);
    // 501 shares a level-0 word with 500. If clear propagated unconditionally,
    // the hierarchy would now claim the whole word is empty.
    EXPECT_EQ(m.findFirst(), 501u);
    EXPECT_TRUE(m.test(501));
}

TEST(LevelMask, NeighbouringWordsAreIndependent) {
    LevelMask m(kLevels);
    m.set(63);   // last bit of word 0
    m.set(64);   // first bit of word 1

    m.clear(63);
    EXPECT_EQ(m.findFirst(), 64u) << "clearing word 0 must not disturb word 1";

    m.set(63);
    m.clear(64);
    EXPECT_EQ(m.findFirst(), 63u);
}

// The real test: 20,000 random operations against std::set, which is obviously
// correct. Every operation is followed by a findFirst comparison, so a broken
// hierarchy is caught on the operation that breaks it, not later.
TEST(LevelMask, MatchesAReferenceSetUnderRandomChurn) {
    LevelMask m(kLevels);
    std::set<std::size_t> reference;

    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<std::size_t> slot(0, kLevels - 1);
    std::uniform_int_distribution<int> coin(0, 1);

    for (int op = 0; op < 20000; ++op) {
        const std::size_t i = slot(rng);

        if (coin(rng) == 0 || reference.empty()) {
            m.set(i);
            reference.insert(i);
        } else {
            m.clear(i);
            reference.erase(i);
        }

        ASSERT_EQ(m.test(i), reference.count(i) > 0) << "op " << op << " slot " << i;

        const std::size_t expected =
            reference.empty() ? LevelMask::npos : *reference.begin();
        ASSERT_EQ(m.findFirst(), expected) << "op " << op;
    }
}

// Same idea, but concentrated in a narrow band so that many operations land in
// the same level-0 words -- the case where clear's conditional propagation
// matters most.
TEST(LevelMask, MatchesAReferenceSetInANarrowBand) {
    LevelMask m(kLevels);
    std::set<std::size_t> reference;

    std::mt19937_64 rng(999);
    std::uniform_int_distribution<std::size_t> slot(189950, 190050);
    std::uniform_int_distribution<int> coin(0, 1);

    for (int op = 0; op < 20000; ++op) {
        const std::size_t i = slot(rng);

        if (coin(rng) == 0) {
            m.set(i);
            reference.insert(i);
        } else {
            m.clear(i);
            reference.erase(i);
        }

        const std::size_t expected =
            reference.empty() ? LevelMask::npos : *reference.begin();
        ASSERT_EQ(m.findFirst(), expected) << "op " << op;
    }
}

}  // namespace
