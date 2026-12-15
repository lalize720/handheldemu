// Cartridge save memory: SRAM, Flash (64/128 KiB) and EEPROM (512 B / 8 KiB).
#include <algorithm>
#include <cstring>

#include "gba.h"

namespace emu::gba {

namespace {
bool contains(const std::vector<uint8_t>& rom, const char* needle) {
    size_t n = std::strlen(needle);
    auto it = std::search(rom.begin(), rom.end(), needle, needle + n);
    return it != rom.end();
}
}  // namespace

void Backup::detect(const std::vector<uint8_t>& rom) {
    // Games built with Nintendo's SDK embed the save library's name in the ROM.
    if (contains(rom, "EEPROM_V")) type_ = Type::Eeprom;
    else if (contains(rom, "FLASH1M_V")) type_ = Type::Flash128;
    else if (contains(rom, "FLASH_V") || contains(rom, "FLASH512_V")) type_ = Type::Flash64;
    else if (contains(rom, "SRAM_V") || contains(rom, "SRAM_F_V")) type_ = Type::Sram;
    else type_ = Type::None;

    switch (type_) {
        case Type::Sram: data_.assign(0x8000, 0xFF); break;
        case Type::Flash64: data_.assign(0x10000, 0xFF); break;
        case Type::Flash128: data_.assign(0x20000, 0xFF); break;
        case Type::Eeprom: data_.assign(0x2000, 0xFF); break;
        case Type::None: data_.clear(); break;
    }
    flashState_ = 0;
    flashIdMode_ = flashErase_ = flashWrite_ = flashBankSelect_ = false;
    flashBank_ = 0;
    eepromAddrBits_ = 0;
    eepromIn_.clear();
    eepromReadPos_ = 0;
}

uint8_t Backup::read8(uint32_t addr) {
    uint32_t off = addr & 0xFFFF;
    switch (type_) {
        case Type::Sram: return data_[off & 0x7FFF];
        case Type::Flash64:
        case Type::Flash128:
            if (flashIdMode_ && off < 2) {
                // Report a Macronix chip of the right size.
                if (type_ == Type::Flash64) return off == 0 ? 0xC2 : 0x1C;
                return off == 0 ? 0xC2 : 0x09;
            }
            return data_[flashBank_ * 0x10000 + off];
        default: return 0xFF;
    }
}

void Backup::write8(uint32_t addr, uint8_t v) {
    uint32_t off = addr & 0xFFFF;
    if (type_ == Type::Sram) { data_[off & 0x7FFF] = v; return; }
    if (type_ != Type::Flash64 && type_ != Type::Flash128) return;

    if (flashWrite_) {
        data_[flashBank_ * 0x10000 + off] = v;
        flashWrite_ = false;
        return;
    }
    if (flashBankSelect_ && off == 0) {
        if (type_ == Type::Flash128) flashBank_ = v & 1;
        flashBankSelect_ = false;
        return;
    }
    switch (flashState_) {
        case 0:
            if (off == 0x5555 && v == 0xAA) flashState_ = 1;
            break;
        case 1:
            flashState_ = (off == 0x2AAA && v == 0x55) ? 2 : 0;
            break;
        case 2:
            flashState_ = 0;
            if (off == 0x5555) {
                switch (v) {
                    case 0x90: flashIdMode_ = true; break;
                    case 0xF0: flashIdMode_ = false; break;
                    case 0x80: flashErase_ = true; break;
                    case 0x10:
                        if (flashErase_) std::fill(data_.begin(), data_.end(), 0xFF);
                        flashErase_ = false;
                        break;
                    case 0xA0: flashWrite_ = true; break;
                    case 0xB0: flashBankSelect_ = true; break;
                    default: break;
                }
            } else if (flashErase_ && v == 0x30) {
                auto start = data_.begin() + flashBank_ * 0x10000 + (off & 0xF000);
                std::fill(start, start + 0x1000, 0xFF);
                flashErase_ = false;
            }
            break;
    }
}

void Backup::setEepromSizeHint(int bits) {
    if (eepromAddrBits_) return;
    if (bits == 9 || bits == 73) eepromAddrBits_ = 6;
    else if (bits == 17 || bits == 81) eepromAddrBits_ = 14;
}

void Backup::eepromWrite(uint16_t bit) {
    eepromIn_.push_back(bit & 1);
    int ab = eepromAddrBits_ ? eepromAddrBits_ : 14;
    if (eepromIn_.size() < 2) return;
    bool read = eepromIn_[0] == 1 && eepromIn_[1] == 1;
    bool write = eepromIn_[0] == 1 && eepromIn_[1] == 0;
    if (!read && !write) { eepromIn_.clear(); return; }
    size_t needed = 2 + ab + (write ? 64 : 0) + 1;
    if (eepromIn_.size() < needed) return;

    uint32_t block = 0;
    for (int i = 0; i < ab; ++i) block = (block << 1) | uint32_t(eepromIn_[2 + i]);
    block &= ab == 6 ? 0x3F : 0x3FF;
    uint8_t* p = &data_[block * 8];
    if (read) {
        eepromReadBuf_ = 0;
        for (int i = 0; i < 8; ++i) eepromReadBuf_ = (eepromReadBuf_ << 8) | p[i];
        eepromReadPos_ = 68;
    } else {
        for (int i = 0; i < 8; ++i) {
            uint8_t byte = 0;
            for (int b = 0; b < 8; ++b) byte = uint8_t((byte << 1) | eepromIn_[2 + ab + i * 8 + b]);
            p[i] = byte;
        }
    }
    eepromIn_.clear();
}

uint16_t Backup::eepromRead() {
    if (eepromReadPos_ == 0) return 1;  // ready
    int pos = 68 - eepromReadPos_;
    --eepromReadPos_;
    if (pos < 4) return 0;  // four dummy bits
    return uint16_t((eepromReadBuf_ >> (63 - (pos - 4))) & 1);
}

}  // namespace emu::gba
