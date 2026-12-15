// Game Boy Advance core.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../common/cheats.h"
#include "../gb/gb.h"  // the GBA reuses the Game Boy's four PSG sound channels
#include "emu/core.h"

namespace emu::gba {

class Gba;

// ---------------------------------------------------------------- ARM7TDMI CPU
class Arm7 {
public:
    void serialize(StateIO& s);
    void serializeV3(StateIO& s);  // fields added in state version 3
    explicit Arm7(Gba& bus) : bus_(bus) {}
    void reset(bool skipBios);
    // Executes one instruction (or handles an IRQ). Returns cycles used.
    int step();
    void requestIrqCheck() {}

    uint32_t r[16] = {};
    uint32_t cpsr = 0;
    bool halted = false;

    bool thumb() const { return cpsr & 0x20; }
    uint32_t spsr() const;
    void setSpsr(uint32_t v);
    uint32_t pcForBios() const { return r[15]; }
    int internalCycles() const { return cycles_; }  // so far in the executing instruction

    // Prefetch: the two instructions after the one executing are already fetched.
    // If the executing instruction writes over them, the old opcodes still run
    // (the "Classic NES Series" games rely on this). The bus calls this before a write.
    void codeWrite(uint32_t addr, uint32_t size) {
        if (guardArmed_ && addr < guardHi_ && addr + size > guardLo_) captureStale();
    }

private:
    Gba& bus_;
    bool guardArmed_ = false;
    uint32_t guardLo_ = 0, guardHi_ = 0;
    uint32_t staleOps_[2] = {};
    uint32_t staleBase_ = 0;
    int staleCount_ = 0;
    void captureStale();
    // Banked registers. Index: 0 usr/sys, 1 fiq, 2 irq, 3 svc, 4 abt, 5 und.
    uint32_t bankR13_[6] = {}, bankR14_[6] = {}, bankSpsr_[6] = {};
    uint32_t fiqR8_[5] = {}, usrR8_[5] = {};
    bool branched_ = false;
    int cycles_ = 0;
    uint32_t pipelineOp_ = 0;  // last fetched opcode, used for open-bus reads

    static int bankIndex(uint32_t mode);
    void switchMode(uint32_t newMode);
    void setCpsr(uint32_t v);
    bool condition(uint32_t cond) const;
    void exception(uint32_t vector, uint32_t mode, uint32_t returnAddr);

    void setFlagsNZ(uint32_t result);
    uint32_t add(uint32_t a, uint32_t b, uint32_t carry, bool setFlags);
    uint32_t sub(uint32_t a, uint32_t b, uint32_t carry, bool setFlags);  // a - b - !carry
    uint32_t shift(int type, uint32_t value, uint32_t amount, bool& carry, bool immediate);
    void writeReg(int rd, uint32_t v);

    void executeArm(uint32_t op);
    void armDataProcessing(uint32_t op);
    void armPsrTransfer(uint32_t op);
    void armMultiply(uint32_t op);
    void armMultiplyLong(uint32_t op);
    void armSwap(uint32_t op);
    void armHalfwordTransfer(uint32_t op);
    void armSingleTransfer(uint32_t op);
    void armBlockTransfer(uint32_t op);
    void executeThumb(uint16_t op);
    void swi(uint32_t comment, uint32_t returnAddr);
    int multiplyCycles(uint32_t rs, bool signedOp) const;

