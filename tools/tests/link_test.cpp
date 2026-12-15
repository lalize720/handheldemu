// Link cable test: two cores in one process, run with emu::runLinkedFrame.
//  - Game Boy: two tiny hand-assembled programs swap a byte over the serial port
//    (one drives the clock, the other waits on the external clock).
//  - GBA (optional ROM argument, built by tools/gba-link-test/build.sh): a
//    multiplayer transfer followed by a normal-mode 32-bit transfer.
// Results are read back from battery-backed cartridge RAM.
//  - Network link play runs both games on both phones and only sends buttons, so
//    two copies fed the same buttons must stay identical (extra ROM arguments).
#include <emu/core.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

// 32 KiB MBC1+RAM+battery ROM: optionally waits a bit, loads SB, starts a transfer
// with SC = sc, waits for it to finish, and stores the received byte at A000.
std::vector<uint8_t> gbRom(uint8_t send, uint8_t sc, bool delay) {
    std::vector<uint8_t> rom(0x8000, 0);
    const uint8_t entry[] = {0x00, 0xC3, 0x50, 0x01};  // nop; jp $0150
    std::copy(std::begin(entry), std::end(entry), rom.begin() + 0x100);
    rom[0x147] = 0x03;  // MBC1 + RAM + battery
    rom[0x149] = 0x02;  // 8 KiB RAM
    std::vector<uint8_t> code = {
        0x3E, 0x0A, 0xEA, 0x00, 0x00,  // ld a,$0A; ld ($0000),a  (enable cart RAM)
    };
    if (delay) {
        // ld b,0; ld c,8; loop: dec b; jr nz,loop; dec c; jr nz,loop
        const uint8_t d[] = {0x06, 0x00, 0x0E, 0x08, 0x05, 0x20, 0xFD, 0x0D, 0x20, 0xFA};
        code.insert(code.end(), std::begin(d), std::end(d));
    }
    const uint8_t rest[] = {
        0x3E, send, 0xE0, 0x01,        // ld a,send; ldh (SB),a
        0x3E, sc, 0xE0, 0x02,          // ld a,sc; ldh (SC),a
        0xF0, 0x02, 0xCB, 0x7F, 0x20, 0xFA,  // wait: ldh a,(SC); bit 7,a; jr nz,wait
        0xF0, 0x01, 0xEA, 0x00, 0xA0,  // ldh a,(SB); ld ($A000),a
        0x18, 0xFE,                    // jr @
    };
    code.insert(code.end(), std::begin(rest), std::end(rest));
    std::copy(code.begin(), code.end(), rom.begin() + 0x150);
    return rom;
}

bool check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    return ok;
}

bool testGameBoy() {
    auto master = emu::createCore(emu::System::GB);
    auto slave = emu::createCore(emu::System::GB);
    master->loadRom(gbRom(0x42, 0x81, true));   // internal clock, after a delay
    slave->loadRom(gbRom(0x99, 0x80, false));   // external clock, waits
    if (!check(emu::linkCores(*master, *slave), "GB cores link")) return false;
    for (int i = 0; i < 30; ++i) emu::runLinkedFrame(*master, *slave);
    bool ok = check(master->saveRam().at(0) == 0x99, "GB master received the slave's byte");
    ok &= check(slave->saveRam().at(0) == 0x42, "GB slave received the master's byte");
    emu::unlinkCores(*master, *slave);

    // Without a partner, an internal-clock transfer reads FF.
    auto alone = emu::createCore(emu::System::GB);
    alone->loadRom(gbRom(0x42, 0x81, false));
    for (int i = 0; i < 30; ++i) alone->runFrame();
    ok &= check(alone->saveRam().at(0) == 0xFF, "GB with no cable reads FF");

    auto gba = emu::createCore(emu::System::GBA);
    ok &= check(!emu::linkCores(*master, *gba), "GB and GBA refuse to link");
    return ok;
}

bool testGba(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
    if (emu::detectSystem(rom, path) != emu::System::GBA) return true;  // not the GBA test ROM
    auto a = emu::createCore(emu::System::GBA);
    auto b = emu::createCore(emu::System::GBA);
    if (!a->loadRom(rom) || !b->loadRom(rom)) return check(false, "load GBA link test ROM");
    if (!check(emu::linkCores(*a, *b), "GBA cores link")) return false;
    for (int i = 0; i < 120; ++i) emu::runLinkedFrame(*a, *b);
    auto ra = a->saveRam(), rb = b->saveRam();
    auto u16at = [](const std::vector<uint8_t>& r, int i) { return r[i] | r[i + 1] << 8; };
    auto u32at = [](const std::vector<uint8_t>& r, int i) {
        return uint32_t(r[i] | r[i + 1] << 8 | r[i + 2] << 16 | uint32_t(r[i + 3]) << 24);
    };
    bool ok = check(ra[0] == 0xA5 && rb[0] == 0xA5, "GBA both sides finished");
    ok &= check(ra[1] == 1 && rb[1] == 2, "GBA player 1 is parent, player 2 is child");
    for (auto* r : {&ra, &rb}) {
        ok &= check(u16at(*r, 2) == 0x1111 && u16at(*r, 4) == 0x2222 && u16at(*r, 6) == 0xFFFF &&
                        u16at(*r, 8) == 0xFFFF,
                    "GBA multiplayer: SIOMULTI0-3 = 1111 2222 FFFF FFFF");
    }
    ok &= check(u32at(ra, 10) == 0x11223344, "GBA normal 32-bit: parent received child's word");
    ok &= check(u32at(rb, 10) == 0xAABBCCDD, "GBA normal 32-bit: child received parent's word");
    emu::unlinkCores(*a, *b);
    return ok;
}

// Two "phones", each running both linked games with the same buttons and a fixed
// clock, must produce identical pictures frame after frame.
bool testReplica(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(f)), {});
    const emu::System sys = emu::detectSystem(rom, path);
    std::unique_ptr<emu::Core> c[2][2];
    for (auto& phone : c)
        for (auto& core : phone) {
            core = emu::createCore(sys);
            if (!core || !core->loadRom(rom)) return check(false, "load ROM for replica test");
            core->setFixedClock(1741064767);
        }
    for (auto& phone : c) emu::linkCores(*phone[0], *phone[1]);
    uint32_t seed = 12345;
    bool same = true;
    int frame = 0;
    for (; frame < 900 && same; ++frame) {
        seed = seed * 1103515245u + 12345u;
        uint32_t b1 = (seed >> 16) & 0x3FF, b2 = (seed >> 6) & 0x3FF;
        for (auto& phone : c) {
            phone[0]->setButtons(b1);
            phone[1]->setButtons(b2);
            emu::runLinkedFrame(*phone[0], *phone[1]);
        }
        for (int p = 0; p < 2; ++p) {
            const uint32_t* x = c[0][p]->framebuffer();
            const uint32_t* y = c[1][p]->framebuffer();
            for (int i = 0; i < c[0][p]->width() * c[0][p]->height(); ++i) same &= x[i] == y[i];
        }
    }
    for (auto& phone : c) emu::unlinkCores(*phone[0], *phone[1]);
    std::string what = std::string("two phones stay identical for 900 frames: ") + path;
    if (!same) what += " (differs at frame " + std::to_string(frame) + ")";
    return check(same, what.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    bool ok = testGameBoy();
    if (argc > 1) ok &= testGba(argv[1]);
    for (int i = 1; i < argc; ++i) ok &= testReplica(argv[i]);
    std::printf(ok ? "Link test passed\n" : "Link test FAILED\n");
    return ok ? 0 : 1;
}
