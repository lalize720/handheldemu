// Sharp SM83 CPU. Every memory access costs one M-cycle (4 clocks); internal
// delays are modelled with idle(), so instruction timing comes out naturally.
#include "gb.h"

namespace emu::gb {

namespace {
constexpr uint8_t FZ = 0x80, FN = 0x40, FH = 0x20, FC = 0x10;
}

void Cpu::reset(bool cgb) {
    // Register state right after the boot ROM hands over control.
    if (cgb) { a = 0x11; f = 0x80; b = 0x00; c = 0x00; d = 0xFF; e = 0x56; h = 0x00; l = 0x0D; }
    else { a = 0x01; f = 0xB0; b = 0x00; c = 0x13; d = 0x00; e = 0xD8; h = 0x01; l = 0x4D; }
    sp = 0xFFFE;
    pc = 0x0100;
    ime = halted = stopped = haltBug_ = false;
    eiDelay_ = 0;
}

uint8_t Cpu::read(uint16_t addr) { return gb_.busRead(addr); }
void Cpu::write(uint16_t addr, uint8_t v) { gb_.busWrite(addr, v); }
void Cpu::idle() { gb_.tickMCycle(); }

uint8_t Cpu::fetch() {
    uint8_t v = read(pc);
    if (haltBug_) haltBug_ = false;  // PC fails to increment once
    else ++pc;
    return v;
}
uint16_t Cpu::fetch16() {
    uint8_t lo = fetch();
    uint8_t hi = fetch();
    return uint16_t(hi << 8 | lo);
}
void Cpu::push(uint16_t v) {
    write(--sp, v >> 8);
    write(--sp, v & 0xFF);
}
uint16_t Cpu::pop() {
    uint8_t lo = read(sp++);
    uint8_t hi = read(sp++);
    return uint16_t(hi << 8 | lo);
}

uint8_t Cpu::getR8(int i) {
    switch (i) {
        case 0: return b; case 1: return c; case 2: return d; case 3: return e;
        case 4: return h; case 5: return l; case 6: return read(hl()); default: return a;
    }
}
void Cpu::setR8(int i, uint8_t v) {
    switch (i) {
        case 0: b = v; break; case 1: c = v; break; case 2: d = v; break; case 3: e = v; break;
        case 4: h = v; break; case 5: l = v; break; case 6: write(hl(), v); break; default: a = v; break;
    }
}
uint16_t Cpu::getR16(int i) {
    switch (i) { case 0: return bc(); case 1: return de(); case 2: return hl(); default: return sp; }
}
void Cpu::setR16(int i, uint16_t v) {
    switch (i) { case 0: setBc(v); break; case 1: setDe(v); break; case 2: setHl(v); break; default: sp = v; break; }
}
bool Cpu::cond(int cc) const {
    switch (cc) {
        case 0: return !(f & FZ); case 1: return f & FZ; case 2: return !(f & FC); default: return f & FC;
    }
}

void Cpu::alu(int op, uint8_t v) {
    int carry = (f & FC) ? 1 : 0;
    switch (op) {
        case 0: case 1: {  // ADD / ADC
            int cin = op == 1 ? carry : 0;
            int r = a + v + cin;
            f = ((r & 0xFF) == 0 ? FZ : 0) | (((a & 0xF) + (v & 0xF) + cin) > 0xF ? FH : 0) | (r > 0xFF ? FC : 0);
            a = uint8_t(r);
            break;
        }
        case 2: case 3: case 7: {  // SUB / SBC / CP
            int cin = op == 3 ? carry : 0;
            int r = a - v - cin;
            f = ((r & 0xFF) == 0 ? FZ : 0) | FN | (((a & 0xF) - (v & 0xF) - cin) < 0 ? FH : 0) | (r < 0 ? FC : 0);
            if (op != 7) a = uint8_t(r);
            break;
        }
        case 4: a &= v; f = (a ? 0 : FZ) | FH; break;
        case 5: a ^= v; f = a ? 0 : FZ; break;
        case 6: a |= v; f = a ? 0 : FZ; break;
    }
}

bool Cpu::serviceInterrupts() {
    uint8_t pending = gb_.pendingInterrupts();
    if (!pending) return false;
    halted = false;
    if (!ime) return false;
    ime = false;
    idle();
    idle();
    // The high byte push can overwrite IE and cancel the dispatch.
    write(--sp, pc >> 8);
    pending = gb_.pendingInterrupts();
    write(--sp, pc & 0xFF);
    if (!pending) { pc = 0; idle(); return true; }
    int bit = 0;
    while (!(pending & (1 << bit))) ++bit;
    gb_.clearInterrupt(bit);
    pc = uint16_t(0x40 + bit * 8);
    idle();
    return true;
}

void Cpu::step() {
    if (serviceInterrupts()) return;
    if (halted) { idle(); return; }
    if (eiDelay_ && --eiDelay_ == 0) ime = true;
    execute(fetch());
}

void Cpu::execute(uint8_t op) {
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;

    if (x == 1) {
        if (op == 0x76) {  // HALT
            if (!ime && gb_.pendingInterrupts()) haltBug_ = true;
            else halted = true;
            return;
        }
        setR8(y, getR8(z));
        return;
    }
    if (x == 2) { alu(y, getR8(z)); return; }

    switch (op) {
        case 0x00: return;  // NOP
        case 0x10:          // STOP
            fetch();
            if (gb_.trySpeedSwitch()) return;
            stopped = true;
            halted = true;  // approximation: wake on next interrupt
            return;
        case 0x08: {  // LD (nn),SP
            uint16_t addr = fetch16();
            write(addr, sp & 0xFF);
            write(uint16_t(addr + 1), sp >> 8);
            return;
        }
        case 0x18: { int8_t off = int8_t(fetch()); idle(); pc = uint16_t(pc + off); return; }
        case 0x20: case 0x28: case 0x30: case 0x38: {
            int8_t off = int8_t(fetch());
            if (cond(y - 4)) { idle(); pc = uint16_t(pc + off); }
            return;
        }
        case 0x01: case 0x11: case 0x21: case 0x31: setR16(y >> 1, fetch16()); return;
        case 0x09: case 0x19: case 0x29: case 0x39: {
            uint16_t v = getR16(y >> 1);
            uint32_t r = hl() + v;
            f = (f & FZ) | (((hl() & 0xFFF) + (v & 0xFFF)) > 0xFFF ? FH : 0) | (r > 0xFFFF ? FC : 0);
            setHl(uint16_t(r));
            idle();
            return;
        }
        case 0x02: write(bc(), a); return;
        case 0x12: write(de(), a); return;
        case 0x22: write(hl(), a); setHl(hl() + 1); return;
        case 0x32: write(hl(), a); setHl(hl() - 1); return;
        case 0x0A: a = read(bc()); return;
        case 0x1A: a = read(de()); return;
        case 0x2A: a = read(hl()); setHl(hl() + 1); return;
        case 0x3A: a = read(hl()); setHl(hl() - 1); return;
        case 0x03: case 0x13: case 0x23: case 0x33: setR16(y >> 1, getR16(y >> 1) + 1); idle(); return;
        case 0x0B: case 0x1B: case 0x2B: case 0x3B: setR16(y >> 1, getR16(y >> 1) - 1); idle(); return;
        case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
            uint8_t v = getR8(y) + 1;
            f = (f & FC) | (v == 0 ? FZ : 0) | ((v & 0xF) == 0 ? FH : 0);
            setR8(y, v);
            return;
        }
        case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
            uint8_t v = getR8(y) - 1;
            f = (f & FC) | FN | (v == 0 ? FZ : 0) | ((v & 0xF) == 0xF ? FH : 0);
            setR8(y, v);
            return;
        }
        case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E:
            setR8(y, fetch());
            return;
        case 0x07: { int cbit = a >> 7; a = uint8_t(a << 1 | cbit); f = cbit ? FC : 0; return; }        // RLCA
        case 0x0F: { int cbit = a & 1; a = uint8_t(a >> 1 | cbit << 7); f = cbit ? FC : 0; return; }      // RRCA
        case 0x17: { int cbit = a >> 7; a = uint8_t(a << 1 | ((f & FC) ? 1 : 0)); f = cbit ? FC : 0; return; }  // RLA
        case 0x1F: { int cbit = a & 1; a = uint8_t(a >> 1 | ((f & FC) ? 0x80 : 0)); f = cbit ? FC : 0; return; }  // RRA
        case 0x27: {  // DAA
            int v = a;
            if (!(f & FN)) {
                if ((f & FC) || v > 0x99) { v += 0x60; f |= FC; }
                if ((f & FH) || (v & 0x0F) > 0x09) v += 0x06;
            } else {
                if (f & FC) v -= 0x60;
                if (f & FH) v -= 0x06;
            }
            a = uint8_t(v);
            f = (f & (FN | FC)) | (a == 0 ? FZ : 0);
            return;
        }
        case 0x2F: a = ~a; f |= FN | FH; return;            // CPL
        case 0x37: f = (f & FZ) | FC; return;               // SCF
        case 0x3F: f = (f & FZ) | ((f & FC) ? 0 : FC); return;  // CCF

