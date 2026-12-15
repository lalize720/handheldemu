// Cheat codes: decoding of every supported format, and cheats taking effect in
// running GB and GBA cores.
//   emu_cheat_test [gba-rom]   (a GBA ROM makes it also check a palette cheat on screen)
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "../../core/src/common/cheats.h"
#include "emu/core.h"

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

std::string hex8(uint32_t v) { char b[16]; std::snprintf(b, sizeof b, "%08X", v); return b; }

bool oneOp(const emu::CheatProgram& p, emu::CheatOp::Kind k, int width, uint32_t addr, uint32_t value) {
    return p.ops.size() == 1 && p.patches.empty() && p.ops[0].kind == k && p.ops[0].width == width &&
           p.ops[0].addr == addr && p.ops[0].value == value;
}

// A memory for runCheatOps.
struct FakeMem {
    std::map<uint32_t, uint8_t> bytes;
    uint32_t read(uint32_t a, int w) {
        uint32_t v = 0;
        for (int k = 0; k < w; ++k) v |= uint32_t(bytes[a + k]) << (8 * k);
        return v;
    }
    void write(uint32_t a, int w, uint32_t v) {
        for (int k = 0; k < w; ++k) bytes[a + k] = uint8_t(v >> (8 * k));
    }
};

// 32 KiB MBC1+RAM+battery ROM: enables cart RAM, copies the ROM byte at 4A17 to
// A001 every loop, forever. The byte at 4A17 is C8.
std::vector<uint8_t> gbRom() {
    std::vector<uint8_t> rom(0x8000, 0);
    const uint8_t entry[] = {0x00, 0xC3, 0x50, 0x01};
    std::copy(std::begin(entry), std::end(entry), rom.begin() + 0x100);
    rom[0x147] = 0x03;
    rom[0x149] = 0x02;
    const uint8_t code[] = {
        0x3E, 0x0A, 0xEA, 0x00, 0x00,  // ld a,$0A; ld ($0000),a
        0xFA, 0x17, 0x4A,              // loop: ld a,($4A17)
        0xEA, 0x01, 0xA0,              // ld ($A001),a
        0x18, 0xF8,                    // jr loop
    };
    std::copy(std::begin(code), std::end(code), rom.begin() + 0x150);
    rom[0x4A17] = 0xC8;
    return rom;
}
}  // namespace