    friend class Gba;
};

// ---------------------------------------------------------------- Save memory
class Backup {
public:
    void serialize(StateIO& s);
    enum class Type { None, Sram, Flash64, Flash128, Eeprom };
    void detect(const std::vector<uint8_t>& rom);
    Type type() const { return type_; }
    uint8_t read8(uint32_t addr);
    void write8(uint32_t addr, uint8_t v);
    uint16_t eepromRead();
    void eepromWrite(uint16_t bit);
    void setEepromSizeHint(int bits);  // from the DMA length the game uses
    std::vector<uint8_t>& data() { return data_; }
    const std::vector<uint8_t>& data() const { return data_; }

private:
    Type type_ = Type::None;
    std::vector<uint8_t> data_;
    // Flash state machine
    int flashState_ = 0;
    bool flashIdMode_ = false, flashErase_ = false, flashWrite_ = false, flashBankSelect_ = false;
    int flashBank_ = 0;
    // EEPROM serial state
    int eepromAddrBits_ = 0;  // 6 (512 B) or 14 (8 KiB), 0 = unknown
    std::vector<int> eepromIn_;
    uint64_t eepromReadBuf_ = 0;
    int eepromReadPos_ = 0;  // 0 = idle, otherwise bits left (68 incl. 4 dummy)
};

// ---------------------------------------------------------------- Cartridge clock
// Seiko S-3511 real-time clock wired to the cartridge's GPIO port at
// 0x080000C4-0x080000C9 (Pokemon Ruby/Sapphire/Emerald and a few others).
class Rtc {
public:
    void serialize(StateIO& s);
    void detect(const std::vector<uint8_t>& rom);
    bool present() const { return present_; }
    // GPIO registers, offsets 0xC4 (data), 0xC6 (direction), 0xC8 (control).
    bool handles(uint32_t romOffset) const { return present_ && romOffset >= 0xC4 && romOffset < 0xCA; }
    bool readable() const { return readable_; }
    uint16_t read(uint32_t romOffset) const;
    void write(uint32_t romOffset, uint16_t v);
    // Use `base + *cycles / 16777216` seconds (local time) instead of the system clock.
    void setFixedClock(int64_t base, const uint64_t* cycles) { fixedBase_ = base; fixedCycles_ = cycles; }

private:
    int64_t fixedBase_ = 0;
    const uint64_t* fixedCycles_ = nullptr;
    bool present_ = false, readable_ = false;
    uint8_t pins_ = 0, direction_ = 0;
    int transferStep_ = 0;
    uint32_t bits_ = 0;
    int bitsRead_ = 0, bytesRemaining_ = 0;
    bool commandActive_ = false;
    uint8_t command_ = 0;
    uint8_t control_ = 0x40;  // 24-hour mode
    uint8_t time_[7] = {};   // year, month, day, weekday, hour, minute, second (BCD)

    void writePins(uint8_t v);
    void processByte();
    int outputBit() const;
    void latchTime();
};

// ---------------------------------------------------------------- PPU
class Ppu {
public:
    void serialize(StateIO& s);
    void serializeV3(StateIO& s);
    explicit Ppu(Gba& gba) : gba_(gba) {}
    void reset();
    void renderLine(int line);
    void latchAffine();  // at VBlank
    void stepAffine();   // after each line
    void affineRefWritten(int bg);
    const uint32_t* framebuffer() const { return front_.data(); }
    void swap() { std::swap(front_, back_); }

private:
    Gba& gba_;
    std::array<uint32_t, 240 * 160> back_{}, front_{};
    int32_t refX_[2] = {}, refY_[2] = {};  // internal affine reference points for BG2/BG3
    // Affine reference points at the top of the current vertical mosaic block (derived
    // each line from refX_/refY_, so not saved in states).
    int32_t mosRefX_[2] = {}, mosRefY_[2] = {};