        case 0xC0: case 0xC8: case 0xD0: case 0xD8:  // RET cc
            idle();
            if (cond(y)) { pc = pop(); idle(); }
            return;
        case 0xC9: pc = pop(); idle(); return;
        case 0xD9: pc = pop(); idle(); ime = true; return;  // RETI
        case 0xC1: case 0xD1: case 0xE1: { uint16_t v = pop(); setR16(y >> 1, v); return; }
        case 0xF1: setAf(pop()); return;
        case 0xC5: case 0xD5: case 0xE5: idle(); push(getR16(y >> 1)); return;
        case 0xF5: idle(); push(af()); return;
        case 0xC2: case 0xCA: case 0xD2: case 0xDA: {
            uint16_t addr = fetch16();
            if (cond(y)) { idle(); pc = addr; }
            return;
        }
        case 0xC3: { uint16_t addr = fetch16(); idle(); pc = addr; return; }
        case 0xE9: pc = hl(); return;
        case 0xC4: case 0xCC: case 0xD4: case 0xDC: {
            uint16_t addr = fetch16();
            if (cond(y)) { idle(); push(pc); pc = addr; }
            return;
        }
        case 0xCD: { uint16_t addr = fetch16(); idle(); push(pc); pc = addr; return; }
        case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
            idle(); push(pc); pc = uint16_t(y * 8); return;
        case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
            alu(y, fetch()); return;
        case 0xCB: executeCb(); return;
        case 0xE0: write(uint16_t(0xFF00 + fetch()), a); return;
        case 0xF0: a = read(uint16_t(0xFF00 + fetch())); return;
        case 0xE2: write(uint16_t(0xFF00 + c), a); return;
        case 0xF2: a = read(uint16_t(0xFF00 + c)); return;
        case 0xEA: write(fetch16(), a); return;
        case 0xFA: a = read(fetch16()); return;
        case 0xE8: case 0xF8: {  // ADD SP,e / LD HL,SP+e
            int8_t off = int8_t(fetch());
            uint16_t r = uint16_t(sp + off);
            uint8_t u = uint8_t(off);
            f = (((sp & 0xF) + (u & 0xF)) > 0xF ? FH : 0) | (((sp & 0xFF) + u) > 0xFF ? FC : 0);
            idle();
            if (op == 0xE8) { idle(); sp = r; } else setHl(r);
            return;
        }
        case 0xF9: sp = hl(); idle(); return;
        case 0xF3: ime = false; eiDelay_ = 0; return;  // DI
        case 0xFB: if (!ime && !eiDelay_) eiDelay_ = 1; return;  // EI (takes effect after next instr)
        default:
            // Illegal opcode: real hardware locks up.
            halted = true;
            ime = false;
            return;
    }
}

