// HandheldEmu GBA test demo. Original code, free to share.
// Exercises: mode 0 tile backgrounds, scrolling, alpha blending, a window,
// regular + affine sprites, VBlankIntrWait, timers, DMA, Direct Sound and PSG.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed short s16;
typedef signed char s8;

#define REG16(a) (*(volatile u16*)(a))
#define REG32(a) (*(volatile u32*)(a))
#define DISPCNT REG16(0x04000000)
#define DISPSTAT REG16(0x04000004)
#define BG0CNT REG16(0x04000008)
#define BG1CNT REG16(0x0400000A)
#define BG0HOFS REG16(0x04000010)
#define BG0VOFS REG16(0x04000012)
#define BG1HOFS REG16(0x04000014)
#define WIN0H REG16(0x04000040)
#define WIN0V REG16(0x04000044)
#define WININ REG16(0x04000048)
#define WINOUT REG16(0x0400004A)
#define BLDCNT REG16(0x04000050)
#define BLDALPHA REG16(0x04000052)
#define SOUND1CNT_L REG16(0x04000060)
#define SOUND1CNT_H REG16(0x04000062)
#define SOUND1CNT_X REG16(0x04000064)
#define SOUNDCNT_L REG16(0x04000080)
#define SOUNDCNT_H REG16(0x04000082)
#define SOUNDCNT_X REG16(0x04000084)
#define DMA1SAD REG32(0x040000BC)
#define DMA1DAD REG32(0x040000C0)
#define DMA1CNT REG32(0x040000C4)
#define DMA3SAD REG32(0x040000D4)
#define DMA3DAD REG32(0x040000D8)
#define DMA3CNT REG32(0x040000DC)
#define TM0CNT_L REG16(0x04000100)
#define TM0CNT_H REG16(0x04000102)
#define KEYINPUT REG16(0x04000130)
#define IE REG16(0x04000200)
#define IME REG16(0x04000208)

#define PAL_BG ((volatile u16*)0x05000000)
#define PAL_OBJ ((volatile u16*)0x05000200)
#define VRAM ((volatile u16*)0x06000000)
#define OBJ_TILES ((volatile u32*)0x06010000)
#define OAM ((volatile u16*)0x07000000)

static inline u16 rgb(int r, int g, int b) { return (u16)(r | g << 5 | b << 10); }

static void vblank_wait(void) { __asm__ volatile("swi 0x05" ::: "r0", "r1", "r2", "r3", "memory"); }

static void dma3_copy(const void* src, volatile void* dst, u32 halfwords) {
    DMA3SAD = (u32)src;
    DMA3DAD = (u32)dst;
    DMA3CNT = halfwords | 0x80000000u;
}

struct ObjAffineSrc { s16 sx, sy; u16 angle, pad; };
static void obj_affine_set(const struct ObjAffineSrc* src, volatile void* dst) {
    register u32 r0 __asm__("r0") = (u32)src;
    register u32 r1 __asm__("r1") = (u32)dst;
    register u32 r2 __asm__("r2") = 1;
    register u32 r3 __asm__("r3") = 8;
    __asm__ volatile("swi 0x0F" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3) :: "memory");
}

