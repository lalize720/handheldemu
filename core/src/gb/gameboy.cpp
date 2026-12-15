#include <algorithm>

#include "gb.h"

namespace emu::gb {

GameBoy::GameBoy() : cpu_(*this), ppu_(*this) {}

bool GameBoy::loadRom(const std::vector<uint8_t>& rom) {
    error_.clear();
    loaded_ = cart_.load(rom, error_);
    romId_ = romFingerprint(rom);
    if (loaded_) reset();
    return loaded_;
}

void GameBoy::reset() {
    cgbMode_ = cart_.cgbFlag() && !forceDmg_;
    cpu_.reset(cgbMode_);
    ppu_.reset(cgbMode_);
    apu_.reset(cgbMode_);
    wram_.fill(0);
    hram_.fill(0);
    wramBank_ = 1;
    key1_ = 0;
    doubleSpeed_ = false;
    if_ = 0xE1;
    ie_ = 0;
    joyp_ = 0x30;
    sb_ = 0;
    sc_ = 0x7E;
    divCounter_ = 0xABCC;
    tima_ = tma_ = 0;
    tac_ = 0xF8;
    timaReloadDelay_ = 0;
    lastTimerBit_ = false;
    serialCycles_ = 0;
    serial_.clear();
    dmaActive_ = false;
    dmaIndex_ = dmaDelay_ = 0;
    hdmaActive_ = false;
    hdmaRemaining_ = 0;
}

// ------------------------------------------------------------------ timing

bool GameBoy::timerBit() const {
    static const int bits[4] = {9, 3, 5, 7};
    return (tac_ & 4) && ((divCounter_ >> bits[tac_ & 3]) & 1);
}

void GameBoy::setDiv(uint16_t v) {
    int apuBit = doubleSpeed_ ? 13 : 12;
    bool apuBefore = (divCounter_ >> apuBit) & 1;
    divCounter_ = v;
    if (apuBefore && !((divCounter_ >> apuBit) & 1)) apu_.frameSequencerStep();
    bool bit = timerBit();
    if (lastTimerBit_ && !bit) {
        if (++tima_ == 0) timaReloadDelay_ = 1;
    }
    lastTimerBit_ = bit;
}

void GameBoy::tickMCycle() {
    ++mcycles_;
    // Timer reload happens one M-cycle after TIMA overflows.
    if (timaReloadDelay_ && --timaReloadDelay_ == 0) {
        tima_ = tma_;
        requestInterrupt(2);
    }
    setDiv(uint16_t(divCounter_ + 4));

    // Serial transfer with the internal clock. Without a link partner 1s shift in.
    if (serialCycles_ > 0) {
        serialCycles_ -= 4;
        if (serialCycles_ <= 0) {
            sb_ = link_ ? link_->linkExchange(sb_) : 0xFF;
            sc_ &= 0x7F;
            requestInterrupt(3);
        }
    }

    // OAM DMA: one byte per M-cycle.
    if (dmaActive_) {
        if (dmaDelay_ > 0) {
            --dmaDelay_;
        } else {
            ppu_.oamDmaWrite(uint8_t(dmaIndex_), read(uint16_t(dmaSource_ + dmaIndex_)));
            if (++dmaIndex_ >= 0xA0) dmaActive_ = false;
        }
    }

    // In double speed mode the CPU runs twice as fast as the PPU and APU.
    int dots = doubleSpeed_ ? 2 : 4;
    time_ += uint64_t(dots) * 4;
    ppu_.tick(dots);
    apu_.tick(dots);
    cart_.tickRtc(dots);
}

bool GameBoy::trySpeedSwitch() {
    if (!cgbMode_ || !(key1_ & 1)) return false;
    doubleSpeed_ = !doubleSpeed_;
    key1_ = 0;
    divCounter_ = 0;
    return true;
}

void GameBoy::hblankStarted() {
    if (hdmaActive_ && !cpu_.halted) {
        hdmaCopyBlock();
        if (--hdmaRemaining_ <= 0) hdmaActive_ = false;
    }
}

void GameBoy::hdmaCopyBlock() {
    for (int i = 0; i < 16; ++i) {
        uint8_t v = read(hdmaSrc_++);
        ppu_.vramRawWrite(ppu_.vramBank(), uint16_t((hdmaDst_++) & 0x1FFF), v);
    }
}

// ------------------------------------------------------------------ bus

uint8_t GameBoy::busRead(uint16_t addr) {
    tickMCycle();
    if (dmaActive_ && dmaDelay_ == 0 && addr < 0xFF00) return 0xFF;
    return read(addr);
}

void GameBoy::busWrite(uint16_t addr, uint8_t v) {
    tickMCycle();
    if (dmaActive_ && dmaDelay_ == 0 && addr < 0xFF00) return;
    write(addr, v);
}

uint8_t GameBoy::read(uint16_t addr) const {
    if (addr < 0x8000) return cart_.read(addr);
    if (addr < 0xA000) return ppu_.readVram(addr);
    if (addr < 0xC000) return cart_.read(addr);
    if (addr < 0xD000) return wram_[addr - 0xC000];
    if (addr < 0xE000) return wram_[wramBank_ * 0x1000 + (addr - 0xD000)];
    if (addr < 0xFE00) return read(uint16_t(addr - 0x2000));  // echo RAM
    if (addr < 0xFEA0) return ppu_.readOam(addr);
    if (addr < 0xFF00) return 0xFF;
    if (addr < 0xFF80) return readIo(addr);
    if (addr < 0xFFFF) return hram_[addr - 0xFF80];
    return ie_;
}

void GameBoy::write(uint16_t addr, uint8_t v) {
    if (addr < 0x8000) { cart_.write(addr, v); return; }
    if (addr < 0xA000) { ppu_.writeVram(addr, v); return; }
    if (addr < 0xC000) { cart_.write(addr, v); return; }
    if (addr < 0xD000) { wram_[addr - 0xC000] = v; return; }
    if (addr < 0xE000) { wram_[wramBank_ * 0x1000 + (addr - 0xD000)] = v; return; }
    if (addr < 0xFE00) { write(uint16_t(addr - 0x2000), v); return; }
    if (addr < 0xFEA0) { ppu_.writeOam(addr, v); return; }
    if (addr < 0xFF00) return;
    if (addr < 0xFF80) { writeIo(addr, v); return; }
    if (addr < 0xFFFF) { hram_[addr - 0xFF80] = v; return; }
    ie_ = v;
}

uint8_t GameBoy::joypadValue() const {
    uint8_t v = 0x0F;
    if (!(joyp_ & 0x10)) {  // d-pad selected
        if (buttons_ & BTN_RIGHT) v &= ~1;
        if (buttons_ & BTN_LEFT) v &= ~2;
        if (buttons_ & BTN_UP) v &= ~4;
        if (buttons_ & BTN_DOWN) v &= ~8;
    }
    if (!(joyp_ & 0x20)) {  // buttons selected
        if (buttons_ & BTN_A) v &= ~1;
        if (buttons_ & BTN_B) v &= ~2;
        if (buttons_ & BTN_SELECT) v &= ~4;
        if (buttons_ & BTN_START) v &= ~8;
    }
    return uint8_t(0xC0 | joyp_ | v);
}

uint8_t GameBoy::readIo(uint16_t addr) const {
    if (addr >= 0xFF10 && addr <= 0xFF3F) return apu_.read(addr);
    if ((addr >= 0xFF40 && addr <= 0xFF4B) || addr == 0xFF4F || (addr >= 0xFF68 && addr <= 0xFF6C))
        return ppu_.readReg(addr);
    switch (addr) {
        case 0xFF00: return joypadValue();
        case 0xFF01: return sb_;
        case 0xFF02: return uint8_t(sc_ | (cgbMode_ ? 0x7C : 0x7E));
        case 0xFF04: return uint8_t(divCounter_ >> 8);
        case 0xFF05: return tima_;
        case 0xFF06: return tma_;
        case 0xFF07: return uint8_t(tac_ | 0xF8);
        case 0xFF0F: return uint8_t(if_ | 0xE0);
        case 0xFF46: return uint8_t(dmaSource_ >> 8);
        default: break;
    }
    if (!cgbMode_) return 0xFF;
    switch (addr) {
        case 0xFF4D: return uint8_t(0x7E | (doubleSpeed_ ? 0x80 : 0) | (key1_ & 1));
        case 0xFF55: return hdmaActive_ ? uint8_t((hdmaRemaining_ - 1) & 0x7F) : 0xFF;
        case 0xFF56: return uint8_t(rp_ | 0x3C);
        case 0xFF70: return uint8_t(0xF8 | wramBank_);
        case 0xFF72: return undoc_[0];
        case 0xFF73: return undoc_[1];
        case 0xFF75: return uint8_t(undoc_[3] | 0x8F);
        default: return 0xFF;
    }
}

void GameBoy::writeIo(uint16_t addr, uint8_t v) {
    if (addr >= 0xFF10 && addr <= 0xFF3F) { apu_.write(addr, v); return; }
    if ((addr >= 0xFF40 && addr <= 0xFF4B && addr != 0xFF46) || addr == 0xFF4F || (addr >= 0xFF68 && addr <= 0xFF6C)) {
        ppu_.writeReg(addr, v);
        return;
    }
    switch (addr) {
        case 0xFF00: joyp_ = v & 0x30; return;
        case 0xFF01: sb_ = v; return;
        case 0xFF02:
            sc_ = v;
            if ((v & 0x81) == 0x81) {
                if (!link_) serial_ += char(sb_);  // test ROMs print through the serial port
                serialCycles_ = (cgbMode_ && (v & 2)) ? 128 : 4096;
            }
            return;
        case 0xFF04: setDiv(0); return;
        case 0xFF05: tima_ = v; timaReloadDelay_ = 0; return;
        case 0xFF06: tma_ = v; return;
        case 0xFF07: {
            tac_ = v & 7;
            // Changing TAC can cause a falling edge on the multiplexer output.
            setDiv(divCounter_);
            return;
        }
        case 0xFF0F: if_ = v & 0x1F; return;
        case 0xFF46:
            dmaSource_ = uint16_t(v << 8);
            if (dmaSource_ >= 0xE000) dmaSource_ -= 0x2000;
            dmaActive_ = true;
            dmaIndex_ = 0;
            dmaDelay_ = 1;
            return;
        case 0xFF50: return;  // boot ROM disable (no boot ROM mapped)
        default: break;
    }
    if (!cgbMode_) return;
    switch (addr) {
        case 0xFF4D: key1_ = v & 1; return;
        case 0xFF51: hdmaRegs_[0] = v; return;
        case 0xFF52: hdmaRegs_[1] = v & 0xF0; return;
        case 0xFF53: hdmaRegs_[2] = v & 0x1F; return;
        case 0xFF54: hdmaRegs_[3] = v & 0xF0; return;
        case 0xFF55: {
            if (hdmaActive_ && !(v & 0x80)) { hdmaActive_ = false; return; }  // cancel
            hdmaSrc_ = uint16_t(hdmaRegs_[0] << 8 | hdmaRegs_[1]);
            hdmaDst_ = uint16_t(0x8000 | hdmaRegs_[2] << 8 | hdmaRegs_[3]);
            int blocks = (v & 0x7F) + 1;
            if (v & 0x80) {
                hdmaActive_ = true;
                hdmaRemaining_ = blocks;
                if (ppu_.lcdOn() && ppu_.mode() == 0) { hdmaCopyBlock(); if (--hdmaRemaining_ == 0) hdmaActive_ = false; }
            } else {
                // General-purpose DMA: the CPU stalls while it copies.
                for (int i = 0; i < blocks; ++i) {
                    hdmaCopyBlock();
                    for (int t = 0; t < (doubleSpeed_ ? 16 : 8); ++t) tickMCycle();
                }
            }
            return;
        }
        case 0xFF56: rp_ = v & 0xC1; return;
        case 0xFF70: wramBank_ = (v & 7) ? (v & 7) : 1; return;
        case 0xFF72: undoc_[0] = v; return;
        case 0xFF73: undoc_[1] = v; return;
        case 0xFF75: undoc_[3] = v & 0x70; return;
        default: return;
    }
}

// ------------------------------------------------------------------ frame

GameBoy::~GameBoy() {
    if (link_ && link_->link_ == this) link_->link_ = nullptr;
}

bool GameBoy::connectLink(Core* other, bool) {
    if (!other) { link_ = nullptr; return true; }
    auto* gb = dynamic_cast<GameBoy*>(other);
    if (!gb) return false;
    link_ = gb;
    return true;
}

uint8_t GameBoy::linkExchange(uint8_t fromMaster) {
    if ((sc_ & 0x81) != 0x80) return 0xFF;  // not waiting for an external-clock transfer
    uint8_t out = sb_;
    sb_ = fromMaster;
    sc_ &= 0x7F;
    requestInterrupt(3);
    return out;
}

void GameBoy::beginFrame() {
    if (buttons_ & ~lastButtons_) requestInterrupt(4);  // joypad interrupt on press
    lastButtons_ = buttons_;
    if (!cheatOps_.empty()) applyCheats();
}

std::string GameBoy::setCheats(const std::vector<std::string>& cheats) {
    std::string firstError;
    std::vector<RomPatch> patches;
    cheatOps_.clear();
    for (size_t i = 0; i < cheats.size(); ++i) {
        CheatProgram p;
        std::string err = parseGbCheat(cheats[i], p);
        if (!err.empty()) {
            if (firstError.empty()) firstError = "Cheat " + std::to_string(i + 1) + ": " + err;
            continue;
        }
        cheatOps_.insert(cheatOps_.end(), p.ops.begin(), p.ops.end());
        patches.insert(patches.end(), p.patches.begin(), p.patches.end());
    }
    cart_.setPatches(patches);
    return firstError;
}

void GameBoy::applyCheats() {
    struct Mem {
        GameBoy& gb;
        uint32_t read(uint32_t addr, int) { return gb.read(uint16_t(addr)); }
        void write(uint32_t addr, int, uint32_t v) {
            if (addr >= 0x8000 && addr <= 0xFFFF) gb.write(uint16_t(addr), uint8_t(v));
        }
    } mem{*this};
    runCheatOps(cheatOps_, mem, buttons_);
}

void GameBoy::runUntil(uint64_t time) {
    if (!loaded_) return;
    while (time_ < time) cpu_.step();
}

void GameBoy::runFrame() {
    if (!loaded_) return;
    beginFrame();

    // Stop at VBlank, or after one frame's worth of cycles if the LCD is off.
    const uint64_t frameMCycles = 70224 / 4 * (doubleSpeed_ ? 2 : 1);
    const uint64_t start = mcycles_;
    while (mcycles_ - start < frameMCycles + 512) {
        cpu_.step();
        if (ppu_.frameReady()) return;
        if (!ppu_.lcdOn() && mcycles_ - start >= frameMCycles) return;
    }
}

std::vector<uint8_t> GameBoy::saveRam() const {
    if (!cart_.hasBattery()) return {};
    return cart_.ram();
}

void GameBoy::loadSaveRam(const std::vector<uint8_t>& data) {
    auto& ram = cart_.ram();
    std::copy_n(data.begin(), std::min(data.size(), ram.size()), ram.begin());
}

}  // namespace emu::gb
