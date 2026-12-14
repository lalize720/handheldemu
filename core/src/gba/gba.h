// Game Boy Advance core: placeholder so the app, file picker and JNI layer
// already handle .gba files. The ARM7TDMI CPU, memory map and PPU come next.
#pragma once
#include "emu/core.h"

namespace emu::gba {

class Gba final : public Core {
public:
    System system() const override { return System::GBA; }
    bool loadRom(const std::vector<uint8_t>& rom) override;
    bool loadBios(const std::vector<uint8_t>& bios) override;
    void reset() override {}
    void runFrame() override {}
    int width() const override { return 240; }
    int height() const override { return 160; }
    const uint32_t* framebuffer() const override { return fb_; }
    void setButtons(uint32_t) override {}
    double framesPerSecond() const override { return 16777216.0 / 280896.0; }

private:
    uint32_t fb_[240 * 160] = {};
};

}  // namespace emu::gba
