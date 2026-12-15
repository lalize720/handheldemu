// Drives the cartridge RTC exactly like Nintendo's SIIRTC library does
// (bit-banging the GPIO port) and checks the date and time it returns.
#include <cstdio>
#include <ctime>
#include <vector>

#include "../../core/src/gba/gba.h"

using emu::gba::Rtc;

namespace {
constexpr uint16_t SCK = 1, SIO = 2, CS = 4;
constexpr uint32_t DATA = 0xC4, DIR = 0xC6, CTRL = 0xC8;

void start(Rtc& r) {
    r.write(DATA, SCK);
    r.write(DATA, SCK | CS);
    r.write(DIR, 7);
}
void stop(Rtc& r) {
    r.write(DATA, SCK);
    r.write(DATA, SCK);
}
void writeCommand(Rtc& r, uint8_t v) {  // MSB first
    for (int i = 0; i < 8; ++i) {
        uint16_t bit = (v >> (7 - i)) & 1;
        r.write(DATA, uint16_t(bit << 1 | CS));
        r.write(DATA, uint16_t(bit << 1 | CS | SCK));
    }
}
void writeData(Rtc& r, uint8_t v) {  // LSB first
    for (int i = 0; i < 8; ++i) {
        uint16_t bit = (v >> i) & 1;
        r.write(DATA, uint16_t(bit << 1 | CS));
        r.write(DATA, uint16_t(bit << 1 | CS | SCK));
    }
}
uint8_t readData(Rtc& r) {  // LSB first
    uint8_t v = 0;
    for (int i = 0; i < 8; ++i) {
        r.write(DATA, CS);
        r.write(DATA, CS | SCK);
        uint8_t bit = (r.read(DATA) & SIO) >> 1;
        v = uint8_t(v >> 1 | bit << 7);
    }
    return v;
}
int fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0xF); }
}  // namespace

int main() {
    std::vector<uint8_t> rom(0x1000, 0);
    const char tag[] = "SIIRTC_V001";
    std::copy(tag, tag + sizeof(tag) - 1, rom.begin() + 0x800);
    Rtc rtc;
    rtc.detect(rom);
    if (!rtc.present()) { std::puts("FAIL: RTC not detected"); return 1; }
    rtc.write(CTRL, 1);
    int failures = 0;

    // Reset (cmd 0x60), then set 24-hour mode: write control (0x62) = 0x40.
    start(rtc); writeCommand(rtc, 0x60); stop(rtc);
    start(rtc); writeCommand(rtc, 0x62); writeData(rtc, 0x40); stop(rtc);

    // Read control (0x63).
    start(rtc); writeCommand(rtc, 0x63); rtc.write(DIR, 5);
    uint8_t control = readData(rtc); stop(rtc);
    if (control != 0x40) { std::printf("FAIL: control 0x%02X\n", control); ++failures; }

    // Read date and time (0x65): 7 bytes.
    start(rtc); writeCommand(rtc, 0x65); rtc.write(DIR, 5);
    uint8_t dt[7];
    for (auto& b : dt) b = readData(rtc);
    stop(rtc);

    std::time_t now = std::time(nullptr);
    std::tm t{};
    localtime_r(&now, &t);
    int year = fromBcd(dt[0]), month = fromBcd(dt[1]), day = fromBcd(dt[2]);
    int hour = fromBcd(dt[4] & 0x3F), minute = fromBcd(dt[5]);
    std::printf("RTC says 20%02d-%02d-%02d (weekday %d) %02d:%02d:%02d\n", year, month, day, fromBcd(dt[3]), hour,
                minute, fromBcd(dt[6]));
    if (year != t.tm_year % 100 || month != t.tm_mon + 1 || day != t.tm_mday) { std::puts("FAIL: date"); ++failures; }
    if (hour != t.tm_hour) { std::puts("FAIL: hour"); ++failures; }

    // Read time only (0x67): 3 bytes, must match the time part.
    start(rtc); writeCommand(rtc, 0x67); rtc.write(DIR, 5);
    uint8_t tm3[3];
    for (auto& b : tm3) b = readData(rtc);
    stop(rtc);
    if (fromBcd(tm3[0] & 0x3F) != hour || fromBcd(tm3[1]) < minute) { std::puts("FAIL: time"); ++failures; }

    // With read access disabled the port must not answer.
    rtc.write(CTRL, 0);
    if (rtc.readable()) { std::puts("FAIL: control register"); ++failures; }

    // Fixed clock (network link play): 2025-03-04 05:06:07 plus 90 emulated seconds.
    {
        uint64_t cycles = 90ull * 16777216;
        rtc.write(CTRL, 1);
        rtc.setFixedClock(1741064767, &cycles);
        start(rtc); writeCommand(rtc, 0x65); rtc.write(DIR, 5);
        uint8_t f[7];
        for (auto& b : f) b = readData(rtc);
        stop(rtc);
        bool ok = fromBcd(f[0]) == 25 && fromBcd(f[1]) == 3 && fromBcd(f[2]) == 4 && fromBcd(f[4] & 0x3F) == 5 &&
                  fromBcd(f[5]) == 7 && fromBcd(f[6]) == 37;
        std::printf("Fixed clock says 20%02d-%02d-%02d %02d:%02d:%02d\n", fromBcd(f[0]), fromBcd(f[1]), fromBcd(f[2]),
                    fromBcd(f[4] & 0x3F), fromBcd(f[5]), fromBcd(f[6]));
        if (!ok) { std::puts("FAIL: fixed clock"); ++failures; }
    }

    std::puts(failures ? "RTC test FAILED" : "RTC test passed");
    return failures ? 1 : 0;
}
