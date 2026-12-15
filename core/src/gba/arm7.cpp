// ARM7TDMI interpreter: ARM (32-bit) and Thumb (16-bit) instruction sets.
#include "gba.h"

namespace emu::gba {

namespace {
constexpr uint32_t FN = 1u << 31, FZ = 1u << 30, FC = 1u << 29, FV = 1u << 28;
constexpr uint32_t kModeUsr = 0x10, kModeFiq = 0x11, kModeIrq = 0x12, kModeSvc = 0x13, kModeAbt = 0x17,
                   kModeUnd = 0x1B, kModeSys = 0x1F;

inline uint32_t ror(uint32_t v, unsigned n) {
    n &= 31;
    return n ? (v >> n) | (v << (32 - n)) : v;
}
}  // namespace

// ------------------------------------------------------------------ state

void Arm7::reset(bool skipBios) {
    for (auto& x : r) x = 0;
    for (int i = 0; i < 6; ++i) bankR13_[i] = bankR14_[i] = bankSpsr_[i] = 0;
    for (int i = 0; i < 5; ++i) fiqR8_[i] = usrR8_[i] = 0;
    halted = false;
    branched_ = false;
    if (skipBios) {
        // State the real BIOS leaves behind before jumping to the cartridge.
        cpsr = kModeSvc | 0xC0;
        r[13] = 0x03007FE0;
        switchMode(kModeIrq);
        r[13] = 0x03007FA0;
        switchMode(kModeSys);
        cpsr = kModeSys;
        r[13] = 0x03007F00;
        r[15] = 0x08000000;
    } else {
        cpsr = kModeSvc | 0xC0;
        r[15] = 0;
    }
}

int Arm7::bankIndex(uint32_t mode) {
    switch (mode) {
        case kModeFiq: return 1;
        case kModeIrq: return 2;
        case kModeSvc: return 3;
        case kModeAbt: return 4;
        case kModeUnd: return 5;
        default: return 0;
    }
}

void Arm7::switchMode(uint32_t newMode) {
    uint32_t oldMode = cpsr & 0x1F;
    int oldBank = bankIndex(oldMode), newBank = bankIndex(newMode);
    if (oldBank != newBank) {
        bankR13_[oldBank] = r[13];
        bankR14_[oldBank] = r[14];
        r[13] = bankR13_[newBank];
        r[14] = bankR14_[newBank];
        if (oldMode == kModeFiq) {
            for (int i = 0; i < 5; ++i) { fiqR8_[i] = r[8 + i]; r[8 + i] = usrR8_[i]; }
        } else if (newMode == kModeFiq) {
            for (int i = 0; i < 5; ++i) { usrR8_[i] = r[8 + i]; r[8 + i] = fiqR8_[i]; }
        }
    }
    cpsr = (cpsr & ~0x1Fu) | newMode;
}

void Arm7::setCpsr(uint32_t v) {
    switchMode(v & 0x1F);
    cpsr = v;
}

uint32_t Arm7::spsr() const {
    int b = bankIndex(cpsr & 0x1F);
    return b ? bankSpsr_[b] : cpsr;
}

void Arm7::setSpsr(uint32_t v) {
    int b = bankIndex(cpsr & 0x1F);
    if (b) bankSpsr_[b] = v;
}

bool Arm7::condition(uint32_t cond) const {
    bool n = cpsr & FN, z = cpsr & FZ, c = cpsr & FC, v = cpsr & FV;
    switch (cond) {
        case 0x0: return z;
        case 0x1: return !z;
        case 0x2: return c;
        case 0x3: return !c;
        case 0x4: return n;
        case 0x5: return !n;
        case 0x6: return v;
        case 0x7: return !v;
        case 0x8: return c && !z;
        case 0x9: return !c || z;
        case 0xA: return n == v;
        case 0xB: return n != v;
        case 0xC: return !z && n == v;
        case 0xD: return z || n != v;
        case 0xE: return true;
        default: return false;
    }
}

void Arm7::exception(uint32_t vector, uint32_t mode, uint32_t returnAddr) {
    uint32_t old = cpsr;
    switchMode(mode);
    setSpsr(old);
    r[14] = returnAddr;
    cpsr = (cpsr & ~0x20u) | 0x80;  // ARM state, IRQs off
    r[15] = vector;
    branched_ = true;
}

void Arm7::writeReg(int rd, uint32_t v) {
    if (rd == 15) {
        r[15] = thumb() ? (v & ~1u) : (v & ~3u);
        branched_ = true;
    } else {
        r[rd] = v;
    }
}

// ------------------------------------------------------------------ ALU helpers

void Arm7::setFlagsNZ(uint32_t res) {
    cpsr = (cpsr & ~(FN | FZ)) | (res & FN) | (res == 0 ? FZ : 0);
}

uint32_t Arm7::add(uint32_t a, uint32_t b, uint32_t carry, bool setFlags) {
    uint64_t wide = uint64_t(a) + b + carry;
    uint32_t res = uint32_t(wide);
    if (setFlags) {
        setFlagsNZ(res);
        cpsr = (cpsr & ~(FC | FV)) | ((wide >> 32) ? FC : 0) | ((~(a ^ b) & (a ^ res) & 0x80000000u) ? FV : 0);
    }
    return res;
}

uint32_t Arm7::sub(uint32_t a, uint32_t b, uint32_t carry, bool setFlags) { return add(a, ~b, carry, setFlags); }

uint32_t Arm7::shift(int type, uint32_t value, uint32_t amount, bool& carry, bool immediate) {
    switch (type) {
        case 0:  // LSL
            if (amount == 0) return value;
            if (amount < 32) { carry = (value >> (32 - amount)) & 1; return value << amount; }
            carry = amount == 32 ? (value & 1) : false;
            return 0;
        case 1:  // LSR
            if (immediate && amount == 0) amount = 32;
            if (amount == 0) return value;
            if (amount < 32) { carry = (value >> (amount - 1)) & 1; return value >> amount; }
            carry = amount == 32 ? (value >> 31) : false;
            return 0;
        case 2:  // ASR
            if (immediate && amount == 0) amount = 32;
            if (amount == 0) return value;
            if (amount < 32) { carry = (value >> (amount - 1)) & 1; return uint32_t(int32_t(value) >> amount); }
            carry = value >> 31;
            return carry ? 0xFFFFFFFFu : 0;
        default:  // ROR / RRX
            if (immediate && amount == 0) {
                bool out = value & 1;
                value = (carry ? 0x80000000u : 0) | (value >> 1);
                carry = out;
                return value;
            }
            if (amount == 0) return value;
            amount &= 31;
            if (amount == 0) { carry = value >> 31; return value; }
            carry = (value >> (amount - 1)) & 1;
            return ror(value, amount);
    }
}

int Arm7::multiplyCycles(uint32_t rs, bool signedOp) const {
    uint32_t v = rs;
    if (signedOp && (v >> 31)) v = ~v;
    if ((v >> 8) == 0) return 1;
    if ((v >> 16) == 0) return 2;
    if ((v >> 24) == 0) return 3;
    return 4;
}

// ------------------------------------------------------------------ main loop

int Arm7::step() {
    cycles_ = 0;
    bus_.busCycles = 0;
    if (bus_.interruptRaised()) halted = false;  // any enabled IRQ wakes from Halt
    if (bus_.irqPending() && !(cpsr & 0x80)) {
        // r[15] holds the next instruction; LR_irq = next + 4 (SUBS PC, LR, #4 returns).
        exception(0x18, kModeIrq, r[15] + 4);
        branched_ = false;
        bus_.branchRefill(r[15], 4);
        return 1 + bus_.busCycles;
    }
    if (halted) return 0;

    branched_ = false;
    uint32_t addr = r[15];
    const uint32_t size = thumb() ? 2 : 4;
    // An opcode captured before the executing instruction overwrote it (see codeWrite).
    bool useStale = staleCount_ > 0 && staleBase_ == addr;
    uint32_t stale = staleOps_[0];
    if (useStale) {
        staleOps_[0] = staleOps_[1];
        staleBase_ += size;
        --staleCount_;
    } else {
        staleCount_ = 0;
    }
    guardLo_ = addr + size;
    guardHi_ = addr + 3 * size;
    guardArmed_ = true;
    if (thumb()) {
        uint16_t op = bus_.fetch16(addr);
        if (useStale) op = uint16_t(stale);
        pipelineOp_ = op | uint32_t(op) << 16;
        r[15] = addr + 4;
        executeThumb(op);
        if (!branched_) r[15] = addr + 2;
    } else {
        uint32_t op = bus_.fetch32(addr);
        if (useStale) op = stale;
        pipelineOp_ = op;
        r[15] = addr + 8;
        if (condition(op >> 28)) executeArm(op);
        if (!branched_) r[15] = addr + 4;
    }
    guardArmed_ = false;
    // A code fetch after internal cycles is non-sequential.
    if (cycles_ > 0) bus_.dataSinceFetch_ = true;
    if (branched_) {
        bus_.branchRefill(r[15], thumb() ? 2 : 4);
        staleCount_ = 0;
    }
    return cycles_ + bus_.busCycles;
}

void Arm7::captureStale() {
    // Read the prefetched opcodes as they are before this write lands. Only the
    // first write to each matters, so keep any already captured.
    const bool t = thumb();
    const uint32_t size = t ? 2 : 4;
    guardArmed_ = false;  // the peeks below must not re-enter
    int saved = bus_.busCycles;
    uint32_t savedLatch = bus_.biosLatch_;
    bus_.quietAccess_ = true;
    auto peek = [&](uint32_t a) { return t ? uint32_t(bus_.read16(a)) : bus_.read32(a); };
    if (staleCount_ == 0 || staleBase_ != guardLo_) {
        staleBase_ = guardLo_;
        staleOps_[0] = peek(guardLo_);
        staleOps_[1] = peek(guardLo_ + size);
        staleCount_ = 2;
    } else if (staleCount_ == 1) {
        staleOps_[1] = peek(guardLo_ + size);
        staleCount_ = 2;
    }
    bus_.busCycles = saved;
    bus_.biosLatch_ = savedLatch;
    bus_.quietAccess_ = false;
    guardArmed_ = true;
}

void Arm7::swi(uint32_t comment, uint32_t returnAddr) {
    if (bus_.hasRealBios()) {
        exception(0x08, kModeSvc, returnAddr);
        return;
    }
    uint32_t instrAddr = returnAddr - (thumb() ? 2 : 4);
    if (!bus_.hleSwi(comment)) {
        // Wait for an interrupt, then run the SWI again to re-check its flags.
        r[15] = instrAddr;
        branched_ = true;
        halted = true;
    }
}

// ------------------------------------------------------------------ ARM

void Arm7::executeArm(uint32_t op) {
    switch ((op >> 25) & 7) {
        case 0:
            if ((op & 0x0FFFFFF0) == 0x012FFF10) {  // BX
                uint32_t target = r[op & 0xF];
                if (target & 1) { cpsr |= 0x20; r[15] = target & ~1u; }
                else { cpsr &= ~0x20u; r[15] = target & ~3u; }
                branched_ = true;
                return;
            }
            if ((op & 0x90) == 0x90) {
                if ((op & 0x0FC000F0) == 0x00000090) { armMultiply(op); return; }
                if ((op & 0x0F8000F0) == 0x00800090) { armMultiplyLong(op); return; }
                if ((op & 0x0FB00FF0) == 0x01000090) { armSwap(op); return; }
                if (op & 0x60) { armHalfwordTransfer(op); return; }
            }
            if ((op & 0x01900000) == 0x01000000) { armPsrTransfer(op); return; }
            armDataProcessing(op);
            return;
        case 1:
            if ((op & 0x01900000) == 0x01000000) { armPsrTransfer(op); return; }
            armDataProcessing(op);
            return;
        case 2:
            armSingleTransfer(op);
            return;
        case 3:
            if (op & 0x10) {  // undefined instruction
                exception(0x04, kModeUnd, r[15] - 4);
                return;
            }
            armSingleTransfer(op);
            return;
        case 4:
            armBlockTransfer(op);
            return;
        case 5: {  // B / BL
            int32_t offset = int32_t(op << 8) >> 6;
            if (op & (1 << 24)) r[14] = r[15] - 4;
            r[15] = r[15] + offset;
            branched_ = true;
            return;
        }
        case 6:
            return;  // coprocessor transfers: no coprocessors on the GBA
        case 7:
            if (op & (1 << 24)) swi((op >> 16) & 0xFF, r[15] - 4);
            return;
    }
}

void Arm7::armDataProcessing(uint32_t op) {
    bool setFlags = op & (1 << 20);
    int opcode = (op >> 21) & 0xF;
    int rn = (op >> 16) & 0xF, rd = (op >> 12) & 0xF;
    bool carry = cpsr & FC;
    uint32_t op2;
    bool regShift = false;
    if (op & (1 << 25)) {
        unsigned rot = ((op >> 8) & 0xF) * 2;
        op2 = ror(op & 0xFF, rot);
        if (rot) carry = op2 >> 31;
    } else {
        int rm = op & 0xF, type = (op >> 5) & 3;
        if (op & 0x10) {
            regShift = true;
            ++cycles_;
            uint32_t amount = r[(op >> 8) & 0xF] & 0xFF;
            uint32_t rmVal = rm == 15 ? r[15] + 4 : r[rm];
            op2 = shift(type, rmVal, amount, carry, false);
        } else {
            op2 = shift(type, r[rm], (op >> 7) & 0x1F, carry, true);
        }
    }
    uint32_t a = (rn == 15 && regShift) ? r[15] + 4 : r[rn];
    uint32_t c = (cpsr & FC) ? 1 : 0;
    uint32_t res = 0;
    bool logical = false, write = true;
    switch (opcode) {
        case 0x0: res = a & op2; logical = true; break;
        case 0x1: res = a ^ op2; logical = true; break;
        case 0x2: res = sub(a, op2, 1, setFlags); break;
        case 0x3: res = sub(op2, a, 1, setFlags); break;
        case 0x4: res = add(a, op2, 0, setFlags); break;
        case 0x5: res = add(a, op2, c, setFlags); break;
        case 0x6: res = sub(a, op2, c, setFlags); break;
        case 0x7: res = sub(op2, a, c, setFlags); break;
        case 0x8: res = a & op2; logical = true; write = false; break;
        case 0x9: res = a ^ op2; logical = true; write = false; break;
        case 0xA: res = sub(a, op2, 1, setFlags); write = false; break;
        case 0xB: res = add(a, op2, 0, setFlags); write = false; break;
        case 0xC: res = a | op2; logical = true; break;
        case 0xD: res = op2; logical = true; break;
        case 0xE: res = a & ~op2; logical = true; break;
        case 0xF: res = ~op2; logical = true; break;
    }
    if (setFlags && logical) {
        setFlagsNZ(res);
        cpsr = (cpsr & ~FC) | (carry ? FC : 0);
    }
    if (setFlags && rd == 15) {
        // Return from exception: restore CPSR from SPSR.
        setCpsr(spsr());
    }
    if (write) writeReg(rd, res);
}

void Arm7::armPsrTransfer(uint32_t op) {
    bool useSpsr = op & (1 << 22);
    if (!(op & (1 << 21))) {  // MRS
        r[(op >> 12) & 0xF] = useSpsr ? spsr() : cpsr;
        return;
    }
    uint32_t v;
    if (op & (1 << 25)) v = ror(op & 0xFF, ((op >> 8) & 0xF) * 2);
    else v = r[op & 0xF];
    uint32_t mask = 0;
    if (op & (1 << 16)) mask |= 0x000000FF;
    if (op & (1 << 17)) mask |= 0x0000FF00;
    if (op & (1 << 18)) mask |= 0x00FF0000;
    if (op & (1 << 19)) mask |= 0xFF000000;
    if (useSpsr) {
        setSpsr((spsr() & ~mask) | (v & mask));
    } else {
        if ((cpsr & 0x1F) == kModeUsr) mask &= 0xFF000000;
        setCpsr((cpsr & ~mask) | (v & mask) | 0x10);
    }
}

void Arm7::armMultiply(uint32_t op) {
    int rd = (op >> 16) & 0xF, rn = (op >> 12) & 0xF, rs = (op >> 8) & 0xF, rm = op & 0xF;
    uint32_t res = r[rm] * r[rs];
    cycles_ += multiplyCycles(r[rs], true);
    if (op & (1 << 21)) { res += r[rn]; ++cycles_; }
    if (op & (1 << 20)) setFlagsNZ(res);
    writeReg(rd, res);
}

void Arm7::armMultiplyLong(uint32_t op) {
    int hi = (op >> 16) & 0xF, lo = (op >> 12) & 0xF, rs = (op >> 8) & 0xF, rm = op & 0xF;
    bool isSigned = op & (1 << 22);
    uint64_t res = isSigned ? uint64_t(int64_t(int32_t(r[rm])) * int64_t(int32_t(r[rs])))
                            : uint64_t(r[rm]) * uint64_t(r[rs]);
    cycles_ += multiplyCycles(r[rs], isSigned) + 1;
    if (op & (1 << 21)) { res += (uint64_t(r[hi]) << 32) | r[lo]; ++cycles_; }
    if (op & (1 << 20)) {
        cpsr = (cpsr & ~(FN | FZ)) | ((res >> 63) ? FN : 0) | (res == 0 ? FZ : 0);
    }
    r[lo] = uint32_t(res);
    r[hi] = uint32_t(res >> 32);
}

void Arm7::armSwap(uint32_t op) {
    int rn = (op >> 16) & 0xF, rd = (op >> 12) & 0xF, rm = op & 0xF;
    uint32_t addr = r[rn];
    uint32_t src = r[rm];
    uint32_t tmp;
    if (op & (1 << 22)) {
        tmp = bus_.read8(addr);
        bus_.write8(addr, uint8_t(src));
    } else {
        tmp = ror(bus_.read32(addr & ~3u), (addr & 3) * 8);
        bus_.write32(addr, src);
    }
    ++cycles_;
    writeReg(rd, tmp);
}

void Arm7::armHalfwordTransfer(uint32_t op) {
    bool pre = op & (1 << 24), up = op & (1 << 23), imm = op & (1 << 22), wb = op & (1 << 21), load = op & (1 << 20);
    int rn = (op >> 16) & 0xF, rd = (op >> 12) & 0xF;
    int sh = (op >> 5) & 3;
    uint32_t offset = imm ? (((op >> 4) & 0xF0) | (op & 0xF)) : r[op & 0xF];
    uint32_t base = r[rn];
    uint32_t addr = pre ? (up ? base + offset : base - offset) : base;
    uint32_t newBase = up ? base + offset : base - offset;
    if (load) {
        uint32_t v;
        if (sh == 1) v = ror(bus_.read16(addr & ~1u), (addr & 1) * 8);
        else if (sh == 2 || (addr & 1)) v = uint32_t(int32_t(int8_t(bus_.read8(addr))));
        else v = uint32_t(int32_t(int16_t(bus_.read16(addr))));
        ++cycles_;
        if (!pre || wb) writeReg(rn, newBase);
        writeReg(rd, v);
    } else {
        uint32_t v = rd == 15 ? r[15] + 4 : r[rd];
        if (sh == 1) bus_.write16(addr, uint16_t(v));
        if (!pre || wb) writeReg(rn, newBase);
    }
}

void Arm7::armSingleTransfer(uint32_t op) {
    bool pre = op & (1 << 24), up = op & (1 << 23), byte = op & (1 << 22), wb = op & (1 << 21), load = op & (1 << 20);
    int rn = (op >> 16) & 0xF, rd = (op >> 12) & 0xF;
    uint32_t offset;
    if (op & (1 << 25)) {
        bool dummy = cpsr & FC;
        offset = shift((op >> 5) & 3, r[op & 0xF], (op >> 7) & 0x1F, dummy, true);
    } else {
        offset = op & 0xFFF;
    }
    uint32_t base = r[rn];
    uint32_t addr = pre ? (up ? base + offset : base - offset) : base;
    uint32_t newBase = up ? base + offset : base - offset;
    if (load) {
        uint32_t v = byte ? bus_.read8(addr) : ror(bus_.read32(addr & ~3u), (addr & 3) * 8);
        ++cycles_;
        if (!pre || wb) writeReg(rn, newBase);
        writeReg(rd, v);
    } else {
        uint32_t v = rd == 15 ? r[15] + 4 : r[rd];
        if (byte) bus_.write8(addr, uint8_t(v));
        else bus_.write32(addr, v);
        if (!pre || wb) writeReg(rn, newBase);
    }
}

void Arm7::armBlockTransfer(uint32_t op) {
    bool pre = op & (1 << 24), up = op & (1 << 23), user = op & (1 << 22), wb = op & (1 << 21), load = op & (1 << 20);
    int rn = (op >> 16) & 0xF;
    uint32_t list = op & 0xFFFF;
    int count = __builtin_popcount(list);
    if (list == 0) { list = 0x8000; count = 16; }  // ARMv4 quirk: transfers PC, base moves by 0x40
    uint32_t base = r[rn];
    uint32_t start = up ? (pre ? base + 4 : base) : (pre ? base - 4 * count : base - 4 * count + 4);
    uint32_t newBase = up ? base + 4 * count : base - 4 * count;

    bool userBank = user && !(load && (list & 0x8000));
    uint32_t savedMode = cpsr & 0x1F;
    if (userBank) switchMode(kModeSys);

    uint32_t addr = start;
    bool first = true;
    if (load) {
        if (wb) writeReg(rn, newBase);
        for (int i = 0; i < 16; ++i) {
            if (!(list & (1u << i))) continue;
            uint32_t v = bus_.read32(addr & ~3u, !first);
            first = false;
            addr += 4;
            if (i == 15) {
                writeReg(15, v);
                if (user) {
                    setCpsr(spsr());
                    r[15] &= thumb() ? ~1u : ~3u;
                }
            } else {
                r[i] = v;
            }
        }
        ++cycles_;
    } else {
        for (int i = 0; i < 16; ++i) {
            if (!(list & (1u << i))) continue;
            uint32_t v = i == 15 ? r[15] + 4 : r[i];
            bus_.write32(addr, v, !first);
            addr += 4;
            if (first && wb) {
                // The base is written back after the first store.
                if (userBank) { switchMode(savedMode); writeReg(rn, newBase); switchMode(kModeSys); }
                else writeReg(rn, newBase);
            }
            first = false;
        }
    }
    if (userBank) switchMode(savedMode);
}

// ------------------------------------------------------------------ Thumb

void Arm7::executeThumb(uint16_t op) {
    bool carry = cpsr & FC;
    auto setNZC = [&](uint32_t res) {
        setFlagsNZ(res);
        cpsr = (cpsr & ~FC) | (carry ? FC : 0);
    };
    switch (op >> 13) {
        case 0: {
            int rd = op & 7, rs = (op >> 3) & 7;
            if (((op >> 11) & 3) == 3) {  // add/subtract
                uint32_t v = (op & (1 << 10)) ? ((op >> 6) & 7) : r[(op >> 6) & 7];
                r[rd] = (op & (1 << 9)) ? sub(r[rs], v, 1, true) : add(r[rs], v, 0, true);
            } else {  // move shifted register
                uint32_t res = shift((op >> 11) & 3, r[rs], (op >> 6) & 0x1F, carry, true);
                r[rd] = res;
                setNZC(res);
            }
            return;
        }
        case 1: {  // move/compare/add/subtract immediate
            int rd = (op >> 8) & 7;
            uint32_t imm = op & 0xFF;
            switch ((op >> 11) & 3) {
                case 0: r[rd] = imm; setFlagsNZ(imm); break;
                case 1: sub(r[rd], imm, 1, true); break;
                case 2: r[rd] = add(r[rd], imm, 0, true); break;
                case 3: r[rd] = sub(r[rd], imm, 1, true); break;
            }
            return;
        }
        case 2: {
            if ((op >> 10) == 0x10) {  // ALU operations
                int rd = op & 7, rs = (op >> 3) & 7;
                uint32_t a = r[rd], b = r[rs];
                uint32_t c = (cpsr & FC) ? 1 : 0;
                switch ((op >> 6) & 0xF) {
                    case 0x0: r[rd] = a & b; setFlagsNZ(r[rd]); break;
                    case 0x1: r[rd] = a ^ b; setFlagsNZ(r[rd]); break;
                    case 0x2: ++cycles_; r[rd] = shift(0, a, b & 0xFF, carry, false); setNZC(r[rd]); break;
                    case 0x3: ++cycles_; r[rd] = shift(1, a, b & 0xFF, carry, false); setNZC(r[rd]); break;
                    case 0x4: ++cycles_; r[rd] = shift(2, a, b & 0xFF, carry, false); setNZC(r[rd]); break;
                    case 0x5: r[rd] = add(a, b, c, true); break;
                    case 0x6: r[rd] = sub(a, b, c, true); break;
                    case 0x7: ++cycles_; r[rd] = shift(3, a, b & 0xFF, carry, false); setNZC(r[rd]); break;
                    case 0x8: setFlagsNZ(a & b); break;
                    case 0x9: r[rd] = sub(0, b, 1, true); break;
                    case 0xA: sub(a, b, 1, true); break;
                    case 0xB: add(a, b, 0, true); break;
                    case 0xC: r[rd] = a | b; setFlagsNZ(r[rd]); break;
                    case 0xD: cycles_ += multiplyCycles(a, true); r[rd] = a * b; setFlagsNZ(r[rd]); break;
                    case 0xE: r[rd] = a & ~b; setFlagsNZ(r[rd]); break;
                    case 0xF: r[rd] = ~b; setFlagsNZ(r[rd]); break;
                }
                return;
            }
            if ((op >> 10) == 0x11) {  // hi register operations / BX
                int rd = (op & 7) | ((op >> 4) & 8);
                int rs = ((op >> 3) & 0xF);
                uint32_t v = r[rs];
                switch ((op >> 8) & 3) {
                    case 0: writeReg(rd, r[rd] + v); break;
                    case 1: sub(r[rd], v, 1, true); break;
                    case 2: writeReg(rd, v); break;
                    case 3:
                        if (v & 1) { r[15] = v & ~1u; }
                        else { cpsr &= ~0x20u; r[15] = v & ~3u; }
                        branched_ = true;
                        break;
                }
                return;
            }
            if ((op >> 11) == 0x09) {  // PC-relative load
                uint32_t addr = (r[15] & ~2u) + (op & 0xFF) * 4;
                r[(op >> 8) & 7] = bus_.read32(addr);
                ++cycles_;
                return;
            }
            // load/store with register offset, sign-extended byte/halfword
            int rd = op & 7;
            uint32_t addr = r[(op >> 3) & 7] + r[(op >> 6) & 7];
            if (!(op & (1 << 9))) {
                switch ((op >> 10) & 3) {
                    case 0: bus_.write32(addr, r[rd]); break;
                    case 1: bus_.write8(addr, uint8_t(r[rd])); break;
                    case 2: r[rd] = ror(bus_.read32(addr & ~3u), (addr & 3) * 8); ++cycles_; break;
                    case 3: r[rd] = bus_.read8(addr); ++cycles_; break;
                }
            } else {
                switch ((op >> 10) & 3) {
                    case 0: bus_.write16(addr, uint16_t(r[rd])); break;
                    case 1: r[rd] = uint32_t(int32_t(int8_t(bus_.read8(addr)))); ++cycles_; break;
                    case 2: r[rd] = ror(bus_.read16(addr & ~1u), (addr & 1) * 8); ++cycles_; break;
                    case 3:
                        r[rd] = (addr & 1) ? uint32_t(int32_t(int8_t(bus_.read8(addr))))
                                           : uint32_t(int32_t(int16_t(bus_.read16(addr))));
                        ++cycles_;
                        break;
                }
            }
            return;
        }
        case 3: {  // load/store with immediate offset
            int rd = op & 7;
            uint32_t base = r[(op >> 3) & 7], off = (op >> 6) & 0x1F;
            bool load = op & (1 << 11);
            if (op & (1 << 12)) {
                uint32_t addr = base + off;
                if (load) { r[rd] = bus_.read8(addr); ++cycles_; }
                else bus_.write8(addr, uint8_t(r[rd]));
            } else {
                uint32_t addr = base + off * 4;
                if (load) { r[rd] = ror(bus_.read32(addr & ~3u), (addr & 3) * 8); ++cycles_; }
                else bus_.write32(addr, r[rd]);
            }
            return;
        }
        case 4: {
            bool load = op & (1 << 11);
            if (!(op & (1 << 12))) {  // halfword immediate
                int rd = op & 7;
                uint32_t addr = r[(op >> 3) & 7] + ((op >> 6) & 0x1F) * 2;
                if (load) { r[rd] = ror(bus_.read16(addr & ~1u), (addr & 1) * 8); ++cycles_; }
                else bus_.write16(addr, uint16_t(r[rd]));
            } else {  // SP-relative
                int rd = (op >> 8) & 7;
                uint32_t addr = r[13] + (op & 0xFF) * 4;
                if (load) { r[rd] = ror(bus_.read32(addr & ~3u), (addr & 3) * 8); ++cycles_; }
                else bus_.write32(addr, r[rd]);
            }
            return;
        }
        case 5: {
            if (!(op & (1 << 12))) {  // load address
                int rd = (op >> 8) & 7;
                uint32_t base = (op & (1 << 11)) ? r[13] : (r[15] & ~2u);
                r[rd] = base + (op & 0xFF) * 4;
                return;
            }
            if (((op >> 8) & 0xF) == 0) {  // add offset to SP
                uint32_t off = (op & 0x7F) * 4;
                r[13] = (op & 0x80) ? r[13] - off : r[13] + off;
                return;
            }
            if ((op & 0x0600) == 0x0400) {  // push / pop
                uint32_t list = op & 0xFF;
                bool pcLr = op & (1 << 8);
                if (op & (1 << 11)) {  // POP
                    uint32_t addr = r[13];
                    bool first = true;
                    for (int i = 0; i < 8; ++i) {
                        if (!(list & (1u << i))) continue;
                        r[i] = bus_.read32(addr & ~3u, !first);
                        first = false;
                        addr += 4;
                    }
                    if (pcLr) {
                        writeReg(15, bus_.read32(addr & ~3u, !first));
                        addr += 4;
                    }
                    r[13] = addr;
                    ++cycles_;
                } else {  // PUSH
                    int count = __builtin_popcount(list) + (pcLr ? 1 : 0);
                    uint32_t addr = r[13] - 4 * count;
                    r[13] = addr;
                    bool first = true;
                    for (int i = 0; i < 8; ++i) {
                        if (!(list & (1u << i))) continue;
                        bus_.write32(addr, r[i], !first);
                        first = false;
                        addr += 4;
                    }
                    if (pcLr) bus_.write32(addr, r[14], !first);
                }
                return;
            }
            return;  // undefined in ARMv4T
        }
        case 6: {
            if (!(op & (1 << 12))) {  // multiple load/store
                int rb = (op >> 8) & 7;
                uint32_t list = op & 0xFF;
                uint32_t addr = r[rb];
                if (list == 0) {  // quirk: transfers PC, base moves by 0x40
                    if (op & (1 << 11)) writeReg(15, bus_.read32(addr & ~3u));
                    else bus_.write32(addr, r[15] + 2);
                    r[rb] = addr + 0x40;
                    return;
                }
                uint32_t newBase = addr + 4 * __builtin_popcount(list);
                bool first = true;
                if (op & (1 << 11)) {
                    r[rb] = newBase;
                    for (int i = 0; i < 8; ++i) {
                        if (!(list & (1u << i))) continue;
                        r[i] = bus_.read32(addr & ~3u, !first);
                        first = false;
                        addr += 4;
                    }
                    ++cycles_;
                } else {
                    for (int i = 0; i < 8; ++i) {
                        if (!(list & (1u << i))) continue;
                        bus_.write32(addr, r[i], !first);
                        if (first) r[rb] = newBase;
                        first = false;
                        addr += 4;
                    }
                }
                return;
            }
            uint32_t cond = (op >> 8) & 0xF;
            if (cond == 0xF) { swi(op & 0xFF, r[15] - 2); return; }
            if (cond == 0xE) { exception(0x04, kModeUnd, r[15] - 2); return; }
            if (condition(cond)) {
                r[15] = r[15] + uint32_t(int32_t(int8_t(op & 0xFF)) * 2);
                branched_ = true;
            }
            return;
        }
        case 7: {
            int32_t off11 = op & 0x7FF;
            switch ((op >> 11) & 3) {
                case 0:  // unconditional branch
                    r[15] = r[15] + uint32_t(int32_t(uint32_t(off11) << 21) >> 20);
                    branched_ = true;
                    return;
                case 2:  // BL, first half
                    r[14] = r[15] + uint32_t(int32_t(uint32_t(off11) << 21) >> 9);
                    return;
                case 3: {  // BL, second half
                    uint32_t next = r[15] - 2;
                    r[15] = (r[14] + uint32_t(off11 << 1)) & ~1u;
                    r[14] = next | 1;
                    branched_ = true;
                    return;
                }
                default:
                    exception(0x04, kModeUnd, r[15] - 2);
                    return;
            }
        }
    }
}

}  // namespace emu::gba
