// GBA sound: two Direct Sound FIFO channels (8-bit PCM fed by DMA on timer
// overflow) mixed with the four Game Boy PSG channels.
#include <algorithm>

#include "gba.h"

namespace emu::gba {

namespace {
constexpr double kClock = 16777216.0;
constexpr int kSampleRate = 48000;
constexpr size_t kMaxBuffered = kSampleRate;
}  // namespace

uint32_t Apu::psgAddr(uint32_t off) {
    switch (off) {
        case 0x60: return 0xFF10; case 0x62: return 0xFF11; case 0x63: return 0xFF12;
        case 0x64: return 0xFF13; case 0x65: return 0xFF14;
        case 0x68: return 0xFF16; case 0x69: return 0xFF17; case 0x6C: return 0xFF18; case 0x6D: return 0xFF19;
        case 0x70: return 0xFF1A; case 0x72: return 0xFF1B; case 0x73: return 0xFF1C;
        case 0x74: return 0xFF1D; case 0x75: return 0xFF1E;
        case 0x78: return 0xFF20; case 0x79: return 0xFF21; case 0x7C: return 0xFF22; case 0x7D: return 0xFF23;
        case 0x80: return 0xFF24; case 0x81: return 0xFF25; case 0x84: return 0xFF26;
        default: break;
    }
    if (off >= 0x90 && off < 0xA0) return 0xFF30 + (off - 0x90);
    return 0;
}

void Apu::reset() {
    psg_.reset();
    psg_.setBuffered(false);
    psg_.write(0xFF26, 0x00);  // sound starts powered off on the GBA
    for (auto& f : fifo_) std::fill(std::begin(f), std::end(f), 0);
    fifoRead_[0] = fifoRead_[1] = fifoCount_[0] = fifoCount_[1] = 0;
    fifoSample_[0] = fifoSample_[1] = 0;
    seqCycles_ = psgCycles_ = 0;
    sampleAcc_ = 0;
    capL_ = capR_ = 0;
    accL_ = accR_ = 0;
    accCycles_ = 0;
    buffer_.clear();
}

uint8_t Apu::read8(uint32_t off) const {
    if (uint32_t a = psgAddr(off)) return psg_.read(uint16_t(a));
    return gba_.io()[off];
}

void Apu::write8(uint32_t off, uint8_t v) {
    if (uint32_t a = psgAddr(off)) { psg_.write(uint16_t(a), v); return; }
    if (off == 0x83) {  // SOUNDCNT_H high byte: FIFO reset bits
        for (int f = 0; f < 2; ++f) {
            if (v & (0x08 << (f * 4))) { fifoRead_[f] = fifoCount_[f] = 0; fifoSample_[f] = 0; }
        }
    }
}

void Apu::fifoWrite(int f, uint32_t word) {
    for (int i = 0; i < 4; ++i) {
        if (fifoCount_[f] >= 32) return;
        fifo_[f][(fifoRead_[f] + fifoCount_[f]) & 31] = int8_t(word >> (i * 8));
        ++fifoCount_[f];
    }
}

void Apu::timerOverflow(int timer, int count) {
    uint16_t cnt = uint16_t(gba_.io()[0x82] | gba_.io()[0x83] << 8);
    for (int f = 0; f < 2; ++f) {
        int select = (cnt >> (10 + f * 4)) & 1;
        if (select != timer) continue;
        for (int i = 0; i < count; ++i) {
            if (fifoCount_[f] > 0) {
                fifoSample_[f] = fifo_[f][fifoRead_[f]];
                fifoRead_[f] = (fifoRead_[f] + 1) & 31;
                --fifoCount_[f];
            }
        }
        if (fifoCount_[f] <= 16) gba_.dmaSoundRequest(f);
    }
}

void Apu::tick(int cycles) {
    psgCycles_ += cycles;
    if (psgCycles_ >= 4) {
        psg_.tick(psgCycles_ / 4);
        psgCycles_ &= 3;
    }
    seqCycles_ += cycles;
    while (seqCycles_ >= 32768) {  // 512 Hz frame sequencer
        seqCycles_ -= 32768;
        psg_.frameSequencerStep();
    }

    int l, r;
    mixNow(l, r);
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
        double outL = left - capL_, outR = right - capR_;
        capL_ = left - outL * 0.998;
        capR_ = right - outR * 0.998;
        // The hardware's 10-bit output (+-512 around SOUNDBIAS) maps onto the full 16-bit range.
        if (buffer_.size() < kMaxBuffered * 2) {
            buffer_.push_back(int16_t(std::clamp(outL * 64.0, -32768.0, 32767.0)));
            buffer_.push_back(int16_t(std::clamp(outR * 64.0, -32768.0, 32767.0)));
        }
    }
}

// Current output level: PSG and the two FIFOs mixed and clipped to the hardware's
// 10-bit range, as the real mixer does.
void Apu::mixNow(int& left, int& right) const {
    left = right = 0;
    const uint8_t* io = gba_.io();
    if (!(io[0x84] & 0x80)) return;
    uint16_t cnt = uint16_t(io[0x82] | io[0x83] << 8);
    int pl, pr;
    psg_.mix(pl, pr);
    static const int psgShift[4] = {2, 1, 0, 0};
    left = pl >> psgShift[cnt & 3];
    right = pr >> psgShift[cnt & 3];
    for (int f = 0; f < 2; ++f) {
        int s = fifoSample_[f] * ((cnt & (4 << f)) ? 4 : 2);
        if (cnt & (0x200 << (f * 4))) left += s;
        if (cnt & (0x100 << (f * 4))) right += s;
    }
    left = std::clamp(left, -512, 511);
    right = std::clamp(right, -512, 511);
}

size_t Apu::drain(int16_t* out, size_t maxFrames) {
    size_t frames = std::min(maxFrames, buffer_.size() / 2);
    std::copy(buffer_.begin(), buffer_.begin() + frames * 2, out);
    buffer_.erase(buffer_.begin(), buffer_.begin() + frames * 2);
    return frames;
}

}  // namespace emu::gba
