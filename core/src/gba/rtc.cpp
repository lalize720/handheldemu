// Cartridge real-time clock (Seiko S-3511) behind the GPIO port, serial
// protocol as documented in GBATEK. The clock reads the host's local time.
#include <algorithm>
#include <cstring>
#include <ctime>

#include "gba.h"

namespace emu::gba {

namespace {
// Data bytes per command (command number = bits 4-6 of the command byte).
constexpr int kCommandBytes[8] = {0, 0, 7, 0, 1, 0, 3, 0};
enum Command { kReset = 0, kDateTime = 2, kForceIrq = 3, kControl = 4, kTime = 6 };
constexpr uint8_t kPinSck = 1, kPinSio = 2, kPinCs = 4;

uint8_t bcd(int v) { return uint8_t((v / 10) << 4 | (v % 10)); }
}  // namespace

void Rtc::detect(const std::vector<uint8_t>& rom) {
    // Games using Nintendo's RTC library embed its name.
    const char* tag = "SIIRTC_V";
    present_ = std::search(rom.begin(), rom.end(), tag, tag + std::strlen(tag)) != rom.end();
    readable_ = false;
    pins_ = direction_ = 0;
    transferStep_ = 0;
    bits_ = 0;
    bitsRead_ = bytesRemaining_ = 0;
    commandActive_ = false;
    command_ = 0;
    control_ = 0x40;
}

uint16_t Rtc::read(uint32_t off) const {
    switch (off & ~1u) {
        case 0xC4: return pins_;
        case 0xC6: return direction_;
        case 0xC8: return readable_ ? 1 : 0;
        default: return 0;
    }
}

void Rtc::write(uint32_t off, uint16_t v) {
    switch (off & ~1u) {
        case 0xC4: writePins(uint8_t(v & 0xF)); break;
        case 0xC6: direction_ = uint8_t(v & 0xF); break;
        case 0xC8: readable_ = v & 1; break;
        default: break;
    }
}

void Rtc::latchTime() {
    std::tm t{};
    if (fixedCycles_) {
        std::time_t now = std::time_t(fixedBase_ + int64_t(*fixedCycles_ / 16777216));
#if defined(_WIN32)
        gmtime_s(&t, &now);
#else
        gmtime_r(&now, &t);
#endif
    } else {
        std::time_t now = std::time(nullptr);
#if defined(_WIN32)
        localtime_s(&t, &now);
#else
        localtime_r(&now, &t);
#endif
    }
    time_[0] = bcd((t.tm_year + 1900) % 100);
    time_[1] = bcd(t.tm_mon + 1);
    time_[2] = bcd(t.tm_mday);
    time_[3] = bcd(t.tm_wday);
    // 24-hour mode (what Pokemon uses) or 12-hour mode. No AM/PM flag, as in mGBA.
    time_[4] = (control_ & 0x40) ? bcd(t.tm_hour) : bcd(t.tm_hour % 12);
    time_[5] = bcd(t.tm_min);
    time_[6] = bcd(std::min(t.tm_sec, 59));
}

int Rtc::outputBit() const {
    if (!commandActive_) return 0;
    uint8_t byte = 0;
    switch ((command_ >> 4) & 7) {
        case kControl: byte = control_; break;
        case kDateTime:
        case kTime: byte = time_[7 - bytesRemaining_]; break;
        default: break;
    }
    return (byte >> bitsRead_) & 1;
}

void Rtc::processByte() {
    --bytesRemaining_;
    if (!commandActive_) {
        uint8_t cmd = uint8_t(bits_);
        if ((cmd & 0x0F) == 0x06) {
            command_ = cmd;
            int n = (cmd >> 4) & 7;
            bytesRemaining_ = kCommandBytes[n];
            commandActive_ = bytesRemaining_ > 0;
            if (n == kReset) control_ = 0;
            else if (n == kDateTime || n == kTime) latchTime();
        }
    } else if (((command_ >> 4) & 7) == kControl) {
        control_ = uint8_t(bits_);
    }
    bits_ = 0;
    bitsRead_ = 0;
    if (bytesRemaining_ <= 0) {
        bytesRemaining_ = 0;
        commandActive_ = false;
        command_ = 0;
    }
}

void Rtc::writePins(uint8_t v) {
    // Only pins configured as outputs (direction bit set) are driven by the game.
    pins_ = uint8_t((pins_ & ~direction_) | (v & direction_));
    switch (transferStep_) {
        case 0:  // waiting for SCK high, CS low
            if ((pins_ & (kPinSck | kPinCs)) == kPinSck) transferStep_ = 1;
            break;
        case 1:  // then CS high starts a transfer
            if ((pins_ & (kPinSck | kPinCs)) == (kPinSck | kPinCs)) transferStep_ = 2;
            else if ((pins_ & (kPinSck | kPinCs)) != kPinSck) transferStep_ = 0;
            break;
        case 2:
            if (!(pins_ & kPinSck)) {
                // Clock low: the game presents the next bit on SIO.
                bits_ &= ~(1u << bitsRead_);
                bits_ |= uint32_t((pins_ & kPinSio) >> 1) << bitsRead_;
            } else if (pins_ & kPinCs) {
                // Clock rising edge with CS still high: a bit is transferred.
                if (direction_ & kPinSio) {  // game is writing
                    if (++bitsRead_ == 8) processByte();
                } else {  // game is reading: drive SIO with the next output bit
                    pins_ = uint8_t((pins_ & ~kPinSio) | (outputBit() << 1));
                    if (++bitsRead_ == 8) {
                        bitsRead_ = 0;
                        if (--bytesRemaining_ <= 0) {
                            bytesRemaining_ = 0;
                            commandActive_ = false;
                            command_ = 0;
                        }
                    }
                }
            } else {
                // CS dropped: transfer finished.
                bits_ = 0;
                bitsRead_ = bytesRemaining_ = 0;
                commandActive_ = false;
                command_ = 0;
                transferStep_ = pins_ & kPinSck;
            }
            break;
    }
}

}  // namespace emu::gba
