// Game Boy / Game Boy Color core.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../common/cheats.h"
#include "../common/state.h"
#include "emu/core.h"

namespace emu::gb {

class GameBoy;

// ---------------------------------------------------------------- Cartridge
class Cartridge {
public:
    void serialize(StateIO& s);
    bool load(const std::vector<uint8_t>& rom, std::string& error);
    uint8_t read(uint16_t addr) const;       // 0000-7FFF and A000-BFFF
    void write(uint16_t addr, uint8_t value);  // 0000-7FFF and A000-BFFF
    bool cgbFlag() const { return cgb_; }
    bool cgbOnly() const { return cgbOnly_; }
    bool hasBattery() const { return battery_; }
    std::vector<uint8_t>& ram() { return ram_; }
    const std::vector<uint8_t>& ram() const { return ram_; }
    std::string title() const { return title_; }
    void tickRtc(int cpuCycles);  // MBC3 real-time clock
    // Cheat ROM patches (Game Genie). Replaces the previous set.
    void setPatches(const std::vector<RomPatch>& patches);

private:
    enum class Mbc { None, Mbc1, Mbc2, Mbc3, Mbc5 };
    std::vector<uint8_t> rom_;
    std::vector<uint8_t> ram_;
    Mbc mbc_ = Mbc::None;
    bool battery_ = false, rtcPresent_ = false, cgb_ = false, cgbOnly_ = false;
    std::string title_;
    size_t romBanks_ = 2, ramBanks_ = 0;
    bool ramEnabled_ = false;
    unsigned romBank_ = 1, ramBank_ = 0, bankHi_ = 0;
    bool mbc1Mode_ = false;
    // MBC3 RTC: seconds, minutes, hours, day low, day high/flags
    std::array<uint8_t, 5> rtc_{}, rtcLatched_{};
    uint8_t rtcLatchPrev_ = 0xFF;
    int rtcSubCycles_ = 0;
    std::vector<std::pair<uint32_t, uint8_t>> patched_;  // ROM offset, original byte
};

// ---------------------------------------------------------------- CPU (Sharp SM83)
class Cpu {
public:
    void serialize(StateIO& s);
    explicit Cpu(GameBoy& gb) : gb_(gb) {}
    void reset(bool cgb);
    void step();  // one instruction (or one halted M-cycle)

    // registers
    uint8_t a = 0, f = 0, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
    uint16_t sp = 0, pc = 0;
    bool ime = false, halted = false, stopped = false;

private:
    GameBoy& gb_;
    int eiDelay_ = 0;
    bool haltBug_ = false;

    uint8_t read(uint16_t addr);
    void write(uint16_t addr, uint8_t v);
    void idle();
    uint8_t fetch();
    uint16_t fetch16();
    void push(uint16_t v);
    uint16_t pop();

    uint16_t bc() const { return uint16_t(b << 8 | c); }
    uint16_t de() const { return uint16_t(d << 8 | e); }
    uint16_t hl() const { return uint16_t(h << 8 | l); }
    uint16_t af() const { return uint16_t(a << 8 | f); }
    void setBc(uint16_t v) { b = v >> 8; c = v & 0xFF; }
    void setDe(uint16_t v) { d = v >> 8; e = v & 0xFF; }
    void setHl(uint16_t v) { h = v >> 8; l = v & 0xFF; }
    void setAf(uint16_t v) { a = v >> 8; f = v & 0xF0; }

