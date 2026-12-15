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

void Apu::reset() {
    ch_ = {};
    regs_.fill(0);
    power_ = true;
    seqStep_ = 0;
    sampleAcc_ = 0;
    buffer_.clear();
    capL_ = capR_ = 0;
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

uint8_t Apu::read(uint16_t addr) const {
    int i = addr - 0xFF10;
    if (addr >= 0xFF30) return regs_[i];
    if (addr == 0xFF26) {
        uint8_t v = power_ ? 0x80 : 0;
        for (int n = 0; n < 4; ++n) if (ch_[n].enabled) v |= uint8_t(1 << n);
        return v | 0x70;
    }
    return regs_[i] | kReadMask[i];
}

void Apu::write(uint16_t addr, uint8_t v) {
    int i = addr - 0xFF10;
    if (addr >= 0xFF30) { regs_[i] = v; return; }
    if (addr == 0xFF26) {
        bool on = v & 0x80;
        if (power_ && !on) {
            for (int r = 0; r < 0x16; ++r) regs_[r] = 0;
            for (auto& c : ch_) { c.enabled = false; c.dacOn = false; }
        }
        if (!power_ && on) seqStep_ = 0;
        power_ = on;
        return;
    }
    if (!power_) return;
    if (addr > 0xFF26) return;
    regs_[i] = v;

    int n = i / 5;  // channel number for FF10-FF23
    if (addr >= 0xFF24 || n > 3) return;
    Channel& c = ch_[n];
    switch (i % 5) {
        case 0:
            if (n == 0) {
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
        case 4:
            if (n < 3) c.freq = (c.freq & 0xFF) | ((v & 7) << 8);
            c.lengthEnable = v & 0x40;
            if (v & 0x80) trigger(n);
            break;
    }
}

int Apu::sweepCalc() {
    Channel& c = ch_[0];
    int delta = c.shadowFreq >> c.sweepShift;
    int nf = c.sweepNegate ? c.shadowFreq - delta : c.shadowFreq + delta;
    if (nf > 2047) c.enabled = false;
    return nf;
}

void Apu::trigger(int n) {
    if (n < 0 || n > 3) return;
    Channel& c = ch_[n];
    c.enabled = c.dacOn;
    if (c.length == 0) c.length = n == 2 ? 256 : 64;
    switch (n) {
        case 0: case 1: c.timer = (2048 - c.freq) * 4; break;
        case 2: c.timer = (2048 - c.freq) * 2; c.wavePos = 0; break;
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
            case 2: {
                uint8_t byte = regs_[0x20 + c.wavePos / 2];
                int s = (c.wavePos & 1) ? (byte & 0xF) : (byte >> 4);
                digital = c.waveVolume ? s >> (c.waveVolume - 1) : 0;
                break;
            }
            case 3: digital = (~c.lfsr & 1) ? c.volume : 0; break;
        }
    }
    return digital * 2 - 15;  // DAC: 0..15 -> -15..+15
}

void Apu::tick(int cycles) {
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
                        c.timer += (2048 - c.freq) * 2;
                        c.wavePos = (c.wavePos + 1) & 31;
                        break;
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
    sampleAcc_ += cycles * double(kSampleRate);
    while (sampleAcc_ >= kClock) {
        sampleAcc_ -= kClock;
        int left = 0, right = 0;
        mix(left, right);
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