    struct Layer {
        uint16_t color[240];
        bool opaque[240];
    };
    struct ObjPixel {
        uint16_t color;
        uint8_t priority;
        bool opaque, semiTransparent, window;
    };
    void renderTextBg(int bg, int line, Layer& out);
    void renderAffineBg(int bg, Layer& out, int32_t fx, int32_t fy);
    void renderBitmap(int mode, Layer& out, int32_t fx, int32_t fy);
    static void mosaicH(Layer& l, int size);
    void renderObjects(int line, ObjPixel* out);
    uint16_t io16(uint32_t off) const;
};

// ---------------------------------------------------------------- APU
class Apu {
public:
    void serializeQuirks(StateIO& s);
    void serialize(StateIO& s);
    explicit Apu(Gba& gba) : gba_(gba) {}
    void reset();
    void tick(int cycles);
    uint8_t read8(uint32_t off) const;  // off = IO offset 0x60..0xAF
    void write8(uint32_t off, uint8_t v);
    void fifoWrite(int fifo, uint32_t word);
    void timerOverflow(int timer, int count);
    size_t drain(int16_t* out, size_t maxFrames);

private:
    Gba& gba_;
    gb::Apu psg_;
    int8_t fifo_[2][32] = {};
    int fifoRead_[2] = {}, fifoCount_[2] = {};
    int8_t fifoSample_[2] = {};
    int seqCycles_ = 0;
    int psgCycles_ = 0;
    double sampleAcc_ = 0;
    double capL_ = 0, capR_ = 0;
    // Output averaged over each 48 kHz sample period.
    int64_t accL_ = 0, accR_ = 0;
    int accCycles_ = 0;
    void mixNow(int& left, int& right) const;
    std::vector<int16_t> buffer_;
    static uint32_t psgAddr(uint32_t off);
};

// ---------------------------------------------------------------- System
class Gba final : public Core {
public:
    Gba();
    System system() const override { return System::GBA; }
    bool loadRom(const std::vector<uint8_t>& rom) override;
    bool loadBios(const std::vector<uint8_t>& bios) override;
    void reset() override;
    void runFrame() override;
    int width() const override { return 240; }
    int height() const override { return 160; }
    const uint32_t* framebuffer() const override { return ppu_.framebuffer(); }
    void setButtons(uint32_t buttons) override { buttons_ = buttons; }
    size_t drainAudio(int16_t* out, size_t maxFrames) override { return apu_.drain(out, maxFrames); }
    int audioSampleRate() const override { return 48000; }
    std::vector<uint8_t> saveRam() const override;
    void loadSaveRam(const std::vector<uint8_t>& data) override;
    double framesPerSecond() const override { return 16777216.0 / 280896.0; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const std::vector<uint8_t>& data) override;
    ~Gba() override;
    std::string serialOutput() const override { return debugOut_; }
    bool connectLink(Core* other, bool parent) override;
    uint64_t emulatedTime() const override { return time_; }
    void beginFrame() override;
    void runUntil(uint64_t time) override;
    void setFixedClock(int64_t localSeconds) override { rtc_.setFixedClock(localSeconds, &time_); }
    std::string setCheats(const std::vector<std::string>& cheats) override;

    // Bus (used by the CPU and DMA). `cycles` accumulates wait states.
    uint32_t read32(uint32_t addr, bool seq = false);
    uint16_t read16(uint32_t addr, bool seq = false);
    uint8_t read8(uint32_t addr);
    void write32(uint32_t addr, uint32_t v, bool seq = false);
    void write16(uint32_t addr, uint16_t v);
    void write8(uint32_t addr, uint8_t v);
    uint32_t fetch32(uint32_t addr);
    uint16_t fetch16(uint32_t addr);
    int busCycles = 0;
    // Pipeline refill after a branch: the CPU fetches the target and the next
    // opcode before it can execute again.
    void branchRefill(uint32_t target, int size);
    bool quietAccess_ = false;  // set for side-effect-free peeks

    void requestInterrupt(int bit);
    bool irqPending() const;      // IME set and an enabled interrupt is flagged
    bool interruptRaised() const;  // an enabled interrupt is flagged (wakes Halt)
    bool hasRealBios() const { return realBios_; }
    // Runs a BIOS call in C++ when no BIOS dump is loaded. Returns false when
    // the call has to wait (IntrWait): the CPU halts and re-runs the SWI.
    bool hleSwi(uint32_t number);
    bool intrWait(bool discardOld, uint16_t mask);  // true when the wait is over

    // For the PPU.
    const uint8_t* vram() const { return vram_.data(); }
    const uint8_t* palette() const { return pal_.data(); }
    const uint8_t* oam() const { return oam_.data(); }
    const uint8_t* io() const { return io_.data(); }
    void dmaSoundRequest(int fifo);

private:
    friend class Arm7;
    Arm7 cpu_;
    Ppu ppu_;
    Apu apu_;
    Backup backup_;
    uint32_t romId_ = 0;
    void serialize(StateIO& s);
    Rtc rtc_;
    bool loaded_ = false, realBios_ = false;
    std::vector<uint8_t> rom_;
    std::vector<std::vector<CheatOp>> cheats_;
    std::vector<std::pair<uint32_t, uint8_t>> romPatched_;  // ROM offset, original byte
    void applyCheats();
    uint32_t cheatRead(uint32_t addr, int width);
    void cheatWrite(uint32_t addr, int width, uint32_t v);
    std::array<uint8_t, 0x4000> bios_{};
    std::array<uint8_t, 0x40000> ewram_{};
    std::array<uint8_t, 0x8000> iwram_{};
    std::array<uint8_t, 0x400> io_{};
    std::array<uint8_t, 0x400> pal_{};
    std::array<uint8_t, 0x18000> vram_{};
    std::array<uint8_t, 0x400> oam_{};
    uint32_t buttons_ = 0;
    uint32_t biosLatch_ = 0;
    bool intrWaitActive_ = false;

