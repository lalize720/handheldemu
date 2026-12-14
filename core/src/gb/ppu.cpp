// Scanline-based PPU for DMG and CGB. Each line is drawn in one go when
// mode 3 ends, which is accurate enough for nearly all commercial games.
#include "gb.h"

#include <algorithm>

namespace emu::gb {

namespace {
constexpr int kDotsPerLine = 456;
constexpr int kMode2Dots = 80;
constexpr int kMode3Dots = 172;
// Default DMG shades (a soft green-grey, like the original screen).
constexpr uint32_t kDmgShades[4] = {0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820};
}  // namespace

void Ppu::reset(bool cgb) {
    cgb_ = cgb;
    vram_.fill(0);
    oam_.fill(0);
    bgPal_.fill(0xFF);
    objPal_.fill(0xFF);
    bcps_ = ocps_ = 0;
    lcdc_ = 0x91;
    stat_ = 0x85 & 0x7C;
    scy_ = scx_ = 0;
    ly_ = 0;
    lyc_ = 0;
    bgp_ = 0xFC;
    obp0_ = obp1_ = 0xFF;
    wy_ = wx_ = 0;
    vbk_ = 0;
    opri_ = cgb ? 0 : 1;
    dot_ = 0;
    windowLine_ = 0;
    windowTriggered_ = false;
    statLine_ = false;
    frameReady_ = false;
    back_.fill(kDmgShades[0]);
    front_.fill(kDmgShades[0]);
    setMode(2);
}

void Ppu::setMode(int m) {
    stat_ = uint8_t((stat_ & ~3) | m);
}

void Ppu::updateStat() {
    bool coincidence = ly_ == lyc_;
    stat_ = uint8_t((stat_ & ~4) | (coincidence ? 4 : 0));
    int m = stat_ & 3;
    bool line = (coincidence && (stat_ & 0x40)) || (m == 0 && (stat_ & 0x08)) ||
                (m == 1 && (stat_ & 0x10)) || (m == 2 && (stat_ & 0x20));
    if (line && !statLine_) gb_.requestInterrupt(1);
    statLine_ = line;
}

void Ppu::tick(int dots) {
    if (!lcdOn()) return;
    while (dots-- > 0) {
        ++dot_;
        if (ly_ < 144) {
            if (dot_ == kMode2Dots) {
                setMode(3);
            } else if (dot_ == kMode2Dots + kMode3Dots) {
                renderLine();
                setMode(0);
                gb_.hblankStarted();
            }
        }
        if (dot_ >= kDotsPerLine) {
            dot_ = 0;
            ++ly_;
            if (ly_ == 144) {
                setMode(1);
                gb_.requestInterrupt(0);
                std::swap(front_, back_);
                frameReady_ = true;
            } else if (ly_ > 153) {
                ly_ = 0;
                windowLine_ = 0;
                windowTriggered_ = false;
                setMode(2);
            } else if (ly_ < 144) {
                setMode(2);
            }
        }
        updateStat();
    }
}

uint8_t Ppu::readReg(uint16_t addr) const {
    switch (addr) {
        case 0xFF40: return lcdc_;
        case 0xFF41: return uint8_t(0x80 | stat_);
        case 0xFF42: return scy_;
        case 0xFF43: return scx_;
        case 0xFF44: return ly_;
        case 0xFF45: return lyc_;
        case 0xFF47: return bgp_;
        case 0xFF48: return obp0_;
        case 0xFF49: return obp1_;
        case 0xFF4A: return wy_;
        case 0xFF4B: return wx_;
        case 0xFF4F: return cgb_ ? uint8_t(0xFE | vbk_) : 0xFF;
        case 0xFF68: return cgb_ ? uint8_t(bcps_ | 0x40) : 0xFF;
        case 0xFF69: return cgb_ ? bgPal_[bcps_ & 0x3F] : 0xFF;
        case 0xFF6A: return cgb_ ? uint8_t(ocps_ | 0x40) : 0xFF;
        case 0xFF6B: return cgb_ ? objPal_[ocps_ & 0x3F] : 0xFF;
        case 0xFF6C: return cgb_ ? uint8_t(0xFE | opri_) : 0xFF;
        default: return 0xFF;
    }
}

void Ppu::writeReg(uint16_t addr, uint8_t v) {
    switch (addr) {
        case 0xFF40: {
            bool wasOn = lcdOn();
            lcdc_ = v;
            if (wasOn && !lcdOn()) {
                ly_ = 0;
                dot_ = 0;
                setMode(0);
                // Blank screen while the LCD is off.
                back_.fill(cgb_ ? 0xFFFFFFFF : kDmgShades[0]);
            } else if (!wasOn && lcdOn()) {
                ly_ = 0;
                dot_ = 0;
                windowLine_ = 0;
                windowTriggered_ = false;
                setMode(2);
                updateStat();
            }
            break;
        }
        case 0xFF41: stat_ = uint8_t((stat_ & 0x07) | (v & 0x78)); if (lcdOn()) updateStat(); break;
        case 0xFF42: scy_ = v; break;
        case 0xFF43: scx_ = v; break;
        case 0xFF44: break;  // read-only
        case 0xFF45: lyc_ = v; if (lcdOn()) updateStat(); break;
        case 0xFF47: bgp_ = v; break;
        case 0xFF48: obp0_ = v; break;
        case 0xFF49: obp1_ = v; break;
        case 0xFF4A: wy_ = v; break;
        case 0xFF4B: wx_ = v; break;
        case 0xFF4F: if (cgb_) vbk_ = v & 1; break;
        case 0xFF68: if (cgb_) bcps_ = v & 0xBF; break;
        case 0xFF69:
            if (cgb_) {
                bgPal_[bcps_ & 0x3F] = v;
                if (bcps_ & 0x80) bcps_ = uint8_t(0x80 | ((bcps_ + 1) & 0x3F));
            }
            break;
        case 0xFF6A: if (cgb_) ocps_ = v & 0xBF; break;
        case 0xFF6B:
            if (cgb_) {
                objPal_[ocps_ & 0x3F] = v;
                if (ocps_ & 0x80) ocps_ = uint8_t(0x80 | ((ocps_ + 1) & 0x3F));
            }
            break;
        case 0xFF6C: if (cgb_) opri_ = v & 1; break;
        default: break;
    }
}

uint8_t Ppu::readVram(uint16_t addr) const {
    if (lcdOn() && mode() == 3) return 0xFF;
    return vram_[vbk_ * 0x2000 + (addr & 0x1FFF)];
}
void Ppu::writeVram(uint16_t addr, uint8_t v) {
    if (lcdOn() && mode() == 3) return;
    vram_[vbk_ * 0x2000 + (addr & 0x1FFF)] = v;
}
uint8_t Ppu::readOam(uint16_t addr) const {
    if (lcdOn() && (mode() == 2 || mode() == 3)) return 0xFF;
    return oam_[addr - 0xFE00];
}
void Ppu::writeOam(uint16_t addr, uint8_t v) {
    if (lcdOn() && (mode() == 2 || mode() == 3)) return;
    oam_[addr - 0xFE00] = v;
}

uint32_t Ppu::dmgColor(uint8_t pal, int idx) const {
    return kDmgShades[(pal >> (idx * 2)) & 3];
}

uint32_t Ppu::cgbColor(const std::array<uint8_t, 64>& pal, int palette, int idx) const {
    int i = palette * 8 + idx * 2;
    uint16_t c = uint16_t(pal[i] | pal[i + 1] << 8);
    int r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    // Expand 5-bit channels to 8-bit.
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b);
}