void Cpu::executeCb() {
    uint8_t op = fetch();
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    uint8_t v = getR8(z);
    if (x == 1) {  // BIT
        f = (f & FC) | FH | ((v & (1 << y)) ? 0 : FZ);
        return;
    }
    if (x == 2) { setR8(z, v & ~(1 << y)); return; }
    if (x == 3) { setR8(z, v | (1 << y)); return; }
    uint8_t r = 0;
    int cbit = 0;
    switch (y) {
        case 0: cbit = v >> 7; r = uint8_t(v << 1 | cbit); break;                     // RLC
        case 1: cbit = v & 1; r = uint8_t(v >> 1 | cbit << 7); break;                 // RRC
        case 2: cbit = v >> 7; r = uint8_t(v << 1 | ((f & FC) ? 1 : 0)); break;       // RL
        case 3: cbit = v & 1; r = uint8_t(v >> 1 | ((f & FC) ? 0x80 : 0)); break;     // RR
        case 4: cbit = v >> 7; r = uint8_t(v << 1); break;                            // SLA
        case 5: cbit = v & 1; r = uint8_t((v >> 1) | (v & 0x80)); break;              // SRA
        case 6: cbit = 0; r = uint8_t(v >> 4 | v << 4); break;                        // SWAP
        case 7: cbit = v & 1; r = uint8_t(v >> 1); break;                             // SRL
    }
    f = (r ? 0 : FZ) | (cbit ? FC : 0);
    setR8(z, r);
}

}  // namespace emu::gb
