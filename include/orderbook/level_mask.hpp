#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ob {

// A three-level hierarchical bitmap over levels slots.
class LevelMask {
public:
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    explicit LevelMask(std::size_t levels)
        : l0_(words(levels), 0),
          l1_(words(words(levels)), 0),
          l2_(words(words(words(levels))), 0),
          levels_(levels) {}

    std::size_t levels() const {
        return levels_;
    }

    bool test(std::size_t i) const {
        return (l0_[wordOf(i)] >> bitOf(i)) & 1u;
    }

    // Mark slot i occupied.
    void set(std::size_t i) {
        std::size_t w0 = wordOf(i);
        std::size_t b0 = bitOf(i);

        // Set the bit in level 0.
        std::uint64_t old = l0_[w0];
        l0_[w0] |= (std::uint64_t{1} << b0);

        // If the word was already non-zero, no propagation needed.
        if (old != 0) return;

        std::size_t w1 = wordOf(w0);
        std::size_t b1 = bitOf(w0);

        // Mark this level-0 word as non-empty.
        old = l1_[w1];
        l1_[w1] |= (std::uint64_t{1} << b1);

        if (old != 0) return;

        std::size_t w2 = wordOf(w1);
        std::size_t b2 = bitOf(w1);

        // Mark this level-1 word as non-empty.
        l2_[w2] |= (std::uint64_t{1} << b2);
    }

    // Mark slot i empty.
    void clear(std::size_t i) {
        std::size_t w0 = wordOf(i);
        std::size_t b0 = bitOf(i);

        // Clear the bit in level 0.
        l0_[w0] &= ~(std::uint64_t{1} << b0);

        // If other bits remain, stop.
        if (l0_[w0] != 0) return;

        std::size_t w1 = wordOf(w0);
        std::size_t b1 = bitOf(w0);

        // This level-0 word is now empty.
        l1_[w1] &= ~(std::uint64_t{1} << b1);

        if (l1_[w1] != 0) return;

        std::size_t w2 = wordOf(w1);
        std::size_t b2 = bitOf(w1);

        // This level-1 word is now empty.
        l2_[w2] &= ~(std::uint64_t{1} << b2);
    }

    // Find the lowest occupied slot.
    std::size_t findFirst() const {
        if (l2_.empty() || l2_[0] == 0) {
            return npos;
        }

        // Find first non-empty level-1 word.
        std::size_t w1 = lowestBit(l2_[0]);

        // Find first non-empty level-0 word.
        std::size_t w0 = w1 * 64 + lowestBit(l1_[w1]);

        // Find first occupied slot.
        std::size_t i = w0 * 64 + lowestBit(l0_[w0]);

        return i < levels_ ? i : npos;
    }

    // Lowest occupied slot at or after `from`, or npos.
    //
    // Used by the depth queries, which walk levels best-first; the matching
    // loop never needs it, because it always wants the best level and reaches
    // it with findFirst(). Deliberately simpler than findFirst: it uses level 1
    // to skip empty level-0 words, so the worst case is a scan of 49 words
    // rather than 3,125, and does not bother with level 2.
    std::size_t findNext(std::size_t from) const {
        if (from >= levels_) return npos;

        // Anything left in `from`'s own word, at or above its bit?
        const std::uint64_t here = l0_[wordOf(from)] >> bitOf(from);
        if (here != 0) {
            return from + static_cast<std::size_t>(std::countr_zero(here));
        }

        const std::size_t w0 = nextWord(wordOf(from) + 1);
        if (w0 == npos) return npos;

        const std::size_t i = w0 * kBits + static_cast<std::size_t>(std::countr_zero(l0_[w0]));
        return i < levels_ ? i : npos;
    }

private:
    static constexpr std::size_t kBits = 64;

    // First non-empty level-0 word at or after w, via level 1.
    std::size_t nextWord(std::size_t w) const {
        if (w >= l0_.size()) return npos;

        std::size_t w1 = wordOf(w);
        const std::uint64_t here = l1_[w1] >> bitOf(w);
        if (here != 0) {
            return w + static_cast<std::size_t>(std::countr_zero(here));
        }
        for (++w1; w1 < l1_.size(); ++w1) {
            if (l1_[w1] != 0) {
                return w1 * kBits + static_cast<std::size_t>(std::countr_zero(l1_[w1]));
            }
        }
        return npos;
    }

    static std::size_t words(std::size_t n) {
        return (n + kBits - 1) / kBits;
    }

    static std::size_t wordOf(std::size_t i) {
        return i / kBits;
    }

    static std::size_t bitOf(std::size_t i) {
        return i % kBits;
    }

    static std::size_t lowestBit(std::uint64_t w) {
        return w == 0 ? npos :
            static_cast<std::size_t>(std::countr_zero(w));
    }

    std::vector<std::uint64_t> l0_;
    std::vector<std::uint64_t> l1_;
    std::vector<std::uint64_t> l2_;

    std::size_t levels_{};
};

}  // namespace ob