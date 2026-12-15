// Four-channel Game Boy APU: two square waves (one with sweep), a wave
// channel and a noise channel, mixed to 48 kHz stereo.
#include "gb.h"

#include <algorithm>

namespace emu::gb {

namespace {
constexpr uint8_t kDuty[4] = {0x01, 0x81, 0x87, 0x7E};
constexpr int kNoiseDivisor[8] = {8, 16, 32, 48, 64, 80, 96, 112};
constexpr uint8_t kReadMask[0x30] = {
    0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0xFF,
    0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0};
constexpr double kClock = 4194304.0;
constexpr size_t kMaxBuffered = Apu::kSampleRate;  // one second of stereo frames
}  // namespace

void Apu::reset(bool cgb) {
    ch_ = {};
    quirks_ = {};
    quirks_.cgb = cgb;
    regs_.fill(0);
    power_ = true;
    seqStep_ = 0;
    sampleAcc_ = 0;
    buffer_.clear();
    capL_ = capR_ = 0;
    accL_ = accR_ = 0;
    accCycles_ = 0;
    // Post-boot register values.
    write(0xFF26, 0xF1);
    write(0xFF10, 0x80); write(0xFF11, 0xBF); write(0xFF12, 0xF3); write(0xFF14, 0xBF);
    write(0xFF16, 0x3F); write(0xFF17, 0x00); write(0xFF19, 0xBF);
    write(0xFF1A, 0x7F); write(0xFF1B, 0xFF); write(0xFF1C, 0x9F); write(0xFF1E, 0xBF);
    write(0xFF20, 0xFF); write(0xFF21, 0x00); write(0xFF22, 0x00); write(0xFF23, 0xBF);
    write(0xFF24, 0x77); write(0xFF25, 0xF3);
    ch_[0].enabled = true;  // boot ROM leaves channel 1 on (silent)
    ch_[1].enabled = ch_[2].enabled = ch_[3].enabled = false;
}

// While the wave channel plays, wave RAM accesses go to the byte the channel is
// reading. On the DMG that only works in the same moment the channel reads it;
// at any other time reads return FF and writes are ignored.
bool Apu::waveRamAccessible() const {
    return quirks_.cgb || quirks_.waveSinceRead < 2;
}

uint8_t Apu::read(uint16_t addr) const {
    int i = addr - 0xFF10;
    if (addr >= 0xFF30) {
        if (!ch_[2].enabled) return regs_[i];
        return waveRamAccessible() ? regs_[0x20 + ch_[2].wavePos / 2] : 0xFF;
    }
    if (addr == 0xFF26) {
        uint8_t v = power_ ? 0x80 : 0;
        for (int n = 0; n < 4; ++n) if (ch_[n].enabled) v |= uint8_t(1 << n);
        return v | 0x70;
    }
    return regs_[i] | kReadMask[i];
}

void Apu::write(uint16_t addr, uint8_t v) {
    int i = addr - 0xFF10;
    if (addr >= 0xFF30) {
        if (!ch_[2].enabled) regs_[i] = v;
        else if (waveRamAccessible()) regs_[0x20 + ch_[2].wavePos / 2] = v;
        return;
    }
    if (addr == 0xFF26) {
        bool on = v & 0x80;
        if (power_ && !on) {
            // Powering off clears every sound register and all channel state. On the
            // DMG the length counters survive (and stay writable while off).
            std::array<int, 4> lengths{};
            for (int n = 0; n < 4; ++n) lengths[n] = ch_[n].length;
            for (int r = 0; r < 0x16; ++r) regs_[r] = 0;
            ch_ = {};
            if (!quirks_.cgb) for (int n = 0; n < 4; ++n) ch_[n].length = lengths[n];
            quirks_.negateUsed = false;
            quirks_.waveSample = 0;
        }
        if (!power_ && on) seqStep_ = 0;
        power_ = on;
        return;
    }
    if (addr > 0xFF26) return;
    int n = i / 5;  // channel number for FF10-FF23
    if (!power_) {
        // DMG only: length counters can be loaded while the APU is off.
        if (!quirks_.cgb && addr < 0xFF24 && i % 5 == 1)
            ch_[n].length = n == 2 ? 256 - v : 64 - (v & 0x3F);
        return;
    }
    regs_[i] = v;

    if (addr >= 0xFF24 || n > 3) return;
    Channel& c = ch_[n];
    switch (i % 5) {
        case 0:
            if (n == 0) {
                // Clearing negate after a negated calculation disables the channel.
                if (c.sweepNegate && !(v & 8) && quirks_.negateUsed) c.enabled = false;
                c.sweepPeriod = (v >> 4) & 7;
                c.sweepNegate = v & 8;
                c.sweepShift = v & 7;
            } else if (n == 2) {
                c.dacOn = v & 0x80;
                if (!c.dacOn) c.enabled = false;
            }
            break;
        case 1:
            if (n == 2) c.length = 256 - v;
            else c.length = 64 - (v & 0x3F);
            if (n < 2) c.duty = v >> 6;
            break;
        case 2:
            if (n == 2) {
                c.waveVolume = (v >> 5) & 3;
            } else {
                c.envInit = v >> 4;
                c.envUp = v & 8;
                c.envPeriod = v & 7;
                c.dacOn = (v & 0xF8) != 0;
                if (!c.dacOn) c.enabled = false;
            }
            break;
        case 3:
            if (n == 3) {
                c.clockShift = v >> 4;
                c.widthMode = v & 8;
                c.divisor = v & 7;
            } else {
                c.freq = (c.freq & 0x700) | v;
            }
            break;
        case 4: {
            if (n < 3) c.freq = (c.freq & 0xFF) | ((v & 7) << 8);
            bool wasEnabled = c.lengthEnable;
            c.lengthEnable = v & 0x40;
            // If the frame sequencer's next step won't clock length, enabling length
            // clocks it once right away.
            bool skips = (seqStep_ & 1) != 0;
            if (skips && !wasEnabled && c.lengthEnable && c.length > 0) {
                if (--c.length == 0 && !(v & 0x80)) c.enabled = false;
            }
            if (v & 0x80) trigger(n, skips);
            break;
        }
    }
}

int Apu::sweepCalc() {
    Channel& c = ch_[0];
    int delta = c.shadowFreq >> c.sweepShift;
    int nf = c.sweepNegate ? c.shadowFreq - delta : c.shadowFreq + delta;
    if (c.sweepNegate) quirks_.negateUsed = true;
    if (nf > 2047) c.enabled = false;
    return nf;
}

void Apu::trigger(int n, bool nextStepSkipsLength) {
    if (n < 0 || n > 3) return;
    Channel& c = ch_[n];
    if (n == 2 && !quirks_.cgb && c.enabled && c.timer <= 2) {
        // DMG bug: retriggering the wave channel just as it reads wave RAM
        // overwrites the start of wave RAM with the bytes being read.
        int pos = ((c.wavePos + 1) & 31) / 2;
        if (pos < 4) regs_[0x20] = regs_[0x20 + pos];
        else for (int k = 0; k < 4; ++k) regs_[0x20 + k] = regs_[0x20 + (pos & ~3) + k];
    }
    c.enabled = c.dacOn;
    if (c.length == 0) {
        c.length = n == 2 ? 256 : 64;
        if (c.lengthEnable && nextStepSkipsLength) --c.length;
    }
    switch (n) {
        case 0: case 1: c.timer = (2048 - c.freq) * 4; break;
        // The wave channel waits a few extra cycles, then starts reading at sample 1.
        case 2: c.timer = (2048 - c.freq) * 2 + 6; c.wavePos = 0; break;
        case 3: c.timer = kNoiseDivisor[c.divisor] << c.clockShift; c.lfsr = 0x7FFF; break;
    }
    if (n != 2) {
        c.volume = c.envInit;
        c.envTimer = c.envPeriod ? c.envPeriod : 8;
    }
    if (n == 0) {
        c.shadowFreq = c.freq;
        c.sweepTimer = c.sweepPeriod ? c.sweepPeriod : 8;
        c.sweepEnabled = c.sweepPeriod || c.sweepShift;
        quirks_.negateUsed = false;
        if (c.sweepShift) sweepCalc();
    }
}

void Apu::frameSequencerStep() {
    if (!power_) return;
    int step = seqStep_;
    seqStep_ = (seqStep_ + 1) & 7;
    if ((step & 1) == 0) {  // length counters, 256 Hz
        for (auto& c : ch_) {
            if (c.lengthEnable && c.length > 0 && --c.length == 0) c.enabled = false;
        }
    }
    if (step == 2 || step == 6) {  // sweep, 128 Hz
        Channel& c = ch_[0];
        if (--c.sweepTimer <= 0) {
            c.sweepTimer = c.sweepPeriod ? c.sweepPeriod : 8;
            if (c.sweepEnabled && c.sweepPeriod) {
                int nf = sweepCalc();
                if (nf <= 2047 && c.sweepShift) {
                    c.freq = c.shadowFreq = nf;
                    sweepCalc();
                }
            }
        }
    }
    if (step == 7) {  // volume envelopes, 64 Hz
        for (int n : {0, 1, 3}) {
            Channel& c = ch_[n];
            if (!c.envPeriod) continue;
            if (--c.envTimer <= 0) {
                c.envTimer = c.envPeriod;
                if (c.envUp && c.volume < 15) ++c.volume;
                else if (!c.envUp && c.volume > 0) --c.volume;
            }
        }
    }
}

int Apu::sample(int n) const {
    const Channel& c = ch_[n];
    if (!c.dacOn) return 0;
    int digital = 0;
    if (c.enabled) {
        switch (n) {
            case 0: case 1: digital = ((kDuty[c.duty] >> (7 - c.dutyPos)) & 1) ? c.volume : 0; break;
            case 2:
                digital = c.waveVolume ? quirks_.waveSample >> (c.waveVolume - 1) : 0;
                break;
            case 3: digital = (~c.lfsr & 1) ? c.volume : 0; break;
        }
    }
    return digital * 2 - 15;  // DAC: 0..15 -> -15..+15
}

void Apu::tick(int cycles) {
    if (quirks_.waveSinceRead < 1000) quirks_.waveSinceRead += cycles;
    if (power_) {
        for (int n = 0; n < 4; ++n) {
            Channel& c = ch_[n];
            c.timer -= cycles;
            while (c.timer <= 0) {
                switch (n) {
                    case 0: case 1:
                        c.timer += (2048 - c.freq) * 4;
                        c.dutyPos = (c.dutyPos + 1) & 7;
                        break;
                    case 2:
                    {
                        int ago = -c.timer;  // the read happened this many cycles before now
                        c.timer += (2048 - c.freq) * 2;
                        c.wavePos = (c.wavePos + 1) & 31;
                        uint8_t byte = regs_[0x20 + c.wavePos / 2];
                        quirks_.waveSample = uint8_t((c.wavePos & 1) ? (byte & 0xF) : (byte >> 4));
                        if (c.enabled) quirks_.waveSinceRead = ago;
                        break;
                    }
                    case 3: {
                        c.timer += kNoiseDivisor[c.divisor] << c.clockShift;
                        int bit = (c.lfsr ^ (c.lfsr >> 1)) & 1;
                        c.lfsr = uint16_t((c.lfsr >> 1) | (bit << 14));
                        if (c.widthMode) c.lfsr = uint16_t((c.lfsr & ~0x40) | (bit << 6));
                        break;
                    }
                }
            }
        }
    }

    if (!buffered_) return;
    int l = 0, r = 0;
    mix(l, r);
    accL_ += int64_t(l) * cycles;
    accR_ += int64_t(r) * cycles;
    accCycles_ += cycles;
    sampleAcc_ += cycles * double(kSampleRate);
    while (sampleAcc_ >= kClock) {
        sampleAcc_ -= kClock;
        double left = accCycles_ ? double(accL_) / accCycles_ : l;
        double right = accCycles_ ? double(accR_) / accCycles_ : r;
        accL_ = accR_ = 0;
        accCycles_ = 0;
        // Simple high-pass filter to remove the DAC's DC offset.
        double outL = left - capL_, outR = right - capR_;
        capL_ = left - outL * 0.996;
        capR_ = right - outR * 0.996;
        if (buffer_.size() < kMaxBuffered * 2) {
            buffer_.push_back(int16_t(std::clamp(outL * 32.0, -32768.0, 32767.0)));
            buffer_.push_back(int16_t(std::clamp(outR * 32.0, -32768.0, 32767.0)));
        }
    }
}

void Apu::mix(int& left, int& right) const {
    left = right = 0;
    if (!power_) return;
    uint8_t pan = regs_[0x15];
    for (int n = 0; n < 4; ++n) {
        int s = sample(n);
        if (pan & (0x10 << n)) left += s;
        if (pan & (0x01 << n)) right += s;
    }
    left *= ((regs_[0x14] >> 4) & 7) + 1;
    right *= (regs_[0x14] & 7) + 1;
}

size_t Apu::drain(int16_t* out, size_t maxFrames) {
    size_t frames = std::min(maxFrames, buffer_.size() / 2);
    std::copy(buffer_.begin(), buffer_.begin() + frames * 2, out);
    buffer_.erase(buffer_.begin(), buffer_.begin() + frames * 2);
    return frames;
}

}  // namespace emu::gb