    uint8_t getR8(int idx);
    void setR8(int idx, uint8_t v);
    uint16_t getR16(int idx);
    void setR16(int idx, uint16_t v);
    bool cond(int cc) const;
    void alu(int op, uint8_t v);
    void execute(uint8_t op);
    void executeCb();
    bool serviceInterrupts();
};

// ---------------------------------------------------------------- PPU
class Ppu {
public:
    void serialize(StateIO& s);
    explicit Ppu(GameBoy& gb) : gb_(gb) {}
    void reset(bool cgb);
    void tick(int dots);
    uint8_t readReg(uint16_t addr) const;
    void writeReg(uint16_t addr, uint8_t v);
    uint8_t readVram(uint16_t addr) const;
    void writeVram(uint16_t addr, uint8_t v);
    uint8_t readOam(uint16_t addr) const;
    void writeOam(uint16_t addr, uint8_t v);
    void oamDmaWrite(uint8_t index, uint8_t v) { oam_[index] = v; }
    bool frameReady() { bool r = frameReady_; frameReady_ = false; return r; }
    int mode() const { return stat_ & 3; }
    bool lcdOn() const { return lcdc_ & 0x80; }
    const uint32_t* framebuffer() const { return front_.data(); }
    uint8_t vramBank() const { return vbk_; }
    void setVramBank(uint8_t v) { vbk_ = v & 1; }
    uint8_t vramRaw(int bank, uint16_t off) const { return vram_[bank * 0x2000 + off]; }
    void vramRawWrite(int bank, uint16_t off, uint8_t v) { vram_[bank * 0x2000 + off] = v; }

private:
    GameBoy& gb_;
    bool cgb_ = false;
    std::array<uint8_t, 0x4000> vram_{};
    std::array<uint8_t, 0xA0> oam_{};
    std::array<uint8_t, 64> bgPal_{}, objPal_{};
    uint8_t bcps_ = 0, ocps_ = 0;
    uint8_t lcdc_ = 0, stat_ = 0, scy_ = 0, scx_ = 0, ly_ = 0, lyc_ = 0;
    uint8_t bgp_ = 0, obp0_ = 0, obp1_ = 0, wy_ = 0, wx_ = 0, vbk_ = 0, opri_ = 0;
    int dot_ = 0;
    int windowLine_ = 0;
    bool windowTriggered_ = false;
    bool statLine_ = false;
    bool frameReady_ = false;
    std::array<uint32_t, 160 * 144> back_{}, front_{};

    void setMode(int m);
    void updateStat();
    void renderLine();
    uint32_t dmgColor(uint8_t pal, int idx) const;
    uint32_t cgbColor(const std::array<uint8_t, 64>& pal, int palette, int idx) const;
};

// ---------------------------------------------------------------- APU
class Apu {
public:
    void serialize(StateIO& s);
    void serializeQuirks(StateIO& s);
    // cgb selects the Color/GBA behaviour of the hardware quirks (length counters
    // on power-off, wave RAM access while the wave channel plays).
    void reset(bool cgb = true);
    void tick(int cpuCycles);  // at 4.194304 MHz (normal speed) clock
    uint8_t read(uint16_t addr) const;
    void write(uint16_t addr, uint8_t v);
    void frameSequencerStep();  // called on DIV bit falling edge (512 Hz)
    size_t drain(int16_t* out, size_t maxFrames);
    // Current mixed output of the four channels (range about +-480), before filtering.
    // The GBA reuses these channels and does its own resampling.
    void mix(int& left, int& right) const;
    void setBuffered(bool on) { buffered_ = on; }
    static constexpr int kSampleRate = 48000;

private:
    struct Channel {
        bool enabled = false, dacOn = false, lengthEnable = false;
        int length = 0;
        int volume = 0, envInit = 0, envPeriod = 0, envTimer = 0;
        bool envUp = false;
        int freq = 0, timer = 0, duty = 0, dutyPos = 0;
        // sweep (ch1)
        int sweepPeriod = 0, sweepShift = 0, sweepTimer = 0, shadowFreq = 0;
        bool sweepNegate = false, sweepEnabled = false;
        // noise (ch4)
        uint16_t lfsr = 0x7FFF;
        int divisor = 0, clockShift = 0;
        bool widthMode = false;
        // wave (ch3)
        int wavePos = 0, waveVolume = 0;
    };
    std::array<Channel, 4> ch_{};
    // State added after save-state version 1, kept apart so old states still load.
    struct Quirks {
        bool cgb = true;
        bool negateUsed = false;   // ch1 sweep did a subtraction since the last trigger
        uint8_t waveSample = 0;    // ch3 sample buffer (last nibble read from wave RAM)
        int waveSinceRead = 1000;  // cycles since ch3 last read wave RAM
    } quirks_;
    std::array<uint8_t, 0x30> regs_{};  // FF10-FF3F raw
    bool power_ = false;
    int seqStep_ = 0;
    double sampleAcc_ = 0;
    double capL_ = 0, capR_ = 0;  // high-pass filter state
    // Output is averaged over each 48 kHz sample period instead of point-sampled,
    // which removes most aliasing from high-pitched square waves.
    int64_t accL_ = 0, accR_ = 0;
    int accCycles_ = 0;
    bool buffered_ = true;
    std::vector<int16_t> buffer_;

