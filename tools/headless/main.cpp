// Headless runner for test ROMs: runs N frames, prints serial output and
// optionally writes the last frame as a PPM image.
//   emu_headless <rom> [frames] [out.ppm]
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
    for (int i = 0; i < frames; ++i) core->runFrame();
    std::cout << core->serialOutput() << std::endl;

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
