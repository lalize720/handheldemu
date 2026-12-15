// Save-state round trip: run a ROM, save, run on, then restore the state in a
// fresh core and check that it continues identically (video and audio).
//   emu_state_test <rom> [<rom> ...]
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>

#include "emu/core.h"

namespace {
uint64_t hashRun(emu::Core& core, int frames, uint32_t buttonsSeed) {
    uint64_t h = 1469598103934665603ull;
    std::vector<int16_t> audio(4096);
    for (int i = 0; i < frames; ++i) {
        core.setButtons((buttonsSeed * (i + 7)) % 5 == 0 ? emu::BTN_A | emu::BTN_RIGHT : 0);
        core.runFrame();
        const uint32_t* fb = core.framebuffer();
        for (int p = 0; p < core.width() * core.height(); ++p) h = (h ^ fb[p]) * 1099511628211ull;
        size_t n;
        while ((n = core.drainAudio(audio.data(), audio.size() / 2)) > 0)
            for (size_t k = 0; k < n * 2; ++k) h = (h ^ uint16_t(audio[k])) * 1099511628211ull;
    }
    return h;
}

std::unique_ptr<emu::Core> open(const std::vector<uint8_t>& rom, const char* name) {
    auto core = emu::createCore(emu::detectSystem(rom, name));
    if (!core || !core->loadRom(rom)) return nullptr;
    return core;
}
}  // namespace

int main(int argc, char** argv) {
    int failures = 0;
    for (int a = 1; a < argc; ++a) {
        std::ifstream f(argv[a], std::ios::binary);
        std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
        auto core = open(rom, argv[a]);
        if (!core) { std::printf("SKIP  %s (cannot load)\n", argv[a]); continue; }
        hashRun(*core, 90, 3);
        std::vector<uint8_t> state = core->saveState();
        uint64_t expected = hashRun(*core, 120, 5);

        auto fresh = open(rom, argv[a]);
        bool loaded = fresh->loadState(state);
        uint64_t got = loaded ? hashRun(*fresh, 120, 5) : 0;

        // Restoring into the same core must also work, and junk must be refused.
        bool again = core->loadState(state) && hashRun(*core, 120, 5) == expected;
        std::vector<uint8_t> junk(state.begin(), state.begin() + state.size() / 2);
        bool refused = !core->loadState(junk);

        bool ok = loaded && got == expected && again && refused;
        std::printf("%s  %s (%zu KB state)\n", ok ? "PASS" : "FAIL", argv[a], state.size() / 1024);
        if (!ok) ++failures;
    }
    return failures ? 1 : 0;
}
