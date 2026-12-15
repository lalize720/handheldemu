#include "gb.h"

namespace emu::gb {

bool Cartridge::load(const std::vector<uint8_t>& rom, std::string& error) {
    if (rom.size() < 0x150) {
        error = "ROM is too small to be a Game Boy cartridge";
        return false;
    }
    rom_ = rom;
    // Pad to a power-of-two number of 16 KiB banks so bank masking is simple.
    size_t banks = 2;
    while (banks * 0x4000 < rom_.size()) banks *= 2;
    rom_.resize(banks * 0x4000, 0xFF);
    romBanks_ = banks;

    title_.clear();
    for (int i = 0x134; i < 0x143 && rom[i]; ++i) title_ += char(rom[i]);
    cgb_ = (rom[0x143] & 0x80) != 0;
    cgbOnly_ = rom[0x143] == 0xC0;

    uint8_t type = rom[0x147];
    switch (type) {
        case 0x00: mbc_ = Mbc::None; break;
        case 0x01: mbc_ = Mbc::Mbc1; break;
        case 0x02: mbc_ = Mbc::Mbc1; break;
        case 0x03: mbc_ = Mbc::Mbc1; battery_ = true; break;
        case 0x05: mbc_ = Mbc::Mbc2; break;
        case 0x06: mbc_ = Mbc::Mbc2; battery_ = true; break;
        case 0x08: mbc_ = Mbc::None; break;
        case 0x09: mbc_ = Mbc::None; battery_ = true; break;
        case 0x0F: case 0x10: mbc_ = Mbc::Mbc3; battery_ = true; rtcPresent_ = true; break;
        case 0x11: case 0x12: mbc_ = Mbc::Mbc3; break;
        case 0x13: mbc_ = Mbc::Mbc3; battery_ = true; break;
        case 0x19: case 0x1A: case 0x1C: case 0x1D: mbc_ = Mbc::Mbc5; break;
        case 0x1B: case 0x1E: mbc_ = Mbc::Mbc5; battery_ = true; break;
        default:
            error = "Unsupported cartridge type 0x" + std::to_string(type);
            return false;
    }

    static const size_t ramSizes[] = {0, 0, 1, 4, 16, 8};
    uint8_t ramCode = rom[0x149];
    ramBanks_ = ramCode < 6 ? ramSizes[ramCode] : 0;
    if (mbc_ == Mbc::Mbc2) ram_.assign(512, 0xFF);
    else ram_.assign(ramBanks_ * 0x2000, 0xFF);
    if (ramCode == 1) ram_.assign(0x800, 0xFF);  // 2 KiB

    ramEnabled_ = false;
    romBank_ = 1;
    ramBank_ = bankHi_ = 0;
    mbc1Mode_ = false;
    return true;
}

uint8_t Cartridge::read(uint16_t addr) const {
    if (addr < 0x4000) {
        size_t bank = 0;
        if (mbc_ == Mbc::Mbc1 && mbc1Mode_) bank = (bankHi_ << 5) & (romBanks_ - 1);
        return rom_[bank * 0x4000 + addr];
    }
    if (addr < 0x8000) {
        size_t bank = romBank_;
        if (mbc_ == Mbc::Mbc1) bank = (bankHi_ << 5) | (romBank_ & 0x1F);
        bank &= romBanks_ - 1;
        return rom_[bank * 0x4000 + (addr - 0x4000)];
    }
    // A000-BFFF
    if (!ramEnabled_) return 0xFF;
    uint16_t off = addr - 0xA000;
    switch (mbc_) {
        case Mbc::Mbc2: return 0xF0 | (ram_[off & 0x1FF] & 0x0F);
        case Mbc::Mbc3:
            if (ramBank_ >= 0x08 && ramBank_ <= 0x0C) return rtcPresent_ ? rtcLatched_[ramBank_ - 8] : 0xFF;
            [[fallthrough]];
        default: {
            if (ram_.empty()) return 0xFF;
            size_t bank = ramBank_;
            if (mbc_ == Mbc::Mbc1) bank = mbc1Mode_ ? bankHi_ : 0;
            size_t idx = (bank * 0x2000 + off) % ram_.size();
            return ram_[idx];
        }
    }
}

void Cartridge::write(uint16_t addr, uint8_t v) {
    if (addr >= 0xA000) {
        if (!ramEnabled_) return;
        uint16_t off = addr - 0xA000;
        if (mbc_ == Mbc::Mbc2) { ram_[off & 0x1FF] = v & 0x0F; return; }
        if (mbc_ == Mbc::Mbc3 && ramBank_ >= 0x08 && ramBank_ <= 0x0C) {
            if (rtcPresent_) { rtc_[ramBank_ - 8] = v; rtcLatched_[ramBank_ - 8] = v; }
            return;
        }
        if (ram_.empty()) return;
        size_t bank = ramBank_;
        if (mbc_ == Mbc::Mbc1) bank = mbc1Mode_ ? bankHi_ : 0;
        ram_[(bank * 0x2000 + off) % ram_.size()] = v;
        return;
    }
    switch (mbc_) {
        case Mbc::None: break;
        case Mbc::Mbc1:
            if (addr < 0x2000) ramEnabled_ = (v & 0x0F) == 0x0A;
            else if (addr < 0x4000) { romBank_ = v & 0x1F; if (romBank_ == 0) romBank_ = 1; }
            else if (addr < 0x6000) bankHi_ = v & 3;
            else mbc1Mode_ = v & 1;
            break;
        case Mbc::Mbc2:
            if (addr < 0x4000) {
                if (addr & 0x100) { romBank_ = v & 0x0F; if (romBank_ == 0) romBank_ = 1; }
                else ramEnabled_ = (v & 0x0F) == 0x0A;
            }
            break;
        case Mbc::Mbc3:
            if (addr < 0x2000) ramEnabled_ = (v & 0x0F) == 0x0A;
            else if (addr < 0x4000) { romBank_ = v & 0x7F; if (romBank_ == 0) romBank_ = 1; }
            else if (addr < 0x6000) ramBank_ = v;
            else {
                if (rtcLatchPrev_ == 0 && v == 1) rtcLatched_ = rtc_;
                rtcLatchPrev_ = v;
            }
            break;
        case Mbc::Mbc5:
            if (addr < 0x2000) ramEnabled_ = (v & 0x0F) == 0x0A;
            else if (addr < 0x3000) romBank_ = (romBank_ & 0x100) | v;
            else if (addr < 0x4000) romBank_ = (romBank_ & 0xFF) | ((v & 1) << 8);
            else if (addr < 0x6000) ramBank_ = v & 0x0F;
            break;
    }
}

void Cartridge::tickRtc(int cpuCycles) {
    if (!rtcPresent_ || (rtc_[4] & 0x40)) return;  // halted
    rtcSubCycles_ += cpuCycles;
    while (rtcSubCycles_ >= 4194304) {
        rtcSubCycles_ -= 4194304;
        if (++rtc_[0] < 60) continue;
        rtc_[0] = 0;
        if (++rtc_[1] < 60) continue;
        rtc_[1] = 0;
        if (++rtc_[2] < 24) continue;
        rtc_[2] = 0;
        int day = ((rtc_[4] & 1) << 8 | rtc_[3]) + 1;
        if (day > 511) { day = 0; rtc_[4] |= 0x80; }
        rtc_[3] = day & 0xFF;
        rtc_[4] = (rtc_[4] & 0xFE) | ((day >> 8) & 1);
    }
}

}  // namespace emu::gb

namespace emu::gb {

void Cartridge::setPatches(const std::vector<RomPatch>& patches) {
    // Put back what the previous cheats changed, newest first.
    for (auto it = patched_.rbegin(); it != patched_.rend(); ++it) rom_[it->first] = it->second;
    patched_.clear();
    for (const RomPatch& p : patches) {
        // A Game Genie patches whatever bank is mapped at the address, so patch it in every bank.
        std::vector<uint32_t> offsets;
        if (p.addr < 0x4000) {
            offsets.push_back(p.addr);
        } else {
            for (uint32_t base = 0x4000; base + 0x4000 <= rom_.size(); base += 0x4000) offsets.push_back(base + p.addr - 0x4000);
        }
        for (uint32_t off : offsets) {
            if (off >= rom_.size()) continue;
            if (p.check && rom_[off] != p.compare) continue;
            patched_.emplace_back(off, rom_[off]);
            rom_[off] = uint8_t(p.value);
        }
    }
}

}  // namespace emu::gb