    void trigger(int n, bool nextStepSkipsLength);
    int sweepCalc();
    bool waveRamAccessible() const;
    int sample(int n) const;
};

// ---------------------------------------------------------------- System
class GameBoy final : public Core {
public:
    GameBoy();
    System system() const override { return cgbMode_ ? System::GBC : System::GB; }
    bool loadRom(const std::vector<uint8_t>& rom) override;
    void reset() override;
    void runFrame() override;
    int width() const override { return 160; }
    int height() const override { return 144; }
    const uint32_t* framebuffer() const override { return ppu_.framebuffer(); }
    void setButtons(uint32_t buttons) override { buttons_ = buttons; }
    size_t drainAudio(int16_t* out, size_t maxFrames) override { return apu_.drain(out, maxFrames); }
    int audioSampleRate() const override { return Apu::kSampleRate; }
    std::vector<uint8_t> saveRam() const override;
    void loadSaveRam(const std::vector<uint8_t>& data) override;
    std::string serialOutput() const override { return serial_; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const std::vector<uint8_t>& data) override;
    std::string setCheats(const std::vector<std::string>& cheats) override;
    double framesPerSecond() const override { return 4194304.0 / 70224.0; }

    ~GameBoy() override;
    bool connectLink(Core* other, bool parent) override;
    uint64_t emulatedTime() const override { return time_; }
    void beginFrame() override;
    void runUntil(uint64_t time) override;
    // Called by the linked partner when its internal-clock transfer finishes:
    // swaps bytes if this side is waiting with the external clock, else returns FF.
    uint8_t linkExchange(uint8_t fromMaster);

    // Forces DMG mode even for CGB-capable ROMs (set before reset()).
    void setForceDmg(bool v) { forceDmg_ = v; }
    bool cgbMode() const { return cgbMode_; }
    bool doubleSpeed() const { return doubleSpeed_; }

    // Bus, used by the CPU. Each call costs one M-cycle.
    uint8_t busRead(uint16_t addr);
    void busWrite(uint16_t addr, uint8_t v);
    void tickMCycle();
    void requestInterrupt(int bit) { if_ |= uint8_t(1 << bit); }
    uint8_t pendingInterrupts() const { return if_ & ie_ & 0x1F; }
    void clearInterrupt(int bit) { if_ &= uint8_t(~(1 << bit)); }
    uint8_t ie() const { return ie_; }
    bool trySpeedSwitch();
    void hblankStarted();  // HDMA

private:
    friend class Cpu;
    Cartridge cart_;
    uint32_t romId_ = 0;
    void serialize(StateIO& s);
    Cpu cpu_;
    Ppu ppu_;
    Apu apu_;
    bool loaded_ = false, cgbMode_ = false, forceDmg_ = false, doubleSpeed_ = false;
    std::array<uint8_t, 0x8000> wram_{};
    std::array<uint8_t, 0x7F> hram_{};
    uint8_t wramBank_ = 1, key1_ = 0;
    uint8_t if_ = 0, ie_ = 0, joyp_ = 0x30, sb_ = 0, sc_ = 0;
    uint32_t buttons_ = 0, lastButtons_ = 0;
    uint64_t mcycles_ = 0;
    uint16_t divCounter_ = 0;
    uint8_t tima_ = 0, tma_ = 0, tac_ = 0;
    int timaReloadDelay_ = 0;
    bool lastTimerBit_ = false;
    int serialCycles_ = 0;
    GameBoy* link_ = nullptr;  // link cable partner (not saved in states)
    uint64_t time_ = 0;        // emulated time in 1/16777216 s units
    std::string serial_;
    std::vector<CheatOp> cheatOps_;
    void applyCheats();
    // OAM DMA
    bool dmaActive_ = false;
    uint16_t dmaSource_ = 0;
    int dmaIndex_ = 0, dmaDelay_ = 0;
    // CGB HDMA
    uint16_t hdmaSrc_ = 0, hdmaDst_ = 0;
    int hdmaRemaining_ = 0;  // blocks of 16 bytes left (HBlank mode)
    bool hdmaActive_ = false;
    uint8_t hdmaRegs_[4] = {};
    uint8_t rp_ = 0, undoc_[4] = {};

    uint8_t read(uint16_t addr) const;  // no timing
    void write(uint16_t addr, uint8_t v);
    uint8_t readIo(uint16_t addr) const;
    void writeIo(uint16_t addr, uint8_t v);
    void setDiv(uint16_t v);
    bool timerBit() const;
    void hdmaCopyBlock();
    uint8_t joypadValue() const;
};

}  // namespace emu::gb
