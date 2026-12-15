// Rewind: keeps snapshots of the last few seconds of play and steps back through them.
//
// A snapshot (a save state) is taken every `interval` frames. Only the newest is
// kept whole; each older one is stored as its difference from the next newer one,
// XORed and run-length coded, which is small because little changes between two
// moments a few frames apart.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "emu/core.h"

namespace emu {

class Rewinder {
public:
    // Keeps up to `seconds` of history, using at most `maxBytes` of memory.
    Rewinder(Core& core, double seconds, size_t maxBytes = 48u << 20, int interval = 2);

    // Call after each frame of normal play.
    void onFrame();
    // Goes back one snapshot (`interval` frames). False when there is nothing left.
    bool stepBack();
    // Forgets the history (after loading a save state or resetting).
    void clear();

    double secondsAvailable() const;
    size_t memoryUsed() const { return bytes_ + current_.size(); }

private:
    Core& core_;
    size_t maxEntries_, maxBytes_;
    int interval_, counter_ = 0;
    std::vector<uint8_t> current_;               // newest snapshot, whole
    std::deque<std::vector<uint8_t>> deltas_;    // older snapshots, oldest first
    size_t bytes_ = 0;
    std::vector<uint8_t> scratch_;
};

// Encodes a XOR b (same size) as zero runs and literals; decode XORs it back into `x`.
void encodeDelta(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, std::vector<uint8_t>& out);
bool applyDelta(std::vector<uint8_t>& x, const std::vector<uint8_t>& delta);

}  // namespace emu
