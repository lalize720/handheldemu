// Checks the Game Boy APU's output filtering: an audible tone comes through at
// full level, and a tone far above hearing (which point sampling would alias
// down into the audible range) is averaged away.
#include <cmath>
#include <cstdio>
#include <vector>

#include "../../core/src/gb/gb.h"

using emu::gb::Apu;

namespace {
// Plays channel 2 (square, 50% duty, full volume) with frequency register f for
// half a second and returns the RMS of the output after the high-pass settles.
double toneRms(int f) {
    Apu apu;
    apu.reset(false);
    apu.write(0xFF25, 0x22);  // ch2 to both sides
    apu.write(0xFF16, 0x80);  // 50% duty
    apu.write(0xFF17, 0xF0);  // volume 15, no envelope
    apu.write(0xFF18, uint8_t(f & 0xFF));
    apu.write(0xFF19, uint8_t(0x80 | (f >> 8)));  // trigger
    std::vector<int16_t> buf(4096);
    double sum = 0;
    size_t count = 0, seen = 0;
    for (int m = 0; m < 4194304 / 2 / 4; ++m) {  // half a second of M-cycles
        apu.tick(4);
        size_t n;
        while ((n = apu.drain(buf.data(), buf.size() / 2)) > 0) {
            for (size_t i = 0; i < n * 2; ++i, ++seen) {
                if (seen < 9600) continue;  // skip the first 0.1 s
                sum += double(buf[i]) * buf[i];
                ++count;
            }
        }
    }
    return count ? std::sqrt(sum / count) : 0;
}
}  // namespace

int main() {
    double audible = toneRms(1750);   // 131072 / (2048 - 1750) = 440 Hz
    double ultrasonic = toneRms(2047);  // 131072 Hz
    std::printf("440 Hz rms %.0f, 131 kHz rms %.0f\n", audible, ultrasonic);
    if (audible < 1000) { std::printf("FAIL: audible tone too quiet\n"); return 1; }
    if (ultrasonic > audible * 0.1) { std::printf("FAIL: ultrasonic tone aliased into output\n"); return 1; }
    std::printf("APU test passed\n");
    return 0;
}
