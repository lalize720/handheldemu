// GBA system: memory map, I/O registers, interrupts, timers, DMA and video timing.
#include "gba.h"
#include <algorithm>
#include <cstring>

namespace emu::gba {

namespace {
constexpr int kCyclesPerLine = 1232;
constexpr int kHblankStart = 960;
constexpr int kLines = 228;

// Minimal replacement BIOS: only the IRQ vector and dispatcher, which jump to
// the game's handler at [0x03FFFFFC]. BIOS calls (SWI) are emulated in C++.
constexpr uint32_t kHleBios[][2] = {
    {0x00, 0xEA00002E},  // reset: b 0xC0
    {0x18, 0xEA000042},  // irq:   b 0x128
    {0xC0, 0xEAFFFFFE},  // b . (never reached when the BIOS is skipped)
    {0x128, 0xE92D500F},  // stmfd sp!, {r0-r3, r12, lr}
    {0x12C, 0xE3A00301},  // mov r0, #0x04000000
    {0x130, 0xE28FE000},  // add lr, pc, #0
    {0x134, 0xE510F004},  // ldr pc, [r0, #-4]
    {0x138, 0xE8BD500F},  // ldmfd sp!, {r0-r3, r12, lr}
    {0x13C, 0xE25EF004},  // subs pc, lr, #4
    {0x144, 0xE55EC002},  // open-bus value games see after an IRQ returns
};

template <typename T>
T load(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
template <typename T>
void store(uint8_t* p, T v) {
    std::memcpy(p, &v, sizeof(T));
}
uint32_t vramOffset(uint32_t addr) {
    uint32_t off = addr & 0x1FFFF;
    return off >= 0x18000 ? off - 0x8000 : off;
}
}  // namespace

Gba::Gba() : cpu_(*this), ppu_(*this), apu_(*this) {}

bool Gba::loadRom(const std::vector<uint8_t>& rom) {
    error_.clear();
    if (rom.size() < 0xC0) {
        error_ = "ROM is too small to be a Game Boy Advance cartridge";
        return false;
    }
    if (rom.size() > 32 * 1024 * 1024) {
        error_ = "ROM is larger than 32 MB";
        return false;
    }
    rom_ = rom;
    romId_ = romFingerprint(rom);
    backup_.detect(rom_);
    rtc_.detect(rom_);
    loaded_ = true;
    reset();
    return true;
}

bool Gba::loadBios(const std::vector<uint8_t>& bios) {
    // The GBA BIOS is copyrighted: users must supply their own 16 KiB dump.
    if (bios.size() != bios_.size()) return false;
    std::copy(bios.begin(), bios.end(), bios_.begin());
    realBios_ = true;
    if (loaded_) reset();
    return true;
}

void Gba::reset() {
    if (!realBios_) {
        bios_.fill(0);
        for (auto& [addr, word] : kHleBios) store<uint32_t>(&bios_[addr], word);
    }
    ewram_.fill(0);
    iwram_.fill(0);
    io_.fill(0);
    pal_.fill(0);
    vram_.fill(0);
    oam_.fill(0);
    timers_ = {};
    dma_ = {};
    lineCycles_ = 0;
    vcount_ = 0;
    frameDone_ = false;
    intrWaitActive_ = false;
    biosLatch_ = 0xE129F000;
    store<uint16_t>(&io_[0x088], 0x200);  // SOUNDBIAS
    store<uint16_t>(&io_[0x020], 0x100);  // BG2PA / BG2PD / BG3PA / BG3PD = 1.0
    store<uint16_t>(&io_[0x026], 0x100);
    store<uint16_t>(&io_[0x030], 0x100);
    store<uint16_t>(&io_[0x036], 0x100);
    updateWaitStates();
    cpu_.reset(!realBios_);
    ppu_.reset();
    apu_.reset();
}

// ------------------------------------------------------------------ interrupts

// A timer starts counting a couple of cycles after it is enabled, and an
// interrupt reaches the CPU a few cycles after its IF bit is set.
constexpr int kTimerStartDelay = 2;
constexpr int kIrqDelay = 4;

void Gba::requestInterrupt(int bit) {
    uint16_t flags = load<uint16_t>(&io_[0x202]);
    if (!(flags & (1u << bit))) {
        uint64_t now = time_ + (inStep_ ? uint64_t(cpu_.internalCycles() + busCycles) : 0);
        irqReadyTime_ = now + uint64_t(kIrqDelay);
    }
    store<uint16_t>(&io_[0x202], uint16_t(flags | (1u << bit)));
}

bool Gba::interruptRaised() const {
    return (load<uint16_t>(&io_[0x200]) & load<uint16_t>(&io_[0x202]) & 0x3FFF) != 0;
}

bool Gba::irqPending() const { return (io_[0x208] & 1) && interruptRaised() && time_ >= irqReadyTime_; }

// ------------------------------------------------------------------ wait states

void Gba::updateWaitStates() {
    static const int nTable[4] = {4, 3, 2, 8};
    uint16_t w = load<uint16_t>(&io_[0x204]);
    for (int i = 0; i < 16; ++i) waitN_[i] = waitS_[i] = 1;
    waitN_[2] = waitS_[2] = 3;  // EWRAM: 2 wait states
    int ws0n = nTable[(w >> 2) & 3] + 1, ws0s = ((w >> 4) & 1) ? 2 : 3;
    int ws1n = nTable[(w >> 5) & 3] + 1, ws1s = ((w >> 7) & 1) ? 2 : 5;
    int ws2n = nTable[(w >> 8) & 3] + 1, ws2s = ((w >> 10) & 1) ? 2 : 9;
    waitN_[8] = waitN_[9] = ws0n; waitS_[8] = waitS_[9] = ws0s;
    waitN_[0xA] = waitN_[0xB] = ws1n; waitS_[0xA] = waitS_[0xB] = ws1s;
    waitN_[0xC] = waitN_[0xD] = ws2n; waitS_[0xC] = waitS_[0xD] = ws2s;
    waitN_[0xE] = waitS_[0xE] = waitN_[0xF] = waitS_[0xF] = nTable[w & 3] + 1;
    prefetch_ = w & (1 << 14);
}

// ------------------------------------------------------------------ memory

uint32_t Gba::openBus() const {
    // Approximation: the bus holds the most recently fetched opcode.
    return cpu_.pipelineOp_;
}

uint32_t Gba::romRead(uint32_t addr, int size) const {
    uint32_t off = addr & 0x01FFFFFF;
    if (rtc_.handles(off) && rtc_.readable()) {
        uint32_t v = rtc_.read(off);
        if (size == 4) v |= uint32_t(rtc_.read(off + 2)) << 16;
        if (size == 1) v >>= (off & 1) * 8;
        return v & (size == 1 ? 0xFF : size == 2 ? 0xFFFF : 0xFFFFFFFF);
    }
    if (off + size <= rom_.size()) {
        if (size == 4) return load<uint32_t>(&rom_[off]);
        if (size == 2) return load<uint16_t>(&rom_[off]);
        return rom_[off];
    }
    // Past the end of the ROM the bus returns the address lines.
    uint32_t lo = (off >> 1) & 0xFFFF;
    uint32_t v = lo | ((lo + 1) & 0xFFFF) << 16;
    if (size == 1) return (v >> ((off & 1) * 8)) & 0xFF;
    return size == 2 ? (v & 0xFFFF) : v;
}

static bool isEepromAddr(uint32_t addr, size_t romSize) {
    if ((addr >> 24) != 0xD) return false;
    return romSize <= 16 * 1024 * 1024 || (addr & 0x00FFFFFF) >= 0x00FFFF00;
}

uint32_t Gba::read32(uint32_t addr, bool seq) {
    int region = (addr >> 24) & 0xF;
    switch (region) {
        case 0x2: case 0x5: case 0x6: busCycles += waitN_[region] * 2; break;
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD:
            busCycles += (seq ? waitS_[region] : waitN_[region]) + waitS_[region];
            break;
        default: busCycles += waitN_[region];
    }
    noteData(region);
    switch (addr >> 24) {
        case 0x0:
            if (addr >= 0x4000) return openBus();
            if (cpu_.r[15] < 0x4000 + 8) return load<uint32_t>(&bios_[addr & 0x3FFC]);
            return biosLatch_;  // the BIOS is read-protected outside BIOS code
        case 0x2: return load<uint32_t>(&ewram_[addr & 0x3FFFC]);
        case 0x3: return load<uint32_t>(&iwram_[addr & 0x7FFC]);
        case 0x4:
            if ((addr & 0xFFFFFF) >= 0x400) return openBus();
            return readIo16(addr & 0x3FC) | uint32_t(readIo16((addr & 0x3FC) + 2)) << 16;
        case 0x5: return load<uint32_t>(&pal_[addr & 0x3FC]);
        case 0x6: return load<uint32_t>(&vram_[vramOffset(addr & ~3u)]);
        case 0x7: return load<uint32_t>(&oam_[addr & 0x3FC]);
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD:
            if (backup_.type() == Backup::Type::Eeprom && isEepromAddr(addr, rom_.size())) return backup_.eepromRead();
            return romRead(addr & ~3u, 4);
        case 0xE: case 0xF: return backup_.read8(addr) * 0x01010101u;
        default: return openBus();
    }
}

uint16_t Gba::read16(uint32_t addr, bool seq) {
    int region = (addr >> 24) & 0xF;
    busCycles += (seq && region >= 8) ? waitS_[region] : waitN_[region];
    noteData(region);
    switch (addr >> 24) {
        case 0x0:
            if (addr >= 0x4000) return uint16_t(openBus() >> ((addr & 2) * 8));
            if (cpu_.r[15] < 0x4000 + 8) return load<uint16_t>(&bios_[addr & 0x3FFE]);
            return uint16_t(biosLatch_ >> ((addr & 2) * 8));
        case 0x2: return load<uint16_t>(&ewram_[addr & 0x3FFFE]);
        case 0x3: return load<uint16_t>(&iwram_[addr & 0x7FFE]);
        case 0x4:
            if ((addr & 0xFFFFFF) == 0xFFF780 && debugEnabled_) return 0x1DEA;
            if ((addr & 0xFFFFFF) >= 0x400) return uint16_t(openBus());
            return readIo16(addr & 0x3FE);
        case 0x5: return load<uint16_t>(&pal_[addr & 0x3FE]);
        case 0x6: return load<uint16_t>(&vram_[vramOffset(addr & ~1u)]);
        case 0x7: return load<uint16_t>(&oam_[addr & 0x3FE]);
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD:
            if (backup_.type() == Backup::Type::Eeprom && isEepromAddr(addr, rom_.size())) return backup_.eepromRead();
            return uint16_t(romRead(addr & ~1u, 2));
        case 0xE: case 0xF: return uint16_t(backup_.read8(addr) * 0x0101u);
        default: return uint16_t(openBus() >> ((addr & 2) * 8));
    }
}

uint8_t Gba::read8(uint32_t addr) {
    int region = (addr >> 24) & 0xF;
    busCycles += waitN_[region];
    noteData(region);
    switch (addr >> 24) {
        case 0x0:
            if (addr >= 0x4000) return uint8_t(openBus() >> ((addr & 3) * 8));
            if (cpu_.r[15] < 0x4000 + 8) return bios_[addr & 0x3FFF];
            return uint8_t(biosLatch_ >> ((addr & 3) * 8));
        case 0x2: return ewram_[addr & 0x3FFFF];
        case 0x3: return iwram_[addr & 0x7FFF];
        case 0x4:
            if ((addr & 0xFFFFFF) >= 0x400) return uint8_t(openBus());
            return readIo8(addr & 0x3FF);
        case 0x5: return pal_[addr & 0x3FF];
        case 0x6: return vram_[vramOffset(addr)];
        case 0x7: return oam_[addr & 0x3FF];
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD:
            if (backup_.type() == Backup::Type::Eeprom && isEepromAddr(addr, rom_.size())) return uint8_t(backup_.eepromRead());
            return uint8_t(romRead(addr, 1));
        case 0xE: case 0xF: return backup_.read8(addr);
        default: return uint8_t(openBus() >> ((addr & 3) * 8));
    }
}

int Gba::codeCost(uint32_t a, int size, bool forceN) {
    const bool seq = !forceN && !dataSinceFetch_ && a == lastFetch_ + uint32_t(size);
    lastFetch_ = a;
    dataSinceFetch_ = false;
    const int region = (a >> 24) & 0xF;
    int cost;
    if (a < 0x4000) {
        cost = 1;
    } else if (region >= 8 && region <= 0xD) {
        const int n = waitN_[region], s = waitS_[region];
        if (!prefetch_) {
            cost = size == 4 ? (seq ? s : n) + s : (seq ? s : n);
        } else if (!forceN && a == pfAddr_) {
            // Served from the prefetch buffer, waiting for halfwords in flight.
            // Accesses to other memory don't interrupt the prefetcher.
            const int need = size / 2;
            if (pfCount_ >= need) {
                cost = 1;
                pfCount_ -= need;
            } else {
                cost = std::max(1, (need - pfCount_) * s - pfFill_);
                pfCount_ = 0;
                pfFill_ = 0;
            }
            pfAddr_ = a + size;
        } else {
            cost = size == 4 ? n + s : n;
            pfAddr_ = a + size;
            pfCount_ = 0;
            pfFill_ = 0;
        }
    } else if (size == 4 && (region == 0x2 || region == 0x5 || region == 0x6)) {
        cost = waitN_[region] * 2;  // 16-bit bus
    } else {
        cost = waitN_[region];
    }
    busyCycles_ += cost;
    return cost;
}

void Gba::branchRefill(uint32_t target, int size) {
    busCycles += codeCost(target, size, true);
    busCycles += codeCost(target + size, size);
}

// The opcode at addr was fetched earlier (pipeline); the bus is now busy
// fetching two opcodes ahead, and that is what this instruction pays for.
uint32_t Gba::fetch32(uint32_t addr) {
    uint32_t v;
    int saved = busCycles;
    if (addr < 0x4000) {
        biosLatch_ = load<uint32_t>(&bios_[(addr + 8) & 0x3FFC]);  // prefetched opcode
        v = load<uint32_t>(&bios_[addr & 0x3FFC]);
    } else {
        quietAccess_ = true;
        v = read32(addr);
        quietAccess_ = false;
    }
    busCycles = saved + codeCost(addr + 8, 4);
    return v;
}
uint16_t Gba::fetch16(uint32_t addr) {
    uint16_t v;
    int saved = busCycles;
    if (addr < 0x4000) {
        biosLatch_ = load<uint32_t>(&bios_[(addr + 4) & 0x3FFC]);
        v = load<uint16_t>(&bios_[addr & 0x3FFE]);
    } else {
        quietAccess_ = true;
        v = read16(addr);
        quietAccess_ = false;
    }
    busCycles = saved + codeCost(addr + 4, 2);
    return v;
}

void Gba::write32(uint32_t addr, uint32_t v, bool seq) {
    cpu_.codeWrite(addr & ~3u, 4);
    int region = (addr >> 24) & 0xF;
    switch (region) {
        case 0x2: case 0x5: case 0x6: busCycles += waitN_[region] * 2; break;
        case 0x8: case 0x9: case 0xA: case 0xB: case 0xC: case 0xD:
            busCycles += (seq ? waitS_[region] : waitN_[region]) + waitS_[region];
            break;
        default: busCycles += waitN_[region];
    }
    noteData(region);
    switch (addr >> 24) {
        case 0x2: store<uint32_t>(&ewram_[addr & 0x3FFFC], v); return;
        case 0x3: store<uint32_t>(&iwram_[addr & 0x7FFC], v); return;
        case 0x4: {
            uint32_t off = addr & 0xFFFFFC;
            if (off >= 0x400) { debugWrite16(off, uint16_t(v)); debugWrite16(off + 2, uint16_t(v >> 16)); return; }
            if (off == 0xA0 || off == 0xA4) { apu_.fifoWrite((off - 0xA0) / 4, v); return; }
            writeIo16(off, uint16_t(v));
            writeIo16(off + 2, uint16_t(v >> 16));
            return;
        }
        case 0x5: store<uint32_t>(&pal_[addr & 0x3FC], v); return;
        case 0x6: store<uint32_t>(&vram_[vramOffset(addr & ~3u)], v); return;
        case 0x7: store<uint32_t>(&oam_[addr & 0x3FC], v); return;
        case 0x8:
            if (rtc_.handles(addr & 0x01FFFFFC)) {
                rtc_.write(addr & 0x01FFFFFC, uint16_t(v));
                rtc_.write((addr & 0x01FFFFFC) + 2, uint16_t(v >> 16));
            }
            return;
        case 0xD:
            if (backup_.type() == Backup::Type::Eeprom && isEepromAddr(addr, rom_.size())) backup_.eepromWrite(uint16_t(v));
            return;
        case 0xE: case 0xF: backup_.write8(addr, uint8_t(v >> ((addr & 3) * 8))); return;
        default: return;
    }
}

void Gba::write16(uint32_t addr, uint16_t v) {
    cpu_.codeWrite(addr & ~1u, 2);
    int region = (addr >> 24) & 0xF;
    busCycles += waitN_[region];
    noteData(region);
    switch (addr >> 24) {
        case 0x2: store<uint16_t>(&ewram_[addr & 0x3FFFE], v); return;
        case 0x3: store<uint16_t>(&iwram_[addr & 0x7FFE], v); return;
        case 0x4: {
            uint32_t off = addr & 0xFFFFFE;
            if (off >= 0x400) { debugWrite16(off, v); return; }
            if (off >= 0xA0 && off < 0xA8) {
                store<uint16_t>(&io_[off], v);
                if (off & 2) apu_.fifoWrite((off - 0xA0) / 4, load<uint32_t>(&io_[off & ~3u]));
                return;
            }
            writeIo16(off, v);
            return;
        }
        case 0x5: store<uint16_t>(&pal_[addr & 0x3FE], v); return;
        case 0x6: store<uint16_t>(&vram_[vramOffset(addr & ~1u)], v); return;
        case 0x7: store<uint16_t>(&oam_[addr & 0x3FE], v); return;
        case 0x8:
            if (rtc_.handles(addr & 0x01FFFFFE)) rtc_.write(addr & 0x01FFFFFE, v);
            return;
        case 0xD:
            if (backup_.type() == Backup::Type::Eeprom && isEepromAddr(addr, rom_.size())) backup_.eepromWrite(v);
            return;
        case 0xE: case 0xF: backup_.write8(addr, uint8_t(v >> ((addr & 1) * 8))); return;
        default: return;
    }
}

void Gba::write8(uint32_t addr, uint8_t v) {
    cpu_.codeWrite(addr, 1);
    int region = (addr >> 24) & 0xF;
    busCycles += waitN_[region];
    noteData(region);
    switch (addr >> 24) {
        case 0x2: ewram_[addr & 0x3FFFF] = v; return;
        case 0x3: iwram_[addr & 0x7FFF] = v; return;
        case 0x4: {
            uint32_t off = addr & 0xFFFFFF;
            if (off >= 0x400) { debugWrite8(off, v); return; }
            writeIo8(off, v);
            return;
        }
        case 0x5: store<uint16_t>(&pal_[addr & 0x3FE], uint16_t(v * 0x0101)); return;  // byte -> both halves
        case 0x6: {
            // Byte writes to BG VRAM fill the halfword; writes to OBJ VRAM are ignored.
            uint32_t off = vramOffset(addr);
            bool bitmapMode = (io_[0] & 7) >= 3;
            if (off < (bitmapMode ? 0x14000u : 0x10000u)) store<uint16_t>(&vram_[off & ~1u], uint16_t(v * 0x0101));
            return;
        }
        case 0x7: return;  // byte writes to OAM are ignored
        case 0x8:
            if (rtc_.handles(addr & 0x01FFFFFF) && !(addr & 1)) rtc_.write(addr & 0x01FFFFFF, v);
            return;
        case 0xE: case 0xF: backup_.write8(addr, v); return;
        default: return;
    }
}

// ------------------------------------------------------------------ I/O registers

uint16_t Gba::readIo16(uint32_t off) const { return uint16_t(readIo8(off) | readIo8(off + 1) << 8); }

uint8_t Gba::readIo8(uint32_t off) const {
    if (off >= 0x60 && off < 0xA0) return apu_.read8(off);
    switch (off) {
        case 0x128: return uint8_t(sioControlRead());
        case 0x129: return uint8_t(sioControlRead() >> 8);
        case 0x004: {
            uint8_t v = io_[4] & 0xF8;
            if (vcount_ >= 160 && vcount_ < 227) v |= 1;
            if (lineCycles_ >= kHblankStart) v |= 2;
            if (vcount_ == io_[5]) v |= 4;
            return v;
        }
        case 0x006: return uint8_t(vcount_);
        case 0x007: return 0;
        case 0x100: case 0x104: case 0x108: case 0x10C:
            const_cast<Gba*>(this)->syncTimers();
            return uint8_t(timers_[(off - 0x100) / 4].counter);
        case 0x101: case 0x105: case 0x109: case 0x10D: return uint8_t(timers_[(off - 0x100) / 4].counter >> 8);
        case 0x130: return uint8_t(~buttons_);
        case 0x131: return uint8_t((~buttons_ >> 8) & 0x03);
        default: break;
    }
    // Write-only registers read back as zero (BG offsets, affine, windows, blending, DMA addresses).
    if ((off >= 0x10 && off < 0x48) || (off >= 0x4C && off < 0x50) || off == 0x54 || off == 0x55 ||
        (off >= 0xB0 && off < 0xE0 && (off - 0xB0) % 12 < 10))
        return 0;
    if (off >= 0x400) return 0;
    return io_[off];
}

void Gba::writeIo16(uint32_t off, uint16_t v) {
    if (off == 0x128) {  // SIOCNT: apply mode and start bit together
        io_[0x128] = uint8_t(v);
        io_[0x129] = uint8_t(v >> 8);
        sioControlWritten();
        return;
    }
    writeIo8(off, uint8_t(v));
    writeIo8(off + 1, uint8_t(v >> 8));
}

void Gba::writeIo8(uint32_t off, uint8_t v) {
    if (off >= 0x60 && off < 0xA0) { apu_.write8(off, v); io_[off] = v; return; }
    if (off >= 0xA0 && off < 0xA8) { io_[off] = v; return; }
    switch (off) {
        case 0x004: io_[4] = (io_[4] & 7) | (v & 0xF8); return;
        case 0x006: case 0x007: return;  // VCOUNT is read-only
        case 0x202: case 0x203: io_[off] &= uint8_t(~v); return;  // IF: write 1 to acknowledge
        case 0x204: case 0x205: io_[off] = v; updateWaitStates(); return;
        case 0x130: case 0x131: return;
        case 0x128: case 0x129:
            io_[off] = v;
            sioControlWritten();
            return;
        case 0x301:
            io_[off] = v;
            cpu_.halted = true;  // Halt or Stop (Stop treated as Halt)
            return;
        default: break;
    }
    if (off >= 0x28 && off < 0x40) {
        io_[off] = v;
        ppu_.affineRefWritten(off < 0x38 ? 0 : 1);
        return;
    }
    if (off >= 0x100 && off < 0x110) {
        syncTimers();
        int n = (off - 0x100) / 4;
        Timer& t = timers_[n];
        switch (off & 3) {
            case 0: t.reload = uint16_t((t.reload & 0xFF00) | v); break;
            case 1: t.reload = uint16_t((t.reload & 0x00FF) | v << 8); break;
            case 2: {
                bool wasOn = t.control & 0x80;
                t.control = v;
                if (!wasOn && (v & 0x80)) { t.counter = t.reload; t.prescaleAcc = -kTimerStartDelay; }
                break;
            }
            default: break;
        }
        io_[off] = v;
        return;
    }
    if (off >= 0xB0 && off < 0xE0) {
        io_[off] = v;
        int n = (off - 0xB0) / 12;
        if ((off - 0xB0) % 12 == 11) {  // high byte of DMAxCNT_H
            uint32_t base = 0xB0 + n * 12;
            Dma& d = dma_[n];
            bool enable = v & 0x80;
            if (enable && !d.active) {
                d.src = load<uint32_t>(&io_[base]) & (n == 0 ? 0x07FFFFFFu : 0x0FFFFFFFu);
                d.dst = load<uint32_t>(&io_[base + 4]) & (n == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu);
                d.count = load<uint16_t>(&io_[base + 8]);
                d.active = true;
                if (((v >> 4) & 3) == 0) runDma(n);
            } else if (!enable) {
                d.active = false;
            }
        }
        return;
    }
    io_[off] = v;
}

// ------------------------------------------------------------------ DMA

void Gba::dmaTrigger(int timing) {
    for (int n = 0; n < 4; ++n) {
        uint16_t ctl = load<uint16_t>(&io_[0xBA + n * 12]);
        if (dma_[n].active && ((ctl >> 12) & 3) == timing) runDma(n);
    }
}

void Gba::dmaSoundRequest(int fifo) {
    for (int n = 1; n <= 2; ++n) {
        uint16_t ctl = load<uint16_t>(&io_[0xBA + n * 12]);
        if (dma_[n].active && ((ctl >> 12) & 3) == 3 && dma_[n].dst == 0x040000A0u + 4u * fifo) runDma(n);
    }
}

void Gba::runDma(int n) {
    Dma& d = dma_[n];
    uint32_t base = 0xB0 + n * 12;
    uint16_t ctl = load<uint16_t>(&io_[base + 10]);
    int timing = (ctl >> 12) & 3;
    bool soundFifo = timing == 3 && (n == 1 || n == 2);
    bool word = (ctl & (1 << 10)) || soundFifo;
    uint32_t count = soundFifo ? 4 : d.count;
    if (count == 0) count = n == 3 ? 0x10000 : 0x4000;
    int dstCtl = soundFifo ? 2 : (ctl >> 5) & 3;
    int srcCtl = (ctl >> 7) & 3;
    int step = word ? 4 : 2;
    if (n == 3 && isEepromAddr(d.dst, rom_.size()) && backup_.type() == Backup::Type::Eeprom)
        backup_.setEepromSizeHint(int(count));

    for (uint32_t i = 0; i < count; ++i) {
        if (word) write32(d.dst & ~3u, read32(d.src & ~3u, i != 0), i != 0);
        else write16(d.dst & ~1u, read16(d.src & ~1u, i != 0));
        if (srcCtl == 0) d.src += step;
        else if (srcCtl == 1) d.src -= step;
        if (dstCtl == 0 || dstCtl == 3) d.dst += step;
        else if (dstCtl == 1) d.dst -= step;
    }
    busCycles += 2;

    if (ctl & (1 << 14)) requestInterrupt(8 + n);
    if ((ctl & (1 << 9)) && timing != 0) {
        d.count = load<uint16_t>(&io_[base + 8]);
        if (dstCtl == 3) d.dst = load<uint32_t>(&io_[base + 4]) & (n == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu);
    } else {
        d.active = false;
        io_[base + 11] &= 0x7F;
    }
}

// ------------------------------------------------------------------ timers

void Gba::timerOverflow(int n, int times) {
    Timer& t = timers_[n];
    if (t.control & 0x40) requestInterrupt(3 + n);
    if (n < 2) apu_.timerOverflow(n, times);
    if (n < 3) {
        Timer& next = timers_[n + 1];
        if ((next.control & 0x80) && (next.control & 0x04)) {
            int overflows = 0;
            for (int i = 0; i < times; ++i) {
                if (++next.counter == 0) { next.counter = next.reload; ++overflows; }
            }
            if (overflows) timerOverflow(n + 1, overflows);
        }
    }
}

void Gba::syncTimers() {
    int now = cpu_.internalCycles() + busCycles;
    if (now > timerSynced_) {
        tickTimers(now - timerSynced_);
        timerSynced_ = now;
    }
}

void Gba::tickTimers(int cycles) {
    static const int prescale[4] = {1, 64, 256, 1024};
    for (int n = 0; n < 4; ++n) {
        Timer& t = timers_[n];
        if (!(t.control & 0x80) || (n > 0 && (t.control & 0x04))) continue;
        t.prescaleAcc += cycles;
        if (t.prescaleAcc < 0) continue;  // still in the start-up delay
        int p = prescale[t.control & 3];
        int ticks = t.prescaleAcc / p;
        t.prescaleAcc %= p;
        int overflows = 0;
        while (ticks > 0) {
            int room = 0x10000 - t.counter;
            if (ticks >= room) {
                ticks -= room;
                t.counter = t.reload;
                ++overflows;
            } else {
                t.counter = uint16_t(t.counter + ticks);
                ticks = 0;
            }
        }
        if (overflows) timerOverflow(n, overflows);
    }
}

// ------------------------------------------------------------------ video timing

void Gba::tick(int cycles) {
    time_ += uint64_t(cycles);
    if (sioCycles_ > 0 && (sioCycles_ -= cycles) <= 0) { sioCycles_ = 0; sioFinish(); }
    tickTimers(std::max(0, cycles - timerSynced_));
    timerSynced_ = 0;
    apu_.tick(cycles);
    while (cycles > 0) {
        int target = lineCycles_ < kHblankStart ? kHblankStart : kCyclesPerLine;
        int run = std::min(cycles, target - lineCycles_);
        lineCycles_ += run;
        cycles -= run;
        if (lineCycles_ == kHblankStart) {
            if (vcount_ < 160) {
                ppu_.renderLine(vcount_);
                dmaTrigger(2);
            }
            if (io_[4] & 0x10) requestInterrupt(1);
        } else if (lineCycles_ >= kCyclesPerLine) {
            lineCycles_ = 0;
            if (vcount_ < 160) ppu_.stepAffine();
            vcount_ = (vcount_ + 1) % kLines;
            if (vcount_ == 160) {
                if (io_[4] & 0x08) requestInterrupt(0);
                dmaTrigger(1);
                ppu_.latchAffine();
                ppu_.swap();
                frameDone_ = true;
            }
            if (vcount_ == io_[5] && (io_[4] & 0x20)) requestInterrupt(2);
        }
    }
}

void Gba::runFrame() {
    if (!loaded_) return;
    beginFrame();
    frameDone_ = false;
    int guard = 0;
    while (!frameDone_ && guard++ < 2000000) step();
}

void Gba::runUntil(uint64_t time) {
    if (!loaded_) return;
    while (time_ < time) step();
}

void Gba::step() {
    inStep_ = true;
    busyCycles_ = 0;
    romDataThisStep_ = false;
    int c = cpu_.step();
    inStep_ = false;
    if (cpu_.halted && c == 0) {
        // Skip ahead while halted, a few cycles at a time.
        int toEvent = (lineCycles_ < kHblankStart ? kHblankStart : kCyclesPerLine) - lineCycles_;
        c = std::max(1, std::min(toEvent, 64));
    }
    if (prefetch_ && pfAddr_ != kNoAddr && !romDataThisStep_ && c > busyCycles_ && pfCount_ < 8) {
        // The prefetcher uses the cycles the CPU spent off the ROM bus.
        const int s = waitS_[(pfAddr_ >> 24) & 0xF];
        pfFill_ += c - busyCycles_;
        int extra = std::min(8 - pfCount_, pfFill_ / s);
        pfCount_ += extra;
        pfFill_ -= extra * s;
        if (pfCount_ >= 8) pfFill_ = 0;
    }
    tick(c);
}

void Gba::beginFrame() {
    if (!cheats_.empty()) applyCheats();
    // Keypad interrupt.
    uint16_t keycnt = load<uint16_t>(&io_[0x132]);
    if (keycnt & (1 << 14)) {
        uint16_t sel = keycnt & 0x3FF, held = uint16_t(buttons_ & 0x3FF);
        bool hit = (keycnt & (1 << 15)) ? (held & sel) == sel : (held & sel) != 0;
        if (hit) requestInterrupt(12);
    }
}

std::string Gba::setCheats(const std::vector<std::string>& cheats) {
    for (auto it = romPatched_.rbegin(); it != romPatched_.rend(); ++it) rom_[it->first] = it->second;
    romPatched_.clear();
    cheats_.clear();
    std::string firstError;
    for (size_t i = 0; i < cheats.size(); ++i) {
        CheatProgram p;
        std::string err = parseGbaCheat(cheats[i], p);
        if (!err.empty()) {
            if (firstError.empty()) firstError = "Cheat " + std::to_string(i + 1) + ": " + err;
            continue;
        }
        if (!p.ops.empty()) cheats_.push_back(std::move(p.ops));
        for (const RomPatch& r : p.patches) {
            for (uint32_t k = 0; k < r.width; ++k) {
                uint32_t off = r.addr + k;
                if (off >= rom_.size()) break;
                romPatched_.emplace_back(off, rom_[off]);
                rom_[off] = uint8_t(r.value >> (8 * k));
            }
        }
    }
    return firstError;
}

// Cheats see memory directly, without wait states or side effects (except I/O registers).
uint32_t Gba::cheatRead(uint32_t addr, int width) {
    uint32_t v = 0;
    for (int k = 0; k < width; ++k) {
        uint32_t a = addr + uint32_t(k);
        uint8_t b = 0;
        switch (a >> 24) {
            case 0x2: b = ewram_[a & 0x3FFFF]; break;
            case 0x3: b = iwram_[a & 0x7FFF]; break;
            case 0x4: if ((a & 0xFFFFFF) < 0x400) b = uint8_t(readIo16(a & 0x3FE) >> (8 * (a & 1))); break;
            case 0x5: b = pal_[a & 0x3FF]; break;
            case 0x6: b = vram_[vramOffset(a)]; break;
            case 0x7: b = oam_[a & 0x3FF]; break;
            default: break;
        }
        v |= uint32_t(b) << (8 * k);
    }
    return v;
}

void Gba::cheatWrite(uint32_t addr, int width, uint32_t v) {
    if ((addr >> 24) == 0x4) {
        int saved = busCycles;
        quietAccess_ = true;
        if (width == 1) write8(addr, uint8_t(v));
        else if (width == 2) write16(addr & ~1u, uint16_t(v));
        else write32(addr & ~3u, v);
        quietAccess_ = false;
        busCycles = saved;
        return;
    }
    for (int k = 0; k < width; ++k) {
        uint32_t a = addr + uint32_t(k);
        uint8_t b = uint8_t(v >> (8 * k));
        switch (a >> 24) {
            case 0x2: ewram_[a & 0x3FFFF] = b; break;
            case 0x3: iwram_[a & 0x7FFF] = b; break;
            case 0x5: pal_[a & 0x3FF] = b; break;
            case 0x6: vram_[vramOffset(a)] = b; break;
            case 0x7: oam_[a & 0x3FF] = b; break;
            default: break;
        }
    }
}

void Gba::applyCheats() {
    struct Mem {
        Gba& g;
        uint32_t read(uint32_t a, int w) { return g.cheatRead(a, w); }
        void write(uint32_t a, int w, uint32_t v) { g.cheatWrite(a, w, v); }
    } mem{*this};
    for (const auto& ops : cheats_) runCheatOps(ops, mem, buttons_);
}

std::vector<uint8_t> Gba::saveRam() const { return backup_.data(); }

void Gba::loadSaveRam(const std::vector<uint8_t>& data) {
    auto& mem = backup_.data();
    std::copy_n(data.begin(), std::min(data.size(), mem.size()), mem.begin());
}

// ------------------------------------------------------------------ serial port / link cable
//
// Two Gba instances can be joined with connectLink(). Supported modes:
//  - Multiplayer (SIOCNT mode 2), used by Pokemon Ruby/Sapphire/Emerald/FireRed/LeafGreen
//    and most link games: the parent starts a transfer and every GBA receives everyone's
//    SIOMLT_SEND in SIOMULTI0-3 (player 1 first; missing players read FFFF).
//  - Normal 8/32-bit (modes 0/1): the side using the internal clock swaps SIODATA with the
//    side waiting on the external clock.
// UART and general-purpose modes are not emulated.

Gba::~Gba() {
    if (link_ && link_->link_ == this) link_->link_ = nullptr;
}

bool Gba::connectLink(Core* other, bool parent) {
    if (!other) { link_ = nullptr; return true; }
    auto* g = dynamic_cast<Gba*>(other);
    if (!g) return false;
    link_ = g;
    linkParent_ = parent;
    return true;
}

int Gba::sioMode() const {
    if (io_[0x135] & 0x80) return -1;  // RCNT: general purpose / JOY bus
    return (io_[0x129] >> 4) & 3;
}

uint16_t Gba::sioControlRead() const {
    uint16_t v = uint16_t(io_[0x128] | io_[0x129] << 8);
    int mode = sioMode();
    if (mode == 2) {
        v &= uint16_t(~0x007C);
        if (!link_ || !linkParent_) v |= 0x04;  // SI: 0 = parent, 1 = child
        if (link_) v |= 0x08;                   // SD: all GBAs ready
        if (link_ && !linkParent_) v |= 0x10;   // multiplayer ID (1 = child)
    } else if (mode == 0 || mode == 1) {
        v &= uint16_t(~0x0004);
        // SI reads the other side's SO (bit 3 of its SIOCNT); no cable reads high.
        if (!link_ || (link_->io_[0x128] & 0x08)) v |= 0x04;
    }
    return v;
}

void Gba::sioControlWritten() {
    bool start = io_[0x128] & 0x80;
    bool rising = start && !sioStartSeen_;
    sioStartSeen_ = start;
    if (!rising) return;
    int mode = sioMode();
    if (mode == 2) {
        if (link_ && !linkParent_) {
            io_[0x128] &= 0x7F;  // only the parent can start a multiplayer transfer
            sioStartSeen_ = false;
            return;
        }
        static const int baud[4] = {9600, 38400, 57600, 115200};
        // A start bit, 16 data bits and a stop bit per GBA, plus the gaps between them.
        sioCycles_ = 16777216 / baud[io_[0x128] & 3] * 40;
        if (link_) { link_->io_[0x128] |= 0x80; link_->sioStartSeen_ = true; }  // child: busy
    } else if (mode == 0 || mode == 1) {
        if (!(io_[0x128] & 1)) return;  // external clock: wait for the other side to clock us
        int bits = mode == 1 ? 32 : 8;
        sioCycles_ = bits * ((io_[0x128] & 2) ? 8 : 64);  // 2 MHz or 256 kHz
    }
}

void Gba::sioRaise(Gba& g) {
    g.io_[0x128] &= 0x7F;
    g.sioStartSeen_ = false;
    if (g.io_[0x129] & 0x40) g.requestInterrupt(7);
}

void Gba::sioFinish() {
    int mode = sioMode();
    if (mode == 2) {
        uint16_t data[4] = {load<uint16_t>(&io_[0x12A]), 0xFFFF, 0xFFFF, 0xFFFF};
        if (link_ && link_->sioMode() == 2) data[1] = load<uint16_t>(&link_->io_[0x12A]);
        for (Gba* g : {this, link_}) {
            if (!g || (g != this && g->sioMode() != 2)) continue;
            for (int i = 0; i < 4; ++i) store<uint16_t>(&g->io_[0x120 + i * 2], data[i]);
            sioRaise(*g);
        }
        return;
    }
    if (mode == 0 || mode == 1) {
        Gba* peer = link_;
        bool peerReady = peer && peer->sioMode() == mode && (peer->io_[0x128] & 0x81) == 0x80;
        if (mode == 1) {
            uint32_t mine = load<uint32_t>(&io_[0x120]);
            uint32_t theirs = peerReady ? load<uint32_t>(&peer->io_[0x120]) : 0xFFFFFFFFu;
            store<uint32_t>(&io_[0x120], theirs);
            if (peerReady) store<uint32_t>(&peer->io_[0x120], mine);
        } else {
            uint8_t mine = io_[0x12A];
            io_[0x12A] = peerReady ? peer->io_[0x12A] : 0xFF;
            if (peerReady) peer->io_[0x12A] = mine;
        }
        if (peerReady) sioRaise(*peer);
        sioRaise(*this);
    }
}

// ------------------------------------------------------------------ debug output

void Gba::debugWrite8(uint32_t off, uint8_t v) {
    if (off >= 0xFFF600 && off < 0xFFF700) debugBuf_[off - 0xFFF600] = char(v);
}

void Gba::debugWrite16(uint32_t off, uint16_t v) {
    if (off >= 0xFFF600 && off < 0xFFF700) {
        debugWrite8(off, uint8_t(v));
        debugWrite8(off + 1, uint8_t(v >> 8));
    } else if (off == 0xFFF780) {
        debugEnabled_ = v == 0xC0DE;
    } else if (off == 0xFFF700 && debugEnabled_ && (v & 0x100)) {
        size_t n = 0;
        while (n < debugBuf_.size() && debugBuf_[n]) ++n;
        if (debugOut_.size() < (1u << 20)) debugOut_.append(debugBuf_.data(), n).push_back('\n');
        debugBuf_.fill(0);
    }
}

}  // namespace emu::gba
