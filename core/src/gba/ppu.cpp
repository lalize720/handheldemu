// GBA PPU, drawn one scanline at a time: text and affine backgrounds, the
// three bitmap modes, regular and affine sprites, windows and color effects.
#include <algorithm>
#include <cstring>

#include "gba.h"

namespace emu::gba {

namespace {
constexpr int kObjSizes[3][4][2] = {
    {{8, 8}, {16, 16}, {32, 32}, {64, 64}},  // square
    {{16, 8}, {32, 8}, {32, 16}, {64, 32}},  // wide
    {{8, 16}, {8, 32}, {16, 32}, {32, 64}},  // tall
};

inline uint32_t toArgb(uint16_t c) {
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | r << 16 | g << 8 | b;
}

inline int32_t signExtend28(uint32_t v) { return int32_t(v << 4) >> 4; }
}  // namespace

void Ppu::reset() {
    back_.fill(0xFF000000);
    front_.fill(0xFF000000);
    for (int i = 0; i < 2; ++i) refX_[i] = refY_[i] = 0;
}

uint16_t Ppu::io16(uint32_t off) const {
    const uint8_t* io = gba_.io();
    return uint16_t(io[off] | io[off + 1] << 8);
}

void Ppu::latchAffine() {
    affineRefWritten(0);
    affineRefWritten(1);
}

void Ppu::affineRefWritten(int bg) {
    uint32_t base = 0x28 + bg * 0x10;
    const uint8_t* io = gba_.io();
    uint32_t x, y;
    std::memcpy(&x, io + base, 4);
    std::memcpy(&y, io + base + 4, 4);
    refX_[bg] = signExtend28(x);
    refY_[bg] = signExtend28(y);
}

void Ppu::stepAffine() {
    for (int bg = 0; bg < 2; ++bg) {
        uint32_t base = 0x20 + bg * 0x10;
        refX_[bg] += int16_t(io16(base + 2));  // PB
        refY_[bg] += int16_t(io16(base + 6));  // PD
    }
}

void Ppu::renderTextBg(int bg, int line, Layer& out) {
    const uint8_t* vram = gba_.vram();
    const uint8_t* pal = gba_.palette();
    uint16_t cnt = io16(0x08 + bg * 2);
    int hofs = io16(0x10 + bg * 4) & 0x1FF;
    int vofs = io16(0x12 + bg * 4) & 0x1FF;
    uint32_t charBase = ((cnt >> 2) & 3) * 0x4000;
    uint32_t screenBase = ((cnt >> 8) & 0x1F) * 0x800;
    bool color256 = cnt & 0x80;
    int size = cnt >> 14;
    int widthPx = (size & 1) ? 512 : 256;
    int heightPx = (size & 2) ? 512 : 256;

    int y = (line + vofs) & (heightPx - 1);
    for (int x = 0; x < 240; ++x) {
        int px = (x + hofs) & (widthPx - 1);
        int sbb = 0;
        if (px >= 256) sbb += 1;
        if (y >= 256) sbb += (widthPx == 512) ? 2 : 1;
        uint32_t entryAddr = screenBase + sbb * 0x800 + ((y & 255) / 8) * 64 + ((px & 255) / 8) * 2;
        uint16_t entry = uint16_t(vram[entryAddr] | vram[entryAddr + 1] << 8);
        int tile = entry & 0x3FF;
        int tx = px & 7, ty = y & 7;
        if (entry & 0x400) tx = 7 - tx;
        if (entry & 0x800) ty = 7 - ty;
        int idx;
        uint16_t color = 0;
        if (color256) {
            uint32_t addr = charBase + tile * 64 + ty * 8 + tx;
            idx = addr < 0x10000 ? vram[addr] : 0;
            if (idx) color = uint16_t(pal[idx * 2] | pal[idx * 2 + 1] << 8);
        } else {
            uint32_t addr = charBase + tile * 32 + ty * 4 + tx / 2;
            idx = addr < 0x10000 ? (vram[addr] >> ((tx & 1) * 4)) & 0xF : 0;
            if (idx) {
                int p = ((entry >> 12) * 16 + idx) * 2;
                color = uint16_t(pal[p] | pal[p + 1] << 8);
            }
        }
        out.opaque[x] = idx != 0;
        out.color[x] = color;
    }
}

void Ppu::renderAffineBg(int bg, Layer& out, int32_t fx, int32_t fy) {
    const uint8_t* vram = gba_.vram();
    const uint8_t* pal = gba_.palette();
    uint16_t cnt = io16(0x08 + bg * 2);
    uint32_t charBase = ((cnt >> 2) & 3) * 0x4000;
    uint32_t screenBase = ((cnt >> 8) & 0x1F) * 0x800;
    bool wrap = cnt & 0x2000;
    int size = 128 << (cnt >> 14);
    int tilesPerRow = size / 8;
    int a = bg - 2;
    int16_t pa = int16_t(io16(0x20 + a * 0x10)), pc = int16_t(io16(0x24 + a * 0x10));
    for (int x = 0; x < 240; ++x, fx += pa, fy += pc) {
        int tx = fx >> 8, ty = fy >> 8;
        out.opaque[x] = false;
        if (wrap) {
            tx &= size - 1;
            ty &= size - 1;
        } else if (tx < 0 || ty < 0 || tx >= size || ty >= size) {
            continue;
        }
        uint8_t tile = vram[screenBase + (ty / 8) * tilesPerRow + tx / 8];
        uint32_t addr = charBase + tile * 64 + (ty & 7) * 8 + (tx & 7);
        uint8_t idx = addr < 0x10000 ? vram[addr] : 0;
        if (!idx) continue;
        out.opaque[x] = true;
        out.color[x] = uint16_t(pal[idx * 2] | pal[idx * 2 + 1] << 8);
    }
}

void Ppu::renderBitmap(int mode, Layer& out, int32_t fx, int32_t fy) {
    const uint8_t* vram = gba_.vram();
    const uint8_t* pal = gba_.palette();
    bool page1 = io16(0) & 0x10;
    int w = mode == 5 ? 160 : 240, h = mode == 5 ? 128 : 160;
    uint32_t base = (mode != 3 && page1) ? 0xA000 : 0;
    int16_t pa = int16_t(io16(0x20)), pc = int16_t(io16(0x24));
    for (int x = 0; x < 240; ++x, fx += pa, fy += pc) {
        int tx = fx >> 8, ty = fy >> 8;
        out.opaque[x] = false;
        if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
        if (mode == 4) {
            uint8_t idx = vram[base + ty * w + tx];
            if (!idx) continue;
            out.color[x] = uint16_t(pal[idx * 2] | pal[idx * 2 + 1] << 8);
        } else {
            uint32_t addr = base + (ty * w + tx) * 2;
            out.color[x] = uint16_t(vram[addr] | vram[addr + 1] << 8);
        }
        out.opaque[x] = true;
    }
}

// Horizontal mosaic: each block of `size` pixels repeats its leftmost pixel.
void Ppu::mosaicH(Layer& l, int size) {
    if (size <= 1) return;
    for (int x = 0; x < 240; ++x) {
        int src = x - x % size;
        l.color[x] = l.color[src];
        l.opaque[x] = l.opaque[src];
    }
}

void Ppu::renderObjects(int line, ObjPixel* out) {
    for (int x = 0; x < 240; ++x) out[x] = {0, 4, false, false, false};
    uint16_t mosaic = io16(0x4C);
    int objMosH = ((mosaic >> 8) & 0xF) + 1, objMosV = ((mosaic >> 12) & 0xF) + 1;
    const uint8_t* oam = gba_.oam();
    const uint8_t* vram = gba_.vram();
    const uint8_t* pal = gba_.palette();
    uint16_t dispcnt = io16(0);
    bool oneD = dispcnt & 0x40;
    bool bitmapMode = (dispcnt & 7) >= 3;

    for (int i = 0; i < 128; ++i) {
        const uint8_t* e = oam + i * 8;
        uint16_t a0 = uint16_t(e[0] | e[1] << 8), a1 = uint16_t(e[2] | e[3] << 8), a2 = uint16_t(e[4] | e[5] << 8);
        bool affine = a0 & 0x100;
        if (!affine && (a0 & 0x200)) continue;  // disabled
        int shape = (a0 >> 14) & 3;
        if (shape == 3) continue;
        int mode = (a0 >> 10) & 3;
        if (mode == 3) continue;
        int w = kObjSizes[shape][a1 >> 14][0], h = kObjSizes[shape][a1 >> 14][1];
        int boxW = w, boxH = h;
        if (affine && (a0 & 0x200)) { boxW *= 2; boxH *= 2; }  // double-size
        int y = a0 & 0xFF;
        int x = a1 & 0x1FF;
        if (x >= 240) x -= 512;
        int row = (line - y) & 0xFF;
        if (row >= boxH) continue;
        bool mosaicObj = a0 & 0x1000;
        if (mosaicObj && objMosV > 1) {
            // Vertical mosaic is aligned to the screen: sample the row at the block's top line.
            int mrow = (line - line % objMosV - y) & 0xFF;
            row = mrow < boxH ? mrow : 0;
        }

        int tile = a2 & 0x3FF;
        if (bitmapMode && tile < 512) continue;
        int priority = (a2 >> 10) & 3;
        bool color256 = a0 & 0x2000;
        int palBank = a2 >> 12;

        int16_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (affine) {
            int p = (a1 >> 9) & 0x1F;
            const uint8_t* pp = oam + p * 32;
            pa = int16_t(pp[6] | pp[7] << 8);
            pb = int16_t(pp[14] | pp[15] << 8);
            pc = int16_t(pp[22] | pp[23] << 8);
            pd = int16_t(pp[30] | pp[31] << 8);
        }
        for (int bxScreen = 0; bxScreen < boxW; ++bxScreen) {
            int sx = x + bxScreen;
            if (sx < 0 || sx >= 240) continue;
            int bx = bxScreen;
            if (mosaicObj && objMosH > 1) bx = std::max(0, sx - sx % objMosH - x);
            int tx, ty;
            if (affine) {
                int dx = bx - boxW / 2, dy = row - boxH / 2;
                tx = ((pa * dx + pb * dy) >> 8) + w / 2;
                ty = ((pc * dx + pd * dy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
            } else {
                tx = (a1 & 0x1000) ? w - 1 - bx : bx;
                ty = (a1 & 0x2000) ? h - 1 - row : row;
            }
            int tileX = tx / 8, tileY = ty / 8;
            int t;
            if (color256) {
                t = oneD ? tile + (tileY * (w / 8) + tileX) * 2 : (tile & ~1) + tileY * 32 + tileX * 2;
            } else {
                t = oneD ? tile + tileY * (w / 8) + tileX : tile + tileY * 32 + tileX;
            }
            t &= 0x3FF;
            uint32_t addr = 0x10000 + t * 32;
            int idx;
            if (color256) {
                idx = vram[(addr + (ty & 7) * 8 + (tx & 7)) % 0x18000];
            } else {
                idx = (vram[(addr + (ty & 7) * 4 + (tx & 7) / 2) % 0x18000] >> ((tx & 1) * 4)) & 0xF;
            }
            if (!idx) continue;
            ObjPixel& o = out[sx];
            if (mode == 2) { o.window = true; continue; }
            if (o.opaque && o.priority <= priority) continue;
            int p = color256 ? 0x200 + idx * 2 : 0x200 + (palBank * 16 + idx) * 2;
            o.color = uint16_t(pal[p] | pal[p + 1] << 8);
            o.priority = uint8_t(priority);
            o.opaque = true;
            o.semiTransparent = mode == 1;
        }
    }
}

void Ppu::renderLine(int line) {
    uint32_t* dst = &back_[line * 240];
    uint16_t dispcnt = io16(0);
    if (dispcnt & 0x80) {  // forced blank
        for (int x = 0; x < 240; ++x) dst[x] = 0xFFFFFFFF;
        return;
    }
    int mode = dispcnt & 7;
    const uint8_t* pal = gba_.palette();

    // Mosaic: backgrounds with BGxCNT bit 6 set repeat the top-left pixel of each block.
    uint16_t mosaic = io16(0x4C);
    int mosH = (mosaic & 0xF) + 1, mosV = ((mosaic >> 4) & 0xF) + 1;
    if (line % mosV == 0) {
        for (int a = 0; a < 2; ++a) { mosRefX_[a] = refX_[a]; mosRefY_[a] = refY_[a]; }
    }

    static Layer layers[4];
    bool bgOn[4] = {false, false, false, false};
    for (int bg = 0; bg < 4; ++bg) {
        if (!(dispcnt & (0x100 << bg))) continue;
        bool mos = io16(0x08 + bg * 2) & 0x40;
        int textLine = mos ? line - line % mosV : line;
        int a = bg >= 2 ? bg - 2 : 0;
        int32_t fx = mos ? mosRefX_[a] : refX_[a], fy = mos ? mosRefY_[a] : refY_[a];
        switch (mode) {
            case 0: bgOn[bg] = true; renderTextBg(bg, textLine, layers[bg]); break;
            case 1:
                if (bg < 2) { bgOn[bg] = true; renderTextBg(bg, textLine, layers[bg]); }
                else if (bg == 2) { bgOn[bg] = true; renderAffineBg(bg, layers[bg], fx, fy); }
                break;
            case 2:
                if (bg >= 2) { bgOn[bg] = true; renderAffineBg(bg, layers[bg], fx, fy); }
                break;
            case 3: case 4: case 5:
                if (bg == 2) { bgOn[bg] = true; renderBitmap(mode, layers[bg], fx, fy); }
                break;
            default: break;
        }
        if (bgOn[bg] && mos) mosaicH(layers[bg], mosH);
    }
    static ObjPixel obj[240];
    bool objOn = dispcnt & 0x1000;
    if (objOn || (dispcnt & 0x8000)) renderObjects(line, obj);
    else for (int x = 0; x < 240; ++x) obj[x] = {0, 4, false, false, false};

    // Sort enabled backgrounds by priority (ties: lower number first).
    int order[4], count = 0;
    for (int p = 0; p < 4; ++p)
        for (int bg = 0; bg < 4; ++bg)
            if (bgOn[bg] && (io16(0x08 + bg * 2) & 3) == p) order[count++] = bg;

    bool win0 = dispcnt & 0x2000, win1 = dispcnt & 0x4000, winObj = dispcnt & 0x8000;
    bool anyWindow = win0 || win1 || winObj;
    auto inside = [&](int win, int x) {
        uint16_t h = io16(0x40 + win * 2), v = io16(0x44 + win * 2);
        int x1 = h >> 8, x2 = h & 0xFF, y1 = v >> 8, y2 = v & 0xFF;
        bool inX = x1 <= x2 ? (x >= x1 && x < x2) : (x >= x1 || x < x2);
        bool inY = y1 <= y2 ? (line >= y1 && line < y2) : (line >= y1 || line < y2);
        return inX && inY;
    };
    uint16_t winin = io16(0x48), winout = io16(0x4A);
    uint16_t bldcnt = io16(0x50), bldalpha = io16(0x52);
    int effect = (bldcnt >> 6) & 3;
    int eva = std::min(16, bldalpha & 0x1F), evb = std::min(16, (bldalpha >> 8) & 0x1F);
    int evy = std::min(16, io16(0x54) & 0x1F);
    uint16_t backdrop = uint16_t(pal[0] | pal[1] << 8);

    for (int x = 0; x < 240; ++x) {
        uint8_t mask = 0x3F;  // layers + effects allowed here
        if (anyWindow) {
            if (win0 && inside(0, x)) mask = winin & 0x3F;
            else if (win1 && inside(1, x)) mask = (winin >> 8) & 0x3F;
            else if (winObj && obj[x].window) mask = (winout >> 8) & 0x3F;
            else mask = winout & 0x3F;
        }
        // Find the top two layers. Layer ids: 0-3 BG, 4 OBJ, 5 backdrop.
        int topId = 5, botId = 5;
        uint16_t topColor = backdrop, botColor = backdrop;
        bool objUsable = objOn && obj[x].opaque && (mask & 0x10);
        int found = 0;
        auto consider = [&](int id, uint16_t color) {
            if (found == 0) { topId = id; topColor = color; }
            else if (found == 1) { botId = id; botColor = color; }
            ++found;
        };
        // Walk priorities 0..3; at equal priority sprites are in front of backgrounds.
        for (int p = 0, i = 0; p < 4 && found < 2; ++p) {
            if (objUsable && obj[x].priority == p) consider(4, obj[x].color);
            for (; i < count && (io16(0x08 + order[i] * 2) & 3) == p && found < 2; ++i) {
                int bg = order[i];
                if ((mask & (1 << bg)) && layers[bg].opaque[x]) consider(bg, layers[bg].color[x]);
            }
        }
        uint16_t out = topColor;
        bool topIsSemiObj = topId == 4 && obj[x].semiTransparent;
        bool secondTarget = bldcnt & (0x100 << botId);
        auto blendAlpha = [&](uint16_t a, uint16_t b) {
            int r = std::min(31, ((a & 31) * eva + (b & 31) * evb) >> 4);
            int g = std::min(31, (((a >> 5) & 31) * eva + ((b >> 5) & 31) * evb) >> 4);
            int bl = std::min(31, (((a >> 10) & 31) * eva + ((b >> 10) & 31) * evb) >> 4);
            return uint16_t(r | g << 5 | bl << 10);
        };
        if (topIsSemiObj && secondTarget) {
            out = blendAlpha(topColor, botColor);
        } else if ((mask & 0x20) && (bldcnt & (1 << topId))) {
            if (effect == 1 && secondTarget) {
                out = blendAlpha(topColor, botColor);
            } else if (effect == 2 || effect == 3) {
                int r = topColor & 31, g = (topColor >> 5) & 31, b = (topColor >> 10) & 31;
                if (effect == 2) { r += ((31 - r) * evy) >> 4; g += ((31 - g) * evy) >> 4; b += ((31 - b) * evy) >> 4; }
                else { r -= (r * evy) >> 4; g -= (g * evy) >> 4; b -= (b * evy) >> 4; }
                out = uint16_t(r | g << 5 | b << 10);
            }
        }
        dst[x] = toArgb(out);
    }
}

}  // namespace emu::gba
