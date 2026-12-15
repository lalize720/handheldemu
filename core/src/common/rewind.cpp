#include "emu/rewind.h"

#include <algorithm>

namespace emu {

namespace {
void putVarint(std::vector<uint8_t>& out, size_t v) {
    while (v >= 0x80) { out.push_back(uint8_t(v | 0x80)); v >>= 7; }
    out.push_back(uint8_t(v));
}
bool getVarint(const std::vector<uint8_t>& in, size_t& pos, size_t& v) {
    v = 0;
    for (int shift = 0; shift < 64 && pos < in.size(); shift += 7) {
        uint8_t b = in[pos++];
        v |= size_t(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}
}  // namespace

// Format: a flag byte (0 = delta, 1 = whole data when the sizes differ), then for a
// delta, pairs of [zero run length][literal length][literal bytes] until the end.
void encodeDelta(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, std::vector<uint8_t>& out) {
    out.clear();
    if (a.size() != b.size()) {
        out.push_back(1);
        out.insert(out.end(), a.begin(), a.end());
        return;
    }
    out.push_back(0);
    const size_t n = a.size();
    size_t i = 0;
    while (i < n) {
        size_t z = i;
        while (z < n && a[z] == b[z]) ++z;
        size_t lit = z;
        // A literal ends at the first run of 4+ equal bytes (shorter runs aren't worth a pair).
        while (lit < n) {
            if (a[lit] == b[lit]) {
                size_t r = lit;
                while (r < n && r - lit < 4 && a[r] == b[r]) ++r;
                if (r - lit >= 4 || r == n) break;
                lit = r;
            } else {
                ++lit;
            }
        }
        putVarint(out, z - i);
        putVarint(out, lit - z);
        for (size_t k = z; k < lit; ++k) out.push_back(uint8_t(a[k] ^ b[k]));
        i = lit;
    }
}

bool applyDelta(std::vector<uint8_t>& x, const std::vector<uint8_t>& delta) {
    if (delta.empty()) return false;
    if (delta[0] == 1) {
        x.assign(delta.begin() + 1, delta.end());
        return true;
    }
    size_t pos = 1, i = 0;
    while (pos < delta.size()) {
        size_t zeros, lit;
        if (!getVarint(delta, pos, zeros) || !getVarint(delta, pos, lit)) return false;
        i += zeros;
        if (i + lit > x.size() || pos + lit > delta.size()) return false;
        for (size_t k = 0; k < lit; ++k) x[i + k] ^= delta[pos + k];
        i += lit;
        pos += lit;
    }
    return true;
}

Rewinder::Rewinder(Core& core, double seconds, size_t maxBytes, int interval)
    : core_(core),
      maxEntries_(size_t(std::max(1.0, seconds * core.framesPerSecond() / std::max(1, interval)))),
      maxBytes_(maxBytes),
      interval_(std::max(1, interval)) {}

void Rewinder::clear() {
    deltas_.clear();
    current_.clear();
    bytes_ = 0;
    counter_ = 0;
}

void Rewinder::onFrame() {
    if (++counter_ < interval_) return;
    counter_ = 0;
    std::vector<uint8_t> next = core_.saveState();
    if (next.empty()) return;
    if (!current_.empty()) {
        encodeDelta(current_, next, scratch_);
        bytes_ += scratch_.size();
        deltas_.emplace_back(scratch_.begin(), scratch_.end());
        while (!deltas_.empty() && (deltas_.size() > maxEntries_ || bytes_ + next.size() > maxBytes_)) {
            bytes_ -= deltas_.front().size();
            deltas_.pop_front();
        }
    }
    current_ = std::move(next);
}

bool Rewinder::stepBack() {
    if (deltas_.empty()) return false;
    std::vector<uint8_t> delta = std::move(deltas_.back());
    deltas_.pop_back();
    bytes_ -= delta.size();
    if (!applyDelta(current_, delta) || !core_.loadState(current_)) {
        clear();
        return false;
    }
    counter_ = 0;
    return true;
}

double Rewinder::secondsAvailable() const {
    return double(deltas_.size()) * interval_ / core_.framesPerSecond();
}

}  // namespace emu