int main(int argc, char** argv) {
    using emu::CheatOp;
    emu::CheatProgram p;

    // ---- Game Boy decoding
    check(emu::parseGbCheat("00A-17B-C49", p).empty() && p.patches.size() == 1 && p.patches[0].addr == 0x4A17 &&
              p.patches[0].value == 0x00 && p.patches[0].check && p.patches[0].compare == 0xC8,
          "GB Game Genie 00A-17B-C49 = put 00 at 4A17 where it holds C8");
    check(emu::parseGbCheat("3ea-08f", p).empty() && p.patches.size() == 1 && p.patches[0].addr == 0x0A08 &&
              p.patches[0].value == 0x3E && !p.patches[0].check,
          "GB Game Genie, 6 digits, lower case");
    check(emu::parseGbCheat("010138CD", p).empty() && oneOp(p, CheatOp::Write, 1, 0xCD38, 0x01),
          "GB GameShark 010138CD = write 01 to CD38");
    check(emu::parseGbCheat("C000:7F", p).empty() && oneOp(p, CheatOp::Write, 1, 0xC000, 0x7F), "GB raw C000:7F");
    check(!emu::parseGbCheat("hello", p).empty(), "GB rejects junk");
    check(!emu::parseGbCheat("01FF0040", p).empty(), "GB rejects a GameShark write into ROM");

    // ---- GBA decoding
    check(emu::parseGbaCheat("02000010:1234", p).empty() && oneOp(p, CheatOp::Write, 2, 0x02000010, 0x1234),
          "GBA raw 02000010:1234");
    check(emu::parseGbaCheat("82025BC4 0063", p).empty() && oneOp(p, CheatOp::Write, 2, 0x02025BC4, 0x63),
          "CodeBreaker 8: 16-bit write");
    check(emu::parseGbaCheat("32025BC4 0063", p).empty() && oneOp(p, CheatOp::Write, 1, 0x02025BC4, 0x63),
          "CodeBreaker 3: 8-bit write");
    check(emu::parseGbaCheat("00000000 1234\n1000000A 0007\n82000000 0001", p).empty() && p.ops.size() == 1,
          "CodeBreaker master code lines are skipped");
    check(emu::parseGbaCheat("72000000 0005\n82000002 0009", p).empty() && p.ops.size() == 2 &&
              p.ops[0].kind == CheatOp::IfEq && p.ops[1].kind == CheatOp::Write,
          "CodeBreaker 7: if equal, then the next line");
    check(!emu::parseGbaCheat("92000000 1234", p).empty(), "encrypted CodeBreaker is refused with a message");

    // GameShark v1/v2: encrypt known raw codes, then they must decode back.
    auto encrypt = [](uint32_t a, uint32_t b, const uint32_t* seeds) {
        emu::cheatTeaEncrypt(a, b, seeds);
        return hex8(a) + " " + hex8(b);
    };
    {
        uint32_t a = 0x12345678, b = 0x9ABCDEF0;
        emu::cheatTeaEncrypt(a, b, emu::kGameSharkSeeds);
        emu::cheatTeaDecrypt(a, b, emu::kGameSharkSeeds);
        check(a == 0x12345678 && b == 0x9ABCDEF0, "TEA decrypt undoes encrypt");
    }
    std::string gs = encrypt(0x12000010, 0x0000BEEF, emu::kGameSharkSeeds);
    check(emu::parseGbaCheat(gs, p).empty() && oneOp(p, CheatOp::Write, 2, 0x02000010, 0xBEEF),
          "GameShark v1/v2 " + gs + " = 16-bit write BEEF to 02000010");
    std::string gs2 = encrypt(0x03000004, 0x00000077, emu::kGameSharkSeeds);
    check(emu::parseGbaCheat(gs2, p).empty() && oneOp(p, CheatOp::Write, 1, 0x03000004, 0x77),
          "GameShark v1/v2 8-bit write to IWRAM");
    std::string gs3 = encrypt(0x60000100, 0x0000ABCD, emu::kGameSharkSeeds);
    check(emu::parseGbaCheat(gs3, p).empty() && p.ops.empty() && p.patches.size() == 1 && p.patches[0].addr == 0x200 &&
              p.patches[0].value == 0xABCD,
          "GameShark v1/v2 ROM patch");
    // Action Replay v3: address 0x00200010 encodes 02000010.
    std::string ar = encrypt(0x00200010, 0x00000056, emu::kActionReplaySeeds);
    check(emu::parseGbaCheat(ar, p).empty() && oneOp(p, CheatOp::Write, 1, 0x02000010, 0x56),
          "Action Replay v3 " + ar + " = write 56 to 02000010");
    std::string ar2 = encrypt(0x02200020, 0x00001234, emu::kActionReplaySeeds);
    check(emu::parseGbaCheat(ar2, p).empty() && oneOp(p, CheatOp::Write, 2, 0x02000020, 0x1234),
          "Action Replay v3 16-bit write");
    std::string arId = encrypt(0x0000ABCD, 0x001DC0DE, emu::kActionReplaySeeds);
    check(emu::parseGbaCheat(arId + "\n" + ar, p).empty() && p.ops.size() == 1, "Action Replay v3 game id line is skipped");
    check(!emu::parseGbaCheat("1234", p).empty(), "GBA rejects junk");

    // ---- Running ops
    {
        FakeMem m;
        m.write(0x100, 2, 5);
        emu::parseGbaCheat("72000100 0005\n82000102 0009\n72000100 0006\n82000104 0009", p);
        for (auto& op : p.ops) op.addr &= 0xFFF;
        emu::runCheatOps(p.ops, m, 0);
        check(m.read(0x102, 2) == 9 && m.read(0x104, 2) == 0, "conditions run or skip the next line");
        CheatOp fill;
        fill.addr = 0x200; fill.value = 0xAA; fill.count = 4; fill.stride = 1;
        emu::runCheatOps({fill}, m, 0);
        check(m.read(0x200, 4) == 0xAAAAAAAA, "fill writes repeat");
    }

    // ---- GB core
    {
        auto gb = emu::createCore(emu::System::GB);
        gb->loadRom(gbRom());
        std::string err = gb->setCheats({"01420" "0A0", "00A-17B-C49"});
        for (int i = 0; i < 5; ++i) gb->runFrame();
        auto ram = gb->saveRam();
        check(err.empty() && ram.at(0) == 0x42, "GB GameShark writes cartridge RAM each frame");
        check(ram.at(1) == 0x00, "GB Game Genie patches the ROM byte the game reads");
        gb->setCheats({"00A-17B-C11"});  // wrong compare value: must not patch
        for (int i = 0; i < 2; ++i) gb->runFrame();
        check(gb->saveRam().at(1) == 0xC8, "GB Game Genie with a non-matching compare value does nothing (and old cheats are removed)");
        std::string e2 = gb->setCheats({"010138CD", "nonsense"});
        check(e2.find("Cheat 2") == 0, "GB core reports which cheat is wrong: " + e2);
    }

    // ---- GBA core: turn the backdrop colour (palette 0) red.
    if (argc > 1) {
        std::ifstream f(argv[1], std::ios::binary);
        std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
        auto gba = emu::createCore(emu::System::GBA);
        if (!gba->loadRom(rom)) {
            check(false, "load GBA ROM");
        } else {
            for (int i = 0; i < 30; ++i) gba->runFrame();
            uint32_t before = gba->framebuffer()[0];
            std::string err = gba->setCheats({"05000000:001F"});
            for (int i = 0; i < 3; ++i) gba->runFrame();
            uint32_t after = gba->framebuffer()[0];
            std::printf("      pixel 0,0: %08X -> %08X\n", before, after);
            check(err.empty() && (after & 0xFFFFFF) == 0xFF0000, "GBA raw cheat sets the backdrop to red");
            gba->setCheats({});
            for (int i = 0; i < 3; ++i) gba->runFrame();
        }
    }

    std::puts(failures ? "Cheat test FAILED" : "Cheat test passed");
    return failures ? 1 : 0;
}
