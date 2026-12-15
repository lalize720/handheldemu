// Rewind: after playing a while, stepping back must land exactly on earlier
// moments (the save state matches the one recorded then). Also reports memory use
// and the cost per frame.
//   emu_rewind_test <rom> [<rom> ...]
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

#include "emu/core.h"
#include "emu/rewind.h"

int main(int argc, char** argv) {
    int failures = 0;
    // Delta coding round trip on made-up data.
    {
        std::vector<uint8_t> a(10000), b(10000);
        for (size_t i = 0; i < a.size(); ++i) { a[i] = uint8_t(i * 7); b[i] = (i % 97 < 3 || i % 1000 == 5) ? uint8_t(i) : a[i]; }
        std::vector<uint8_t> d, x = b;
        emu::encodeDelta(a, b, d);
        bool ok = emu::applyDelta(x, d) && x == a;
        std::printf("%s  delta round trip (%zu bytes for 10000)\n", ok ? "PASS" : "FAIL", d.size());
        failures += !ok;
    }
    for (int r = 1; r < argc; ++r) {
        std::ifstream f(argv[r], std::ios::binary);
        std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
        auto core = emu::createCore(emu::detectSystem(rom, argv[r]));
        if (!core || !core->loadRom(rom)) { std::printf("SKIP  %s\n", argv[r]); continue; }
        emu::Rewinder rw(*core, 10.0);
        std::map<int, std::vector<uint8_t>> states;
        double spent = 0;
        const int frames = 900;
        for (int i = 1; i <= frames; ++i) {
            core->setButtons((i / 7) % 3 == 0 ? emu::BTN_A | emu::BTN_RIGHT : (i / 11) % 2 ? emu::BTN_START : 0);
            core->runFrame();
            auto t0 = std::chrono::steady_clock::now();
            rw.onFrame();
            spent += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (i > frames - 400) states[i] = core->saveState();
        }
        bool ok = true;
        int frame = frames;
        for (int k = 1; k <= 150 && ok; ++k) {
            if (!rw.stepBack()) { ok = false; break; }
            frame -= 2;
            ok = core->saveState() == states[frame];
        }
        std::printf("%s  %s: 150 steps back match (%.1f s kept, %.1f MB, %.2f ms per frame)\n", ok ? "PASS" : "FAIL",
                    argv[r], rw.secondsAvailable() + 300.0 / core->framesPerSecond(), rw.memoryUsed() / 1048576.0,
                    spent / frames);
        failures += !ok;
        // Playing on after rewinding keeps recording.
        for (int i = 0; i < 20; ++i) { core->runFrame(); rw.onFrame(); }
        bool again = rw.stepBack() && rw.stepBack();
        std::printf("%s  %s: recording continues after a rewind\n", again ? "PASS" : "FAIL", argv[r]);
        failures += !again;
    }
    std::puts(failures ? "Rewind test FAILED" : "Rewind test passed");
    return failures ? 1 : 0;
}