void Ppu::renderLine() {
    uint32_t* out = &back_[ly_ * 160];
    // Per-pixel background info used for sprite priority.
    uint8_t bgIndex[160] = {};
    bool bgPriority[160] = {};

    bool bgEnabled = cgb_ || (lcdc_ & 0x01);
    bool windowEnabled = (lcdc_ & 0x20) && (cgb_ || (lcdc_ & 0x01));
    if (ly_ == wy_) windowTriggered_ = true;
    bool windowOnLine = windowEnabled && windowTriggered_ && wx_ <= 166;

    for (int x = 0; x < 160; ++x) {
        if (!bgEnabled) {
            out[x] = dmgColor(0, 0);
            continue;
        }
        bool inWindow = windowOnLine && x + 7 >= wx_;
        int px, py;
        uint16_t mapBase;
        if (inWindow) {
            px = x + 7 - wx_;
            py = windowLine_;
            mapBase = (lcdc_ & 0x40) ? 0x1C00 : 0x1800;
        } else {
            px = (x + scx_) & 0xFF;
            py = (ly_ + scy_) & 0xFF;
            mapBase = (lcdc_ & 0x08) ? 0x1C00 : 0x1800;
        }
        uint16_t mapAddr = uint16_t(mapBase + (py / 8) * 32 + (px / 8));
        uint8_t tile = vram_[mapAddr];
        uint8_t attr = cgb_ ? vram_[0x2000 + mapAddr] : 0;
        int row = py & 7, col = px & 7;
        if (attr & 0x40) row = 7 - row;
        if (attr & 0x20) col = 7 - col;
        uint16_t tileAddr = (lcdc_ & 0x10) ? uint16_t(tile * 16) : uint16_t(0x1000 + int8_t(tile) * 16);
        int bank = (attr & 0x08) ? 0x2000 : 0;
        uint8_t lo = vram_[bank + tileAddr + row * 2];
        uint8_t hi = vram_[bank + tileAddr + row * 2 + 1];
        int bit = 7 - col;
        int idx = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
        bgIndex[x] = uint8_t(idx);
        bgPriority[x] = attr & 0x80;
        out[x] = cgb_ ? cgbColor(bgPal_, attr & 7, idx) : dmgColor(bgp_, idx);
    }
    if (windowOnLine) ++windowLine_;

    if (!(lcdc_ & 0x02)) return;

    // Sprite selection: first 10 sprites in OAM order that overlap this line.
    int height = (lcdc_ & 0x04) ? 16 : 8;
    int selected[10];
    int count = 0;
    for (int i = 0; i < 40 && count < 10; ++i) {
        int sy = oam_[i * 4] - 16;
        if (ly_ >= sy && ly_ < sy + height) selected[count++] = i;
    }
    // Highest priority first. DMG: lower X wins, then lower OAM index.
    // CGB: lower OAM index wins. The first opaque sprite pixel claims the
    // spot even when it ends up hidden behind the background.
    bool dmgOrder = !cgb_ || opri_;
    std::stable_sort(selected, selected + count, [&](int a, int b) {
        if (dmgOrder && oam_[a * 4 + 1] != oam_[b * 4 + 1]) return oam_[a * 4 + 1] < oam_[b * 4 + 1];
        return a < b;
    });
    bool claimed[160] = {};
    for (int s = 0; s < count; ++s) {
        int i = selected[s];
        int sy = oam_[i * 4] - 16;
        int sx = oam_[i * 4 + 1] - 8;
        uint8_t tile = oam_[i * 4 + 2];
        uint8_t attr = oam_[i * 4 + 3];
        if (height == 16) tile &= 0xFE;
        int row = ly_ - sy;
        if (attr & 0x40) row = height - 1 - row;
        int bank = (cgb_ && (attr & 0x08)) ? 0x2000 : 0;
        uint16_t addr = uint16_t(bank + tile * 16 + row * 2);
        uint8_t lo = vram_[addr], hi = vram_[addr + 1];
        for (int col = 0; col < 8; ++col) {
            int x = sx + col;
            if (x < 0 || x >= 160) continue;
            int bit = (attr & 0x20) ? col : 7 - col;
            int idx = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
            if (idx == 0 || claimed[x]) continue;
            claimed[x] = true;
            bool bgWins;
            if (cgb_) {
                bool masterPriority = lcdc_ & 0x01;
                bgWins = masterPriority && bgIndex[x] != 0 && (bgPriority[x] || (attr & 0x80));
            } else {
                bgWins = (attr & 0x80) && bgIndex[x] != 0;
            }
            if (bgWins) continue;
            out[x] = cgb_ ? cgbColor(objPal_, attr & 7, idx) : dmgColor((attr & 0x10) ? obp1_ : obp0_, idx);
        }
    }
}

}  // namespace emu::gb
