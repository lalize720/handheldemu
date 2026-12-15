// High-level emulation of the GBA BIOS calls (SWI), so games run without a
// BIOS dump. Behaviour follows the public GBATEK documentation.
#include <cmath>
#include <cstring>

#include "gba.h"

namespace emu::gba {

namespace {
constexpr double kPi = 3.14159265358979323846;

int16_t sinFixed(uint8_t angle) { return int16_t(std::lround(std::sin(angle * 2 * kPi / 256) * 16384)); }
int16_t cosFixed(uint8_t angle) { return int16_t(std::lround(std::cos(angle * 2 * kPi / 256) * 16384)); }
}  // namespace

bool Gba::intrWait(bool discardOld, uint16_t mask) {
    if (!intrWaitActive_) {
        intrWaitActive_ = true;
        if (discardOld) write16(0x03007FF8, uint16_t(read16(0x03007FF8) & ~mask));
    }
    io_[0x208] = 1;  // the BIOS enables IME while waiting
    uint16_t flags = read16(0x03007FF8);
    if (flags & mask) {
        write16(0x03007FF8, uint16_t(flags & ~mask));
        intrWaitActive_ = false;
        return true;
    }
    return false;
}

namespace {
// The BIOS's fixed-point arctangent, with 32-bit wrap-around like the ARM code.
inline int32_t mulw(int32_t a, int32_t b) { return int32_t(uint32_t(a) * uint32_t(b)); }

int32_t biosArcTan(int32_t i, int32_t& a, int32_t& b) {
    a = -(mulw(i, i) >> 14);
    b = (mulw(0xA9, a) >> 14) + 0x390;
    b = (mulw(b, a) >> 14) + 0x91C;
    b = (mulw(b, a) >> 14) + 0xFB6;
    b = (mulw(b, a) >> 14) + 0x16AA;
    b = (mulw(b, a) >> 14) + 0x2081;
    b = (mulw(b, a) >> 14) + 0x3651;
    b = (mulw(b, a) >> 14) + 0xA2F9;
    return mulw(i, b) >> 16;
}

int32_t biosArcTan2(int32_t x, int32_t y, uint32_t& r1) {
    int32_t a = 0, b = 0;
    auto at = [&](int32_t num, int32_t den) {
        int32_t q = den ? int32_t(int64_t(mulw(num, 1 << 14)) / den) : 0;
        int32_t v = biosArcTan(q, a, b);
        r1 = uint32_t(a);
        return v;
    };
    if (!y) return x >= 0 ? 0 : 0x8000;
    if (!x) return y >= 0 ? 0x4000 : 0xC000;
    if (y >= 0) {
        if (x >= 0) {
            if (x >= y) return at(y, x);
        } else if (-x >= y) {
            return at(y, x) + 0x8000;
        }
        return 0x4000 - at(x, y);
    }
    if (x <= 0) {
        if (-x > -y) return at(y, x) + 0x8000;
    } else if (x >= -y) {
        return at(y, x) + 0x10000;
    }
    return 0xC000 - at(x, y);
}
}  // namespace

bool Gba::hleSwi(uint32_t number) {
    uint32_t* r = cpu_.r;
    biosLatch_ = 0xE3A02004;  // what the real BIOS leaves on the bus after a SWI
    switch (number) {
        case 0x00: {  // SoftReset
            bool toRam = read8(0x03007FFA) != 0;
            for (uint32_t a = 0x03007E00; a < 0x03008000; a += 4) write32(a, 0);
            cpu_.reset(true);
            cpu_.r[15] = toRam ? 0x02000000 : 0x08000000;
            cpu_.branched_ = true;
            return true;
        }
        case 0x01: {  // RegisterRamReset
            uint32_t f = r[0];
            if (f & 0x01) ewram_.fill(0);
            if (f & 0x02) std::fill(iwram_.begin(), iwram_.begin() + 0x7E00, 0);
            if (f & 0x04) pal_.fill(0);
            if (f & 0x08) vram_.fill(0);
            if (f & 0x10) oam_.fill(0);
            if (f & 0x20) std::fill(io_.begin() + 0x120, io_.begin() + 0x160, 0);
            if (f & 0x40) for (uint32_t o = 0x60; o < 0xA8; ++o) writeIo8(o, 0);
            if (f & 0x80) {
                std::fill(io_.begin(), io_.begin() + 0x60, 0);
                std::fill(io_.begin() + 0xB0, io_.begin() + 0x120, 0);
                std::fill(io_.begin() + 0x200, io_.begin() + 0x20C, 0);
                writeIo16(0x20, 0x100); writeIo16(0x26, 0x100); writeIo16(0x30, 0x100); writeIo16(0x36, 0x100);
            }
            writeIo16(0x000, 0x0080);  // forced blank
            return true;
        }
        case 0x02:  // Halt
            cpu_.halted = true;
            return true;
        case 0x03:  // Stop (treated as Halt)
            cpu_.halted = true;
            return true;
        case 0x04:  // IntrWait
            return intrWait(r[0] != 0, uint16_t(r[1]));
        case 0x05:  // VBlankIntrWait
            return intrWait(true, 1);
        case 0x06:
        case 0x07: {  // Div / DivArm
            int32_t num = int32_t(number == 6 ? r[0] : r[1]), den = int32_t(number == 6 ? r[1] : r[0]);
            if (den == 0) {  // real hardware loops forever; return something sane
                r[0] = num < 0 ? 0xFFFFFFFF : 1;
                r[1] = uint32_t(num);
                r[3] = 1;
                return true;
            }
            if (num == INT32_MIN && den == -1) { r[0] = uint32_t(INT32_MIN); r[1] = 0; r[3] = uint32_t(INT32_MIN); return true; }
            int32_t q = num / den;
            r[0] = uint32_t(q);
            r[1] = uint32_t(num % den);
            r[3] = uint32_t(q < 0 ? -q : q);
            return true;
        }
        case 0x08: {  // Sqrt
            uint32_t v = r[0], res = 0, bit = 1u << 30;
            while (bit > v) bit >>= 2;
            while (bit) {
                if (v >= res + bit) { v -= res + bit; res = (res >> 1) + bit; }
                else res >>= 1;
                bit >>= 2;
            }
            r[0] = res;
            return true;
        }
        case 0x09: {  // ArcTan: r0 = result, r1/r3 hold the BIOS's intermediate values
            int32_t a = 0, b = 0;
            r[0] = uint32_t(biosArcTan(int32_t(r[0]), a, b));
            r[1] = uint32_t(a);
            r[3] = uint32_t(b);
            return true;
        }
        case 0x0A: {  // ArcTan2
            int32_t x = int32_t(r[0]), y = int32_t(r[1]);
            r[0] = uint16_t(biosArcTan2(x, y, r[1]));
            r[3] = 0x170;
            return true;
        }
        case 0x0B: {  // CpuSet
            uint32_t src = r[0], dst = r[1], ctl = r[2];
            uint32_t count = ctl & 0x1FFFFF;
            bool fill = ctl & (1 << 24), word = ctl & (1 << 26);
            if (word) {
                src &= ~3u; dst &= ~3u;
                uint32_t v = read32(src);
                for (uint32_t i = 0; i < count; ++i) {
                    if (!fill) v = read32(src + i * 4);
                    write32(dst + i * 4, v);
                }
            } else {
                src &= ~1u; dst &= ~1u;
                uint16_t v = read16(src);
                for (uint32_t i = 0; i < count; ++i) {
                    if (!fill) v = read16(src + i * 2);
                    write16(dst + i * 2, v);
                }
            }
            return true;
        }
        case 0x0C: {  // CpuFastSet
            uint32_t src = r[0] & ~3u, dst = r[1] & ~3u, ctl = r[2];
            uint32_t count = ((ctl & 0x1FFFFF) + 7) & ~7u;
            bool fill = ctl & (1 << 24);
            uint32_t v = read32(src);
            for (uint32_t i = 0; i < count; ++i) {
                if (!fill) v = read32(src + i * 4);
                write32(dst + i * 4, v);
            }
            return true;
        }
        case 0x0D:  // GetBiosChecksum
            r[0] = 0xBAAE187F;
            return true;
        case 0x0E: {  // BgAffineSet
            uint32_t src = r[0], dst = r[1];
            for (uint32_t n = 0; n < r[2]; ++n, src += 20, dst += 16) {
                int32_t ox = int32_t(read32(src)), oy = int32_t(read32(src + 4));
                int16_t dx = int16_t(read16(src + 8)), dy = int16_t(read16(src + 10));
                int16_t sx = int16_t(read16(src + 12)), sy = int16_t(read16(src + 14));
                uint8_t angle = uint8_t(read16(src + 16) >> 8);
                int32_t s = sinFixed(angle), c = cosFixed(angle);
                int16_t pa = int16_t((sx * c) >> 14), pb = int16_t(-(sx * s) >> 14);
                int16_t pc = int16_t((sy * s) >> 14), pd = int16_t((sy * c) >> 14);
                write16(dst, uint16_t(pa));
                write16(dst + 2, uint16_t(pb));
                write16(dst + 4, uint16_t(pc));
                write16(dst + 6, uint16_t(pd));
                write32(dst + 8, uint32_t(ox - (pa * dx + pb * dy)));
                write32(dst + 12, uint32_t(oy - (pc * dx + pd * dy)));
            }
            return true;
        }
        case 0x0F: {  // ObjAffineSet
            uint32_t src = r[0], dst = r[1], stride = r[3];
            for (uint32_t n = 0; n < r[2]; ++n, src += 8) {
                int16_t sx = int16_t(read16(src)), sy = int16_t(read16(src + 2));
                uint8_t angle = uint8_t(read16(src + 4) >> 8);
                int32_t s = sinFixed(angle), c = cosFixed(angle);
                write16(dst, uint16_t((sx * c) >> 14)); dst += stride;
                write16(dst, uint16_t(-(sx * s) >> 14)); dst += stride;
                write16(dst, uint16_t((sy * s) >> 14)); dst += stride;
                write16(dst, uint16_t((sy * c) >> 14)); dst += stride;
            }
            return true;
        }
        case 0x10: {  // BitUnPack
            uint32_t src = r[0], dst = r[1], info = r[2];
            uint16_t len = read16(info);
            int srcBits = read8(info + 2), dstBits = read8(info + 3);
            uint32_t offset = read32(info + 4);
            bool zeroToo = offset & 0x80000000u;
            offset &= 0x7FFFFFFF;
            if (srcBits == 0 || dstBits == 0) return true;
            uint32_t out = 0;
            int outBits = 0;
            for (uint32_t i = 0; i < len; ++i) {
                uint8_t byte = read8(src + i);
                for (int b = 0; b < 8; b += srcBits) {
                    uint32_t v = (byte >> b) & ((1u << srcBits) - 1);
                    if (v || zeroToo) v += offset;
                    out |= (v & ((dstBits == 32) ? 0xFFFFFFFFu : ((1u << dstBits) - 1))) << outBits;
                    outBits += dstBits;
                    if (outBits >= 32) { write32(dst, out); dst += 4; out = 0; outBits = 0; }
                }
            }
            return true;
        }
        case 0x11:
        case 0x12: {  // LZ77UnCompWram / LZ77UnCompVram
            uint32_t src = r[0], dst = r[1];
            uint32_t header = read32(src);
            src += 4;
            uint32_t size = header >> 8;
            bool vram16 = number == 0x12;
            std::vector<uint8_t> out;
            out.reserve(size);
            while (out.size() < size) {
                uint8_t flags = read8(src++);
                for (int b = 7; b >= 0 && out.size() < size; --b) {
                    if (flags & (1 << b)) {
                        uint8_t b1 = read8(src++), b2 = read8(src++);
                        int len = (b1 >> 4) + 3;
                        int disp = ((b1 & 0xF) << 8 | b2) + 1;
                        for (int i = 0; i < len && out.size() < size; ++i)
                            out.push_back(out.size() >= size_t(disp) ? out[out.size() - disp] : 0);
                    } else {
                        out.push_back(read8(src++));
                    }
                }
            }
            if (vram16) {
                for (size_t i = 0; i + 1 < out.size(); i += 2) write16(dst + uint32_t(i), uint16_t(out[i] | out[i + 1] << 8));
            } else {
                for (size_t i = 0; i < out.size(); ++i) write8(dst + uint32_t(i), out[i]);
            }
            return true;
        }
        case 0x13: {  // HuffUnComp
            uint32_t src = r[0], dst = r[1];
            uint32_t header = read32(src);
            int bits = header & 0xF;
            uint32_t size = header >> 8;
            uint32_t treeSize = (read8(src + 4) + 1) * 2;
            uint32_t treeRoot = src + 5;
            uint32_t data = src + 4 + treeSize;
            uint32_t out = 0;
            int outBits = 0;
            uint32_t written = 0;
            uint32_t node = treeRoot;
            uint8_t nodeVal = read8(node);
            while (written < size) {
                uint32_t word = read32(data);
                data += 4;
                for (int b = 31; b >= 0 && written < size; --b) {
                    int bit = (word >> b) & 1;
                    uint32_t next = (node & ~1u) + ((nodeVal & 0x3F) + 1) * 2 + bit;
                    bool leaf = nodeVal & (bit ? 0x40 : 0x80);
                    node = next;
                    nodeVal = read8(node);
                    if (leaf) {
                        out |= uint32_t(nodeVal) << outBits;
                        outBits += bits;
                        node = treeRoot;
                        nodeVal = read8(node);
                        if (outBits == 32) { write32(dst, out); dst += 4; written += 4; out = 0; outBits = 0; }
                    }
                }
            }
            return true;
        }
        case 0x14:
        case 0x15: {  // RLUnCompWram / RLUnCompVram
            uint32_t src = r[0], dst = r[1];
            uint32_t size = read32(src) >> 8;
            src += 4;
            std::vector<uint8_t> out;
            while (out.size() < size) {
                uint8_t flag = read8(src++);
                if (flag & 0x80) {
                    int len = (flag & 0x7F) + 3;
                    uint8_t v = read8(src++);
                    for (int i = 0; i < len; ++i) out.push_back(v);
                } else {
                    int len = (flag & 0x7F) + 1;
                    for (int i = 0; i < len; ++i) out.push_back(read8(src++));
                }
            }
            out.resize(size);
            if (number == 0x15) {
                for (size_t i = 0; i + 1 < out.size(); i += 2) write16(dst + uint32_t(i), uint16_t(out[i] | out[i + 1] << 8));
            } else {
                for (size_t i = 0; i < out.size(); ++i) write8(dst + uint32_t(i), out[i]);
            }
            return true;
        }
        case 0x16:
        case 0x17:
        case 0x18: {  // Diff8bitUnFilterWram / Diff8bitUnFilterVram / Diff16bitUnFilter
            uint32_t src = r[0], dst = r[1];
            uint32_t size = read32(src) >> 8;
            src += 4;
            if (number == 0x18) {
                uint16_t acc = 0;
                for (uint32_t i = 0; i < size; i += 2) { acc = uint16_t(acc + read16(src + i)); write16(dst + i, acc); }
            } else {
                uint8_t acc = 0;
                std::vector<uint8_t> out;
                for (uint32_t i = 0; i < size; ++i) { acc = uint8_t(acc + read8(src + i)); out.push_back(acc); }
                if (number == 0x17) {
                    for (size_t i = 0; i + 1 < out.size(); i += 2) write16(dst + uint32_t(i), uint16_t(out[i] | out[i + 1] << 8));
                } else {
                    for (size_t i = 0; i < out.size(); ++i) write8(dst + uint32_t(i), out[i]);
                }
            }
            return true;
        }
        case 0x19:  // SoundBias
            writeIo16(0x88, uint16_t((readIo16(0x88) & ~0x3FF) | (r[0] ? 0x200 : 0)));
            return true;
        case 0x1F: {  // MidiKey2Freq
            double freq = double(read32(r[0] + 4)) / std::pow(2.0, (180.0 - double(r[1]) - double(r[2]) / 256.0) / 12.0);
            r[0] = uint32_t(freq);
            return true;
        }
        case 0x25:  // MultiBoot: not supported
            r[0] = 1;
            return true;
        default:
            // Sound driver calls (0x1A-0x1E, 0x28-0x2A) and the rest do nothing.
            return true;
    }
}

}  // namespace emu::gba
