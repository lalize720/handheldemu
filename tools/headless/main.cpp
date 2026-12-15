// Headless runner for test ROMs: runs N frames, prints serial output and
// optionally writes the last frame as a PPM image.
//   emu_headless <rom> [frames] [out.ppm]
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>

#include "emu/core.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <rom> [frames] [out.ppm]\n", argv[0]);
        return 2;
    }
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
    int frames = argc > 2 ? std::atoi(argv[2]) : 600;

    emu::System sys = emu::detectSystem(rom, argv[1]);
    auto core = emu::createCore(sys);
    if (!core || !core->loadRom(rom)) {
        std::fprintf(stderr, "cannot load: %s\n", core ? core->error().c_str() : "unknown system");
        return 1;
    }
    std::fprintf(stderr, "system: %s\n", emu::systemName(core->system()));
    // Drain audio every frame and report its level, so sound can be checked headless.
    std::vector<int16_t> audio(8192);
    double sumSq = 0;
    size_t samples = 0;
    for (int i = 0; i < frames; ++i) {
        core->runFrame();
        size_t n;
        while ((n = core->drainAudio(audio.data(), audio.size() / 2)) > 0) {
            for (size_t k = 0; k < n * 2; ++k) sumSq += double(audio[k]) * audio[k];
            samples += n * 2;
        }
    }
    std::fprintf(stderr, "audio: %zu samples, rms %.0f\n", samples, samples ? std::sqrt(sumSq / samples) : 0.0);
    std::cout << core->serialOutput() << std::endl;
    // Blargg's newer tests also write their result to cartridge RAM: signature DE B0 61 at
    // 0xA001, status at 0xA000 (0 = passed, 0x80 = still running), text from 0xA004.
    std::vector<uint8_t> ram = core->saveRam();
    if (ram.size() > 4 && ram[1] == 0xDE && ram[2] == 0xB0 && ram[3] == 0x61) {
        std::string text;
        for (size_t i = 4; i < ram.size() && ram[i]; ++i) text += char(ram[i]);
        std::cout << text << "\n[cart-ram status " << int(ram[0]) << "]" << std::endl;
    }

    if (argc > 3) {
        std::ofstream out(argv[3], std::ios::binary);
        out << "P6\n" << core->width() << " " << core->height() << "\n255\n";
        const uint32_t* fb = core->framebuffer();
        for (int i = 0; i < core->width() * core->height(); ++i) {
            char px[3] = {char(fb[i] >> 16), char(fb[i] >> 8), char(fb[i])};
            out.write(px, 3);
        }
    }
    return 0;
}
