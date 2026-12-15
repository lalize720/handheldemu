// Link cable test for two linked GBAs running this same ROM. It does one
// multiplayer transfer, then one normal-mode 32-bit transfer, and writes what it
// received to SRAM so the host test (tools/tests/link_test.cpp) can check it.
//
// SRAM layout: [0] 0xA5 when finished, [1] 1 = parent / 2 = child,
// [2..9] SIOMULTI0-3 after the multiplayer transfer (little endian),
// [10..13] SIODATA32 after the normal transfer.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define REG16(a) (*(volatile u16*)(a))
#define REG32(a) (*(volatile u32*)(a))
#define SIOMULTI(n) REG16(0x04000120 + (n) * 2)
#define SIODATA32 REG32(0x04000120)
#define SIOCNT REG16(0x04000128)
#define SIOMLT_SEND REG16(0x0400012A)
#define RCNT REG16(0x04000134)
#define REG_IF REG16(0x04000202)
#define SRAM ((volatile u8*)0x0E000000)

const char save_tag[] = "SRAM_V113";  // makes the emulator pick SRAM saves

static void wait(int n) { for (volatile int i = 0; i < n; ++i) {} }

static void wait_serial_irq(void) {
    while (!(REG_IF & 0x80)) {}
    REG_IF = 0x80;
}

int main(void) {
    (void)save_tag[0];
    RCNT = 0;
    // Multiplayer mode, 115200 baud, IRQ enable.
    SIOCNT = 0x2003 | 0x4000;
    wait(1000);
    int parent = !(SIOCNT & 0x04);
    SRAM[1] = parent ? 1 : 2;
    SIOMLT_SEND = parent ? 0x1111 : 0x2222;
    wait(20000);  // let the child get ready
    if (parent) {
        while (!(SIOCNT & 0x08)) {}  // all GBAs ready
        SIOCNT = 0x2003 | 0x4000 | 0x80;
    }
    wait_serial_irq();
    for (int i = 0; i < 4; ++i) {
        u16 v = SIOMULTI(i);
        SRAM[2 + i * 2] = (u8)v;
        SRAM[3 + i * 2] = (u8)(v >> 8);
    }

    // Normal mode, 32-bit. The child waits on the external clock; the parent clocks it.
    if (parent) {
        SIOCNT = 0x1000 | 0x4000 | 0x01;  // internal clock, 256 kHz
        SIODATA32 = 0xAABBCCDD;
        wait(40000);
        SIOCNT = 0x1000 | 0x4000 | 0x01 | 0x80;
    } else {
        SIOCNT = 0x1000 | 0x4000;  // external clock
        SIODATA32 = 0x11223344;
        SIOCNT = 0x1000 | 0x4000 | 0x80;
    }
    wait_serial_irq();
    u32 d = SIODATA32;
    for (int i = 0; i < 4; ++i) SRAM[10 + i] = (u8)(d >> (i * 8));
    SRAM[0] = 0xA5;
    for (;;) {}
}
