// Cheat codes: parsing GameShark / Game Genie (GB, GBC) and raw, CodeBreaker,
// GameShark v1/v2 and Action Replay v3 (GBA) codes into a small program that the
// cores run once per frame, plus ROM patches.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace emu {

struct CheatOp {
    enum Kind : uint8_t {
        Write, Add, Or, And,
        // Conditions: when false, the next `skip` ops are skipped.
        IfEq, IfNe, IfLt, IfGt, IfUlt, IfUgt, IfLe, IfGe, IfAnd, IfButtons,
    };
    Kind kind = Write;
    uint8_t width = 1;      // bytes: 1, 2 or 4
    uint32_t addr = 0;
    uint32_t value = 0;
    uint32_t count = 1;     // Write: repeat this many times...
    uint32_t stride = 0;    // ...moving the address by this many bytes each time
    int skip = 1;
};

// Replaces bytes of the ROM. For the Game Boy, addresses are CPU addresses
// (0000-7FFF); for the GBA, offsets into the ROM.
struct RomPatch {
    uint32_t addr = 0;
    uint16_t value = 0;
    uint8_t width = 1;
    bool check = false;     // only where the ROM holds `compare` (GB Game Genie)
    uint8_t compare = 0;
};

struct CheatProgram {
    std::vector<CheatOp> ops;
    std::vector<RomPatch> patches;
};

// Parse one cheat (one or more code lines). Returns an empty string on success,
// otherwise a message saying what is wrong. Lines may use any case and spacing.
std::string parseGbCheat(const std::string& code, CheatProgram& out);
std::string parseGbaCheat(const std::string& code, CheatProgram& out);

// Runs the ops against a memory interface with read(addr, width) and
// write(addr, width, value). `buttons` uses emu::Button bits.
template <class Mem>
void runCheatOps(const std::vector<CheatOp>& ops, Mem& mem, uint32_t buttons) {
    for (size_t i = 0; i < ops.size(); ++i) {
        const CheatOp& op = ops[i];
        const uint32_t mask = op.width >= 4 ? 0xFFFFFFFFu : (1u << (op.width * 8)) - 1;
        auto sx = [&](uint32_t v) {  // sign-extend to 32 bits
            uint32_t sign = 1u << (op.width * 8 - 1);
            return int32_t(((v & mask) ^ sign) - sign);
        };
        bool cond = true;
        switch (op.kind) {
            case CheatOp::Write:
                for (uint32_t k = 0; k < op.count; ++k) mem.write(op.addr + k * op.stride, op.width, op.value & mask);
                continue;
            case CheatOp::Add: mem.write(op.addr, op.width, (mem.read(op.addr, op.width) + op.value) & mask); continue;
            case CheatOp::Or: mem.write(op.addr, op.width, (mem.read(op.addr, op.width) | op.value) & mask); continue;
            case CheatOp::And: mem.write(op.addr, op.width, mem.read(op.addr, op.width) & op.value & mask); continue;
            case CheatOp::IfButtons: cond = (buttons & op.value) == op.value; break;
            default: {
                uint32_t v = mem.read(op.addr, op.width) & mask, c = op.value & mask;
                switch (op.kind) {
                    case CheatOp::IfEq: cond = v == c; break;
                    case CheatOp::IfNe: cond = v != c; break;
                    case CheatOp::IfLt: cond = sx(v) < sx(c); break;
                    case CheatOp::IfGt: cond = sx(v) > sx(c); break;
                    case CheatOp::IfUlt: cond = v < c; break;
                    case CheatOp::IfUgt: cond = v > c; break;
                    case CheatOp::IfLe: cond = v <= c; break;
                    case CheatOp::IfGe: cond = v >= c; break;
                    case CheatOp::IfAnd: cond = (v & c) != 0; break;
                    default: break;
                }
            }
        }
        if (!cond) i += size_t(op.skip);
    }
}

// GameShark v1/v2 and Action Replay v3 encryption (TEA), exposed for tests.
void cheatTeaDecrypt(uint32_t& a, uint32_t& b, const uint32_t seeds[4]);
void cheatTeaEncrypt(uint32_t& a, uint32_t& b, const uint32_t seeds[4]);
extern const uint32_t kGameSharkSeeds[4];
extern const uint32_t kActionReplaySeeds[4];

}  // namespace emu
