#include "gba.h"

namespace emu::gba {

bool Gba::loadRom(const std::vector<uint8_t>& rom) {
    (void)rom;
    error_ = "Game Boy Advance support is not implemented yet";
    return false;
}

bool Gba::loadBios(const std::vector<uint8_t>& bios) {
    // The GBA BIOS is copyrighted: users must supply their own 16 KiB dump.
    return bios.size() == 16 * 1024;
}

}  // namespace emu::gba
