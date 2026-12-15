// Portable emulator core interface.
// The Android app (and any future desktop/iOS front end) only talks to this header.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace emu {

enum class System { GB, GBC, GBA, Unknown };

// Button bits, shared by every system. GBA adds L and R.
enum Button : uint32_t {
    BTN_A = 1u << 0,
    BTN_B = 1u << 1,
    BTN_SELECT = 1u << 2,
    BTN_START = 1u << 3,
    BTN_RIGHT = 1u << 4,
    BTN_LEFT = 1u << 5,
    BTN_UP = 1u << 6,
    BTN_DOWN = 1u << 7,
    BTN_R = 1u << 8,
    BTN_L = 1u << 9,
};

class Core {
public:
    virtual ~Core() = default;

    virtual System system() const = 0;
    // Loads a ROM image. Returns false (and sets error()) if the ROM is unsupported.
    virtual bool loadRom(const std::vector<uint8_t>& rom) = 0;
    // Optional user-supplied BIOS / boot ROM. Never bundled with the app.
    virtual bool loadBios(const std::vector<uint8_t>& bios) { (void)bios; return false; }
    virtual void reset() = 0;

    // Runs exactly one video frame.
    virtual void runFrame() = 0;

    // Framebuffer in ARGB8888, row-major.
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual const uint32_t* framebuffer() const = 0;

    // Bitmask of emu::Button values currently held.
    virtual void setButtons(uint32_t buttons) = 0;

    // Interleaved stereo int16 samples produced since the last call.
    virtual size_t drainAudio(int16_t* out, size_t maxFrames) { (void)out; (void)maxFrames; return 0; }
    virtual int audioSampleRate() const { return 48000; }

    // Battery-backed cartridge RAM (saves).
    virtual std::vector<uint8_t> saveRam() const { return {}; }
    virtual void loadSaveRam(const std::vector<uint8_t>& data) { (void)data; }

    // Save states: a snapshot of the whole machine. loadState() returns false
    // (and leaves the game running untouched) if the data is for another game
    // or another version of the emulator.
    virtual std::vector<uint8_t> saveState() { return {}; }
    virtual bool loadState(const std::vector<uint8_t>& data) { (void)data; return false; }

    // Text written to the serial port (used by test ROMs).
    virtual std::string serialOutput() const { return {}; }

    virtual double framesPerSecond() const = 0;
    const std::string& error() const { return error_; }

protected:
    std::string error_;
};

// Guesses the system from the ROM contents (header checks) and file name.
System detectSystem(const std::vector<uint8_t>& rom, const std::string& fileName);

// Creates a core for the given system, or nullptr if unknown.
std::unique_ptr<Core> createCore(System system);

const char* systemName(System s);

}  // namespace emu