// Integer division helpers the compiler expects (no libgcc here).
unsigned long long __aeabi_uidivmod(u32 n, u32 d) {
    u32 q = 0, r = 0;
    for (int i = 31; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    return (unsigned long long)r << 32 | q;
}
u32 __aeabi_uidiv(u32 n, u32 d) { return (u32)__aeabi_uidivmod(n, d); }

static u8 wave[512] __attribute__((aligned(4)));  // > one frame of samples at 16 kHz
static u16 tilebuf[16 * 4];

int main(void) {
    // ---- palettes
    PAL_BG[0] = rgb(2, 4, 10);
    for (int i = 1; i < 16; ++i) {
        PAL_BG[i] = rgb(i * 2, 31 - i * 2, 16);     // BG0 palette 0
        PAL_BG[16 + i] = rgb(31, i * 2, 0);         // BG1 palette 1
    }
    for (int i = 1; i < 16; ++i) PAL_OBJ[i] = rgb(31, 31 - i, i * 2);

    // ---- BG tiles (char block 0): tile 1 = diagonal stripes, tile 2 = ring
    for (int y = 0; y < 8; ++y) {
        u32 a = 0, b = 0;
        for (int x = 0; x < 8; ++x) {
            a |= (u32)(((x + y) & 7) + 1) << (x * 4);
            int dx = x * 2 - 7, dy = y * 2 - 7, d = dx * dx + dy * dy;
            b |= (u32)((d > 20 && d < 50) ? 9 : 0) << (x * 4);
        }
        ((volatile u32*)VRAM)[8 + y] = a;
        ((volatile u32*)VRAM)[16 + y] = b;
    }
    // BG0 map at screen block 28: checkerboard of tile 1 / empty; BG1 map at 29: rings
    for (int i = 0; i < 32 * 32; ++i) {
        int tx = i & 31, ty = i >> 5;
        VRAM[28 * 0x400 + i] = ((tx ^ ty) & 1) ? 1 : 0;
        VRAM[29 * 0x400 + i] = ((tx % 3) == 0 && (ty % 3) == 0) ? (2 | 1 << 12) : 0;
    }
    BG0CNT = (0 << 2) | (28 << 8) | 1;  // priority 1
    BG1CNT = (0 << 2) | (29 << 8) | 0;  // priority 0

    // ---- sprite tiles: a 16x16 ball (4 tiles, 1D mapping) built with DMA3
    for (int ty = 0; ty < 2; ++ty)
        for (int tx = 0; tx < 2; ++tx)
            for (int y = 0; y < 8; ++y) {
                u32 row = 0;
                for (int x = 0; x < 8; ++x) {
                    int px = tx * 8 + x, py = ty * 8 + y;
                    int dx = px * 2 - 15, dy = py * 2 - 15;
                    int d = dx * dx + dy * dy;
                    int c = d < 225 ? 1 + d / 16 : 0;
                    if (c > 15) c = 15;
                    row |= (u32)c << (x * 4);
                }
                tilebuf[((ty * 2 + tx) * 8 + y) * 2] = (u16)row;
                tilebuf[((ty * 2 + tx) * 8 + y) * 2 + 1] = (u16)(row >> 16);
            }
    dma3_copy(tilebuf, OBJ_TILES, 64);

    // hide all sprites, then set up 8 bouncing balls + 1 affine one
    for (int i = 0; i < 128; ++i) OAM[i * 4] = 0x200;
    int bx[9], by[9], vx[9], vy[9];
    for (int i = 0; i < 9; ++i) { bx[i] = 20 + i * 22; by[i] = 10 + i * 13; vx[i] = (i & 1) ? 1 : -1; vy[i] = (i & 2) ? 1 : -1; }

    // ---- window 0 around the middle: inside shows everything, outside hides BG1
    WIN0H = (60 << 8) | 180;
    WIN0V = (40 << 8) | 120;
    WININ = 0x3F;
    WINOUT = 0x3D;  // BG0, BG2, BG3, OBJ, effects (no BG1)
    BLDCNT = (1 << 1) | (1 << 6) | (1 << 8);  // BG1 over BG0, alpha
    BLDALPHA = 10 | (8 << 8);

    DISPCNT = 0x0040 | 0x0100 | 0x0200 | 0x1000 | 0x2000;  // mode 0, 1D OBJ, BG0, BG1, OBJ, WIN0

    // ---- sound: Direct Sound A from a sine-ish table via timer 0 + DMA1, PSG ch1 on A
    for (int i = 0; i < 512; ++i) {
        int t = i & 63;
        int v = t < 32 ? t * 4 - 64 : (63 - t) * 4 - 64;  // triangle
        wave[i] = (u8)(s8)v;
    }
    SOUNDCNT_X = 0x80;
    SOUNDCNT_L = 0x1177;            // PSG ch1 both sides, full volume
    SOUNDCNT_H = 0x0B06 | 0x0800;   // PSG 100%, DMA A 100% L+R, timer 0, reset FIFO
    DMA1SAD = (u32)wave;
    DMA1DAD = 0x040000A0;
    DMA1CNT = 0xB6400000u;          // enable, special timing, 32-bit, repeat, dst fixed
    TM0CNT_L = 65536 - 1024;        // ~16 kHz sample rate
    TM0CNT_H = 0x80;

    // ---- interrupts
    DISPSTAT = 0x08;  // VBlank IRQ
    IE = 1;
    IME = 1;

    u16 angle = 0;
    int px = 112, py = 72;
    u32 frame = 0;
    for (;;) {
        vblank_wait();
        ++frame;
        // Restart the sample stream each frame (the DMA source only moves forward).
        DMA1CNT = 0;
        DMA1SAD = (u32)wave;
        DMA1CNT = 0xB6400000u;

        u16 keys = (u16)~KEYINPUT;
        if (keys & 0x10) ++px;
        if (keys & 0x20) --px;
        if (keys & 0x40) --py;
        if (keys & 0x80) ++py;
        if ((keys & 1) || (frame % 60) == 1) {  // A (or once a second): PSG beep
            SOUND1CNT_L = 0;
            SOUND1CNT_H = 0xA080;           // vol 10, 50% duty
            SOUND1CNT_X = 0x8000 | 1750;    // trigger
        }

        BG0HOFS = (u16)(frame / 2);
        BG0VOFS = (u16)(frame / 3);
        BG1HOFS = (u16)(-(int)frame);

        for (int i = 0; i < 8; ++i) {
            bx[i] += vx[i]; by[i] += vy[i];
            if (bx[i] <= 0 || bx[i] >= 224) vx[i] = -vx[i];
            if (by[i] <= 0 || by[i] >= 144) vy[i] = -vy[i];
            OAM[i * 4 + 0] = (u16)(by[i] & 0xFF);                 // square, 4bpp
            OAM[i * 4 + 1] = (u16)((bx[i] & 0x1FF) | (1 << 14));  // 16x16
            OAM[i * 4 + 2] = (u16)(0 | ((i & 3) << 10));
        }
        // player-controlled affine sprite, double-size, rotating
        struct ObjAffineSrc src = {0x100, 0x100, angle, 0};
        angle += 0x200;
        obj_affine_set(&src, &OAM[3]);
        OAM[8 * 4 + 0] = (u16)((py & 0xFF) | 0x100 | 0x200);
        OAM[8 * 4 + 1] = (u16)((px & 0x1FF) | (1 << 14) | (0 << 9));
        OAM[8 * 4 + 2] = 0;
    }
}
