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

    // Cheats. Each entry is one cheat: one or more code lines separated by newlines
    // (GB/GBC: GameShark, Game Genie; GBA: raw, CodeBreaker, GameShark v1/v2,
    // Action Replay v3). Replaces the cheats in use. Cheats that can't be read are
    // left out; the result names the first of them, or is empty if all were fine.
    virtual std::string setCheats(const std::vector<std::string>& cheats) { (void)cheats; return {}; }

    // Text written to the serial port (used by test ROMs).
    virtual std::string serialOutput() const { return {}; }

    virtual double framesPerSecond() const = 0;
    const std::string& error() const { return error_; }

    // ---- Link cable between two cores in one process (see linkCores below).
    // Connects this core to `other` (same family: GB/GBC with GB/GBC, GBA with GBA),
    // or disconnects with nullptr. `parent` picks which GBA is player 1.
    virtual bool connectLink(Core* other, bool parent) { (void)other; (void)parent; return false; }
    // Emulated time since power-on, in units of 1/16777216 s (one GBA cycle).
    virtual uint64_t emulatedTime() const { return 0; }
    // Per-frame input handling, done once before a frame is run with runUntil().
    virtual void beginFrame() {}
    // Runs until emulatedTime() >= time (whole instructions, so it may overshoot a little).
    virtual void runUntil(uint64_t time) { (void)time; }

    // Makes a cartridge clock (GBA RTC) deterministic for network link play: it
    // starts at `localSeconds` (local date and time, counted like Unix time) and
    // then follows emulated time instead of the phone's clock.
    virtual void setFixedClock(int64_t localSeconds) { (void)localSeconds; }

protected:
    std::string error_;
};

// Guesses the system from the ROM contents (header checks) and file name.
System detectSystem(const std::vector<uint8_t>& rom, const std::string& fileName);

// Creates a core for the given system, or nullptr if unknown.
std::unique_ptr<Core> createCore(System system);

const char* systemName(System s);

// Checks one cheat's code for a system: empty if it can be used, else a message.
std::string checkCheat(System s, const std::string& code);

// Connects two cores with a link cable; `a` is player 1. Returns false if they can't be
// linked (different families). Unlink before destroying either core.
bool linkCores(Core& a, Core& b);
void unlinkCores(Core& a, Core& b);
// Runs both cores for one frame's worth of time, alternating in short slices so
// that each sees the other's link cable signals at nearly the same moment.
void runLinkedFrame(Core& a, Core& b);
// One frame in emulated-time units (both systems run at 280896 GBA cycles per frame).
constexpr uint64_t kFrameTime = 280896;

}  // namespace emu
