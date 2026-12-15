// Tiny binary serializer used for save states. One function per class
// (serialize) both writes and reads, so the two can never drift apart.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace emu {

class StateIO {
public:
    // Writer.
    StateIO() = default;
    // Reader over an existing buffer.
    explicit StateIO(const std::vector<uint8_t>& in) : loading_(true), in_(&in) {}

    bool loading() const { return loading_; }
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }
    std::vector<uint8_t>& data() { return out_; }

    // Format version of the state being read or written. Fields added in later
    // versions are only read when the state is new enough.
    uint32_t version() const { return version_; }
    void setVersion(uint32_t v) { version_ = v; }

    void raw(void* p, size_t n) {
        if (!loading_) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            out_.insert(out_.end(), b, b + n);
            return;
        }
        if (!ok_ || pos_ + n > in_->size()) {
            ok_ = false;
            return;
        }
        std::memcpy(p, in_->data() + pos_, n);
        pos_ += n;
    }

    template <typename T>
    void io(T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "use a specialised overload");
        raw(&v, sizeof(T));
    }

    // Vector whose size may change (e.g. a bit queue).
    template <typename T>
    void io(std::vector<T>& v) {
        uint32_t n = uint32_t(v.size());
        io(n);
        if (loading_) {
            if (!ok_ || n > (64u << 20) / sizeof(T)) { ok_ = false; return; }
            v.resize(n);
        }
        if (n) raw(v.data(), n * sizeof(T));
    }

    // Vector whose size is fixed by the loaded game (cartridge RAM); a
    // mismatch means the state belongs to a different game.
    template <typename T>
    void ioFixed(std::vector<T>& v) {
        uint32_t n = uint32_t(v.size());
        io(n);
        if (loading_ && n != v.size()) { ok_ = false; return; }
        if (n) raw(v.data(), n * sizeof(T));
    }

private:
    bool loading_ = false;
    bool ok_ = true;
    uint32_t version_ = 0;
    const std::vector<uint8_t>* in_ = nullptr;
    size_t pos_ = 0;
    std::vector<uint8_t> out_;
};

// Identifies a ROM so a state is never loaded into the wrong game.
inline uint32_t romFingerprint(const std::vector<uint8_t>& rom) {
    uint32_t h = 2166136261u;
    for (uint8_t b : rom) h = (h ^ b) * 16777619u;
    return h ^ uint32_t(rom.size());
}

}  // namespace emu
