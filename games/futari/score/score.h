#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <istream>
#include <ostream>

namespace futari::score {
constexpr uint32_t originalLimit = 3'999'999'999u;
constexpr uint32_t billions = 1'000'000'000;
constexpr uint64_t displayLimit = 9'999'999'999ull;
constexpr unsigned ultra = 2;

// The game owns the low score, extends, continues and eligibility. Only keep
// the portion it would discard, independently for each player.
struct Run {
    std::array<uint64_t, 2> extra{};
    uint64_t best = 0;

    uint64_t total(unsigned side, uint32_t native) const {
        return native == originalLimit && side < extra.size() ? native + extra[side] : native;
    }

    void reset(unsigned side) {
        if (side < extra.size()) extra[side] = 0;
    }

    uint32_t add(unsigned side, uint32_t before, uint32_t points) {
        const auto sum = std::min(displayLimit, total(side, before) + points);
        const auto capped = std::min<uint64_t>(sum, originalLimit);
        if (side < extra.size()) extra[side] = sum - capped;
        best = std::max(best, sum);
        return static_cast<uint32_t>(capped);
    }
};

// The six original local boards are character * 3 + difficulty, five rows
// each. Retain the native records and bind each extension to the matching
// packed record, so clearing/importing a save cannot attach it to another run.
struct Rankings {
    static constexpr unsigned depth = 5;
    static constexpr unsigned count = 6 * depth;
    using Keys = std::array<uint64_t, count>;
    std::array<uint64_t, count> scores{};

    static bool valid(unsigned slot) {
        return slot < count && slot / depth % 3 == ultra;
    }
    uint64_t get(unsigned slot, uint32_t native) const {
        return native == originalLimit && valid(slot) ?
            std::max<uint64_t>(native, scores[slot]) : native;
    }
    void insert(unsigned slot, uint64_t score) {
        if (!valid(slot)) return;
        auto end = scores.begin() + (slot / depth + 1) * depth;
        std::move_backward(scores.begin() + slot, end - 1, end);
        scores[slot] = score > originalLimit ? score : 0;
    }
    void read(std::istream& in, const Keys& keys) {
        scores = {};
        unsigned slot;
        uint64_t key, value;
        while (in >> slot >> key >> value) {
            if (valid(slot) && keys[slot] && key == keys[slot] && value > originalLimit && value <= displayLimit)
                scores[slot] = value;
        }
    }
    void write(std::ostream& out, const Keys& keys) const {
        for (unsigned i = 0; i < count; ++i)
            if (scores[i] && keys[i]) out << i << ' ' << keys[i] << ' ' << scores[i] << '\n';
    }
};
}