    // mGBA-compatible debug output (homebrew/test ROMs): enable by writing C0DE to
    // 0x04FFF780, put text at 0x04FFF600, write flags | 0x100 to 0x04FFF700 to print.
    std::string debugOut_;
    std::array<char, 0x100> debugBuf_{};
    bool debugEnabled_ = false;
    void debugWrite8(uint32_t off, uint8_t v);
    void debugWrite16(uint32_t off, uint16_t v);

    // Serial port / link cable (not saved in states)
    Gba* link_ = nullptr;
    bool linkParent_ = true;
    int sioCycles_ = 0;        // time left in a transfer this side started
    bool sioStartSeen_ = false;
    uint64_t time_ = 0;        // total cycles since power-on
    void sioControlWritten();
    void sioFinish();
    void sioRaise(Gba& g);
    uint16_t sioControlRead() const;
    int sioMode() const;       // 0/1 normal 8/32-bit, 2 multiplayer, 3 UART, -1 not SIO

    // Video timing
    int lineCycles_ = 0;
    int vcount_ = 0;
    bool frameDone_ = false;

    // Timers
    struct Timer {
        uint16_t reload = 0, counter = 0, control = 0;
        int prescaleAcc = 0;
    };
    std::array<Timer, 4> timers_{};

    // DMA
    struct Dma {
        uint32_t src = 0, dst = 0, count = 0;  // internal (latched) registers
        bool active = false;
    };
    std::array<Dma, 4> dma_{};

    int waitN_[16] = {}, waitS_[16] = {};  // per address region (addr >> 24)
    bool prefetch_ = false;
    // Code-fetch timing. Fetches run two opcodes ahead of execution (the
    // pipeline); a fetch is sequential only if it follows the previous fetch
    // with no data access in between. With WAITCNT prefetch on, the cartridge
    // prefetch buffer (8 halfwords) fills while the CPU is not using the ROM bus.
    static constexpr uint32_t kNoAddr = 0xFFFFFFFFu;
    int codeCost(uint32_t a, int size, bool forceN = false);
    void noteData(int region) {
        if (quietAccess_) return;
        dataSinceFetch_ = true;
        if (region >= 8 && region <= 0xD) {  // ROM data access stops the prefetcher
            romDataThisStep_ = true;
            pfAddr_ = kNoAddr; pfCount_ = 0; pfFill_ = 0;
        }
    }
    uint32_t lastFetch_ = kNoAddr;
    bool dataSinceFetch_ = true;
    uint32_t pfAddr_ = kNoAddr;
    int pfCount_ = 0, pfFill_ = 0;
    int busyCycles_ = 0;
    bool romDataThisStep_ = false;

    void tick(int cycles);
    void step();  // one CPU instruction (or a short halted wait) plus its cycles
    void tickTimers(int cycles);
    // Timers are brought up to date mid-instruction when the CPU touches their
    // registers, so a read sees the count at that exact cycle.
    int timerSynced_ = 0;
    void syncTimers();
    // A newly raised interrupt reaches the CPU a few cycles later.
    uint64_t irqReadyTime_ = 0;
    bool inStep_ = false;
    void timerOverflow(int n, int times);
    void updateWaitStates();
    void dmaTrigger(int timing);  // 1 = VBlank, 2 = HBlank, 3 = special
    void runDma(int n);
    uint32_t dmaUnitCost(int n, bool word) const;
    uint8_t readIo8(uint32_t off) const;
    void writeIo8(uint32_t off, uint8_t v);
    void writeIo16(uint32_t off, uint16_t v);
    uint16_t readIo16(uint32_t off) const;
    uint32_t openBus() const;
    uint32_t romRead(uint32_t addr, int size) const;
};

}  // namespace emu::gba
