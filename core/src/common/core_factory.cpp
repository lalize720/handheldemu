#include "cheats.h"
#include <algorithm>
#include <cctype>

#include "../gb/gb.h"
#include "../gba/gba.h"
#include "emu/core.h"

namespace emu {

namespace {
bool endsWith(std::string s, const std::string& suffix) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
}  // namespace

System detectSystem(const std::vector<uint8_t>& rom, const std::string& fileName) {
    // GBA header: fixed value 0x96 at 0xB2, ROM entry is an ARM branch (0xEA in byte 3).
    if (rom.size() >= 0xC0 && rom[0xB2] == 0x96 && rom[3] == 0xEA) return System::GBA;
    // GB header: Nintendo logo starts with CE ED 66 66 at 0x104.
    if (rom.size() >= 0x150 && rom[0x104] == 0xCE && rom[0x105] == 0xED && rom[0x106] == 0x66) {
        return (rom[0x143] & 0x80) ? System::GBC : System::GB;
    }
    if (endsWith(fileName, ".gba")) return System::GBA;
    if (endsWith(fileName, ".gbc")) return System::GBC;
    if (endsWith(fileName, ".gb")) return System::GB;
    return System::Unknown;
}

std::unique_ptr<Core> createCore(System system) {
    switch (system) {
        case System::GB:
        case System::GBC: return std::make_unique<gb::GameBoy>();
        case System::GBA: return std::make_unique<gba::Gba>();
        default: return nullptr;
    }
}

std::string checkCheat(System s, const std::string& code) {
    CheatProgram p;
    switch (s) {
        case System::GB: case System::GBC: return parseGbCheat(code, p);
        case System::GBA: return parseGbaCheat(code, p);
        default: return "Cheats aren't supported for this system";
    }
}

const char* systemName(System s) {
    switch (s) {
        case System::GB: return "Game Boy";
        case System::GBC: return "Game Boy Color";
        case System::GBA: return "Game Boy Advance";
        default: return "Unknown";
    }
}

bool linkCores(Core& a, Core& b) {
    if (&a == &b) return false;
    if (!a.connectLink(&b, true)) return false;
    if (!b.connectLink(&a, false)) { a.connectLink(nullptr, true); return false; }
    return true;
}

void unlinkCores(Core& a, Core& b) {
    a.connectLink(nullptr, true);
    b.connectLink(nullptr, false);
}

void runLinkedFrame(Core& a, Core& b) {
    // 128 slices per frame: about 130 microseconds of emulated time each, much
    // shorter than any link transfer (a GB byte takes ~1 ms, a GBA multiplayer
    // transfer ~0.35 ms), so neither side sees a stale state from the other.
    constexpr uint64_t kSlices = 128;
    a.beginFrame();
    b.beginFrame();
    const uint64_t startA = a.emulatedTime(), startB = b.emulatedTime();
    for (uint64_t i = 1; i <= kSlices; ++i) {
        uint64_t t = kFrameTime * i / kSlices;
        a.runUntil(startA + t);
        b.runUntil(startB + t);
    }
}

}  // namespace emu
