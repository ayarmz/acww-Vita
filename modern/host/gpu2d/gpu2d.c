// The 2D renderer (gpu2d.h): registers, VRAM mapping, the frame and line loop, windows, the compositing of the
// layers with the colour special effects, display modes and master brightness.
//
// Colours: the layers' pixels are BGR555 (the 3D layer's are 6 bits a channel); the compositing works in 6 bits a
// channel (a 5-bit channel c is 2c), as the DS's display path does, and the screens get 8 bits a channel (6-bit c is
// c << 2 | c >> 4).

#include <stdio.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include "../vita_port.h"
#include "../vita_perf.h"
#endif
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "gpu2d_internal.h"

static Engine sEngine[2];
static u32 sOut[2][SCREEN_W * SCREEN_H];
static u32 sDefer[2][SCREEN_W * SCREEN_H];
static u16 sPowCnt;       // POWCNT1
static u8 sVramCnt[9];    // VRAMCNT_A-I
#ifdef __vita__
static u32 sScreen[3][2][SCREEN_W * SCREEN_H];
static VitaHudRect sScreenHud[3][2][2];   // [buf][screen][0=clock, 1=wallet]
static VitaHudRect sVita2dPendingHud[2];
static int sScreenFront[2] = {0, 0}, sScreenBack[2] = {1, 1};
static u32 sScreenGen[2] = {1, 1};
static u32 sRegGen[2];
static u16 sEngineBankMask[2], sEngineObjBankMask[2];
uint32_t g_vita_2d_rendered[2] = {0, 0};
uint32_t g_vita_2d_skipped[2] = {0, 0};
typedef struct {
    int valid;
    int screen;
    int hblankRegs, hblankPal, hblankBackdrop;
    u16 powCnt;
    u8 vramCnt[9];
    u32 bankGen[9];
    u8 regs[REG_SIZE];
    u8 pal[0x400];
    u8 endPal[0x400];
    u8 oam[0x400];
    u16 lineBackdrop[SCREEN_H];
    u8 lineRegs[SCREEN_H][REG_SIZE];
    s32 lineRef[SCREEN_H][4];
} Vita2dLast;
static Vita2dLast sLast2d[2];
static int sFastSkipValid;
static int sLastSkipTop2d;
static u16 sLastPowCnt;
static u8 sLastVramCnt[9];
static u32 sLastRegGenEnd[2];
#else
static u32 sScreen[2][SCREEN_W * SCREEN_H];
#endif
static u32 sFrame;        // frames rendered
static int sDefer3d;      // the 3D layer left to the caller (Gpu2dFrameInput.defer3d)
static int sGpu;          // Gpu2dFrameInput.gpu: 1 record the frame for a GPU, 2 and draw it here too
static Gpu2dGpuFrame sGpuFrame;
static u8 sPalettes[GPU2D_MAX_VERSIONS][0x800], sOams[GPU2D_MAX_VERSIONS][0x800];
static u32 sDeferred[2][SCREEN_W * SCREEN_H * 2], sDeferredLines[2][SCREEN_H];  // (gpu2d_deferred)
static int sDiagnostics;  // keep what gpu2d_describe_pixel reports

void gpu2d_set_diagnostics(int on) { sDiagnostics = on; }

// ---- features seen: the frame each was first seen in, + 1 (0: not yet)
static u32 sFeatureFrame[2][F_COUNT];
static const char *const kFeatureNames[F_COUNT] = {
    "BG mode 0", "BG mode 1", "BG mode 2", "BG mode 3", "BG mode 4", "BG mode 5", "BG mode 6", "BG mode 7",
    "3D layer", "text BG 16 colours", "text BG 256 colours", "text BG extended palette", "affine BG",
    "extended BG 16-bit tiles", "extended BG tiles, extended palette", "extended BG 256-colour bitmap",
    "extended BG direct-colour bitmap", "large bitmap BG", "BG mosaic", "OBJ", "affine OBJ", "double-size OBJ",
    "256-colour OBJ", "OBJ extended palette", "bitmap OBJ", "semi-transparent OBJ", "OBJ window", "OBJ mosaic",
    "OBJ 2D tile mapping", "window 0", "window 1", "OBJ window enabled", "alpha blending", "brightness up",
    "brightness down", "master brightness up", "master brightness down", "forced blank", "display off",
    "VRAM display", "main memory display (not shown)", "display capture (not done)", "engine B off (POWCNT1)",
    "engine A off (POWCNT1)",
};
void gpu2d_feature(const Engine *e, enum Feature f) {
    if (!sFeatureFrame[e->num][f]) sFeatureFrame[e->num][f] = sFrame + 1;
}
void gpu2d_print_features(void) {
    for (int n = 0; n < 2; n++)
        for (int f = 0; f < F_COUNT; f++)
            if (sFeatureFrame[n][f])
                fprintf(stderr, "gpu2d: engine %c: %s (first in frame %u)\n", 'A' + n, kFeatureNames[f],
                        sFeatureFrame[n][f] - 1);
}

// ---- registers
void gpu2d_reset(void) {
    memset(sEngine, 0, sizeof sEngine);
    sEngine[0].out = sOut[0];
    sEngine[0].defer = sDefer[0];
    sEngine[1].num = 1;
    sEngine[1].out = sOut[1];
    sEngine[1].defer = sDefer[1];
    memset(sOut, 0, sizeof sOut);
    memset(sDefer, 0, sizeof sDefer);
    sPowCnt = 0;
    memset(sVramCnt, 0, sizeof sVramCnt);
    memset(sScreen, 0, sizeof sScreen);
#ifdef __vita__
    memset(sScreenHud, 0, sizeof sScreenHud);
    memset(sVita2dPendingHud, 0, sizeof sVita2dPendingHud);
    sScreenFront[0] = sScreenFront[1] = 0;
    sScreenBack[0] = sScreenBack[1] = 1;
    sScreenGen[0] = sScreenGen[1] = 1;
    sRegGen[0] = sRegGen[1] = 0;
    memset(sLast2d, 0, sizeof sLast2d);
    sFastSkipValid = 0;
#endif
    sFrame = 0;
}

// a write to BGxX / BGxY (BG2: 0x28-0x2f, BG3: 0x38-0x3f) reloads the internal reference point for the next line
static void engine_write8(Engine *e, u32 off, u8 value) {
#ifdef __vita__
    if (e->regs[off] != value || (off & ~0x17u) == 0x28) sRegGen[e->num]++;
#endif
    e->regs[off] = value;
    if ((off & ~0x17u) == 0x28) e->refWritten[off >> 4 & 1] |= (u8)(1 << (off >> 2 & 1));
}
void gpu2d_write8(uint32_t addr, uint8_t value) {
    if (addr >= 0x04000000 && addr < 0x04000000 + REG_SIZE) engine_write8(&sEngine[0], addr - 0x04000000, value);
    else if (addr >= 0x04001000 && addr < 0x04001000 + REG_SIZE) engine_write8(&sEngine[1], addr - 0x04001000, value);
    else if (addr == 0x04000304) sPowCnt = (u16)((sPowCnt & 0xff00) | value);
    else if (addr == 0x04000305) sPowCnt = (u16)((sPowCnt & 0x00ff) | value << 8);
    else if (addr >= 0x04000240 && addr <= 0x04000246) sVramCnt[addr - 0x04000240] = value;
    else if (addr == 0x04000248 || addr == 0x04000249) sVramCnt[addr - 0x04000248 + 7] = value;
}
void gpu2d_write16(uint32_t addr, uint16_t value) {
    u32 off = addr - 0x04000000u;
    if (off < 0x2000u && (off & 0xfffu) < REG_SIZE && !(off & 1u)) {
        Engine *e = &sEngine[off >> 12];
        off &= 0xfffu;
        u8 b0 = (u8)value, b1 = (u8)(value >> 8);
#ifdef __vita__
        if (e->regs[off] != b0 || e->regs[off + 1] != b1 || (off & ~0x17u) == 0x28u) sRegGen[e->num]++;
#endif
        e->regs[off] = b0;
        e->regs[off + 1] = b1;
        if ((off & ~0x17u) == 0x28u) e->refWritten[off >> 4 & 1] |= (u8)(1 << (off >> 2 & 1));
        return;
    }
    gpu2d_write8(addr, (u8)value);
    gpu2d_write8(addr + 1, (u8)(value >> 8));
}
void gpu2d_write32(uint32_t addr, uint32_t value) {
    gpu2d_write16(addr, (u16)value);
    gpu2d_write16(addr + 2, (u16)(value >> 16));
}
uint32_t gpu2d_read32(uint32_t addr) {
    if (addr >= 0x04000000 && addr + 4 <= 0x04000000 + REG_SIZE) return reg32(&sEngine[0], addr - 0x04000000);
    if (addr >= 0x04001000 && addr + 4 <= 0x04001000 + REG_SIZE) return reg32(&sEngine[1], addr - 0x04001000);
    if (addr == 0x04000304) return sPowCnt;
    if (addr == 0x04000240) return sVramCnt[0] | sVramCnt[1] << 8 | sVramCnt[2] << 16 | (u32)sVramCnt[3] << 24;
    if (addr == 0x04000244) return sVramCnt[4] | sVramCnt[5] << 8 | sVramCnt[6] << 16;
    if (addr == 0x04000248) return sVramCnt[7] | sVramCnt[8] << 8;
    return 0;
}

// ---- VRAM: which bank shows where (VRAMCNT: bit 7 enable, bits 0-2 MST, bits 3-4 offset)
//   bank  MST 0  1                      2                 3          4               5
//   A, B  LCDC   A BG 128K*ofs          A OBJ 128K*ofs.0  (texture)
//   C     LCDC   A BG 128K*ofs          (ARM7)            (texture)  B BG
//   D     LCDC   A BG 128K*ofs          (ARM7)            (texture)  B OBJ
//   E     LCDC   A BG 0                 A OBJ 0           (tex pal)  A BG ext pal
//   F, G  LCDC   A BG 16K*ofs.0+64K*ofs.1, A OBJ the same (tex pal)  A BG ext pal slots 2*ofs.0+  A OBJ ext pal
//   H     LCDC   B BG 0                 B BG ext pal
//   I     LCDC   B BG 0x8000            B OBJ 0           B OBJ ext pal
// (A and B, H and I have 2-bit MSTs.) The small banks repeat in the areas: F and G 32 KB further on, H (B BG) 64 KB
// further on, I (B BG) at 0x8000, 0xc000, 0x18000 and 0x1c000, I (B OBJ) all over the 128 KB. Where banks overlap, the engine reads what they hold OR-ed
// together.
static const u32 kBankSize[9] = {0x20000, 0x20000, 0x20000, 0x20000, 0x10000, 0x4000, 0x4000, 0x8000, 0x4000};
static const u8 kZeroGranule[GRANULE];
enum { AREA_A_BG, AREA_A_OBJ, AREA_B_BG, AREA_B_OBJ, AREA_A_BGEXT, AREA_A_OBJEXT, AREA_B_BGEXT, AREA_B_OBJEXT,
       AREA_NONE };
static u8 sOverlap[32 + 16 + 8 + 8 + 10][GRANULE];  // composites of overlapping banks (one per granule or slot)
static int sOverlapUsed;

// gran[i] |= src (one 16 KB granule, or 8 KB for an extended palette slot)
static void map_piece(const u8 **slot, const u8 *src, u32 size) {
    if (!*slot) { *slot = src; return; }
    if (sOverlapUsed == (int)(sizeof sOverlap / sizeof sOverlap[0])) return;
    u8 *c = sOverlap[sOverlapUsed++];
    for (u32 i = 0; i < size; i++) c[i] = (*slot)[i] | src[i];
    *slot = c;
}

// the places a bank shows again at, after its first (offsets from it; 0 ends the list)
static const u32 kMirrorFG[] = {0x8000, 0}, kMirrorH[] = {0x10000, 0}, kMirrorIBg[] = {0x4000, 0x10000, 0x14000, 0},
                 kMirrorIObj[] = {0x4000, 0x8000, 0xc000, 0x10000, 0x14000, 0x18000, 0x1c000, 0}, kMirrorNone[] = {0};

// where bank i shows under control value c: the area, the offset in it, and its repeats
static int bank_target(int i, u8 c, u32 *ofs, const u32 **mirrors) {
    if (!(c & 0x80)) return AREA_NONE;
    u32 o = c >> 3 & 3, mst = c & ((i < 2 || i > 6) ? 3 : 7);
    *ofs = 0;
    *mirrors = kMirrorNone;
    if ((i == 5 || i == 6) && (mst == 1 || mst == 2)) *mirrors = kMirrorFG;
    else if (i == 7 && mst == 1) *mirrors = kMirrorH;
    else if (i == 8 && mst == 1) *mirrors = kMirrorIBg;
    else if (i == 8 && mst == 2) *mirrors = kMirrorIObj;
    switch (i) {
    case 0: case 1:
        if (mst == 1) { *ofs = 0x20000 * o; return AREA_A_BG; }
        if (mst == 2) { *ofs = 0x20000 * (o & 1); return AREA_A_OBJ; }
        break;
    case 2: case 3:
        if (mst == 1) { *ofs = 0x20000 * o; return AREA_A_BG; }
        if (mst == 4) return i == 2 ? AREA_B_BG : AREA_B_OBJ;
        break;
    case 4:
        if (mst == 1) return AREA_A_BG;
        if (mst == 2) return AREA_A_OBJ;
        if (mst == 4) return AREA_A_BGEXT;
        break;
    case 5: case 6:
        if (mst == 1 || mst == 2) { *ofs = 0x4000 * (o & 1) + 0x10000 * (o >> 1); return mst == 1 ? AREA_A_BG : AREA_A_OBJ; }
        if (mst == 4) { *ofs = 0x4000 * (o & 1); return AREA_A_BGEXT; }
        if (mst == 5) return AREA_A_OBJEXT;
        break;
    case 7:
        if (mst == 1) return AREA_B_BG;
        if (mst == 2) return AREA_B_BGEXT;
        break;
    case 8:
        if (mst == 1) { *ofs = 0x8000; return AREA_B_BG; }
        if (mst == 2) return AREA_B_OBJ;
        if (mst == 3) return AREA_B_OBJEXT;
        break;
    }
    return AREA_NONE;
}

static void map_vram(const Gpu2dFrameInput *in) {
    Engine *a = &sEngine[0], *b = &sEngine[1];
    const u8 *gran[4][32] = {{0}};  // A BG, A OBJ, B BG, B OBJ
    const u8 *ext[4][4] = {{0}};    // A BG ext slots, A OBJ ext, B BG ext slots, B OBJ ext
    static const u32 kAreaSize[4] = {0x80000, 0x40000, 0x20000, 0x20000};
    sOverlapUsed = 0;
#ifdef __vita__
    sEngineBankMask[0] = sEngineBankMask[1] = 0;
    sEngineObjBankMask[0] = sEngineObjBankMask[1] = 0;
#endif
    for (int i = 0; i < 9; i++) {
        u32 ofs;
        const u32 *mirrors;
        int area = bank_target(i, sVramCnt[i], &ofs, &mirrors);
        if (area == AREA_NONE) continue;
#ifdef __vita__
        if (area == AREA_A_BG || area == AREA_A_BGEXT) sEngineBankMask[0] |= (u16)(1u << i);
        else if (area == AREA_A_OBJ || area == AREA_A_OBJEXT) { sEngineBankMask[0] |= (u16)(1u << i); sEngineObjBankMask[0] |= (u16)(1u << i); }
        else if (area == AREA_B_BG || area == AREA_B_BGEXT) sEngineBankMask[1] |= (u16)(1u << i);
        else if (area == AREA_B_OBJ || area == AREA_B_OBJEXT) { sEngineBankMask[1] |= (u16)(1u << i); sEngineObjBankMask[1] |= (u16)(1u << i); }
#endif
        const u8 *bank = in->bank[i];
        if (area <= AREA_B_OBJ) {
            for (int k = -1; k < 0 || mirrors[k]; k++)
                for (u32 o = 0; o < kBankSize[i]; o += GRANULE) {
                    u32 at = ofs + (k < 0 ? 0 : mirrors[k]) + o;
                    if (at < kAreaSize[area]) map_piece(&gran[area][at >> GRANULE_SHIFT], bank + o, GRANULE);
                }
        } else if (area == AREA_A_BGEXT || area == AREA_B_BGEXT) {
            // 8 KB slots: E and H hold all four (their first 32 KB), F and G two (from slot 2 * offset bit 0)
            u32 first = ofs / 0x2000, n = kBankSize[i] >= 0x8000 ? 4 : 2;
            for (u32 s = 0; s < n && first + s < 4; s++)
                map_piece(&ext[area - AREA_A_BGEXT][first + s], bank + s * 0x2000, 0x2000);
        } else {
            map_piece(&ext[area - AREA_A_BGEXT][0], bank, 0x2000);
        }
    }
    for (int n = 0; n < 32; n++) {
        a->bgGran[n] = gran[0][n] ? gran[0][n] : kZeroGranule;
        if (n < 16) a->objGran[n] = gran[1][n] ? gran[1][n] : kZeroGranule;
        if (n < 16) b->bgGran[n] = gran[2][n & 7] ? gran[2][n & 7] : kZeroGranule;
        if (n < 16) b->objGran[n] = gran[3][n & 7] ? gran[3][n & 7] : kZeroGranule;
    }
    a->bgMask = 0x7ffff; a->objMask = 0x3ffff;
    b->bgMask = 0x1ffff; b->objMask = 0x1ffff;
    for (int s = 0; s < 4; s++) { a->bgExtPal[s] = ext[0][s]; b->bgExtPal[s] = ext[2][s]; }
    a->objExtPal = ext[1][0];
    b->objExtPal = ext[3][0];
}

// bank i (A-D) if it is mapped to the LCDC (for the VRAM display), else NULL
static const u8 *lcdc_bank(const Gpu2dFrameInput *in, int i) {
    return (sVramCnt[i] & 0x87) == 0x80 ? in->bank[i] : NULL;
}

// ---- windows: per pixel the layers shown and whether effects apply (WININ / WINOUT bits 0-5)
// Each of the two rectangular windows has an "inside vertically" and an "inside horizontally" flag. At the start of
// every line (all 263, the line number taken modulo 256) the vertical flag is cleared when the line is Y2, else set
// when it is Y1; along a drawn line the horizontal flag is cleared at X2, else set at X1. The flags keep their state
// across lines and frames, so X1 > X2 or Y1 > Y2 wrap around, and a window whose coordinates change starts from the
// state the old ones left.
static void window_vertical_regs(u8 winActive[2], const u8 *regs, int line) {
    for (int w = 0; w < 2; w++) {
        u32 off = w ? REG_WIN1V : REG_WIN0V;
        u16 v = (u16)(regs[off] | (regs[off + 1] << 8));
        if ((line & 0xff) == (v & 0xff)) winActive[w] &= ~1;
        else if ((line & 0xff) == (v >> 8)) winActive[w] |= 1;
    }
}
static void window_vertical(Engine *e, int line) {
    window_vertical_regs(e->winActive, e->regs, line);
}
static void window_line(Engine *e, const ObjLine *obj, u8 *mask) {
    u32 dispcnt = reg32(e, REG_DISPCNT);
    if (!(dispcnt & 0xe000)) { memset(mask, 0x3f, SCREEN_W); return; }
    u16 winin = reg16(e, REG_WININ), winout = reg16(e, REG_WINOUT);
    memset(mask, winout & 0x3f, SCREEN_W);
    if (dispcnt & 0x8000) {
        gpu2d_feature(e, F_WINOBJ);
        for (int x = 0; x < SCREEN_W; x++)
            if (obj->window[x]) mask[x] = winout >> 8 & 0x3f;
    }
    for (int w = 1; w >= 0; w--) {  // (window 0 over window 1)
        if (!(dispcnt & 0x2000u << w)) continue;
        gpu2d_feature(e, w ? F_WIN1 : F_WIN0);
        u16 h = reg16(e, w ? REG_WIN1H : REG_WIN0H);
        int x1 = h >> 8, x2 = h & 0xff;
        u8 in = (u8)(winin >> (8 * w) & 0x3f);
        for (int x = 0; x < SCREEN_W; x++) {
            if (x == x2) e->winActive[w] &= ~2;
            else if (x == x1) e->winActive[w] |= 2;
            if (e->winActive[w] == 3) mask[x] = in;
        }
    }
}

// window_line's effect on the windows' horizontal flags, without drawing (Gpu2dFrameInput.gpu): along the line the
// flag is cleared at X2, else set at X1, so at its end the later of the two decides (X2 at the same place)
static void window_advance(Engine *e) {
    u32 dispcnt = reg32(e, REG_DISPCNT);
    if (!(dispcnt & 0xe000)) return;
    for (int w = 0; w < 2; w++) {
        if (!(dispcnt & 0x2000u << w)) continue;
        u16 h = reg16(e, w ? REG_WIN1H : REG_WIN0H);
        if ((h & 0xff) >= h >> 8) e->winActive[w] &= ~2;
        else e->winActive[w] |= 2;
    }
}

// ---- colours (6 bits a channel: r | g << 8 | b << 16)
static inline u32 rgb6(u16 c) {
    return (u32)(c & 0x1f) << 1 | (u32)(c >> 5 & 0x1f) << 9 | (u32)(c >> 10 & 0x1f) << 17;
}
static inline u32 chan(u32 c, int i) { return c >> (8 * i) & 0x3f; }
static inline u32 pack(u32 r, u32 g, u32 b) { return r | g << 8 | b << 16; }
// alpha blending: (a * eva + b * evb) / 16, rounded, at most 63
static u32 blend(u32 a, u32 b, u32 eva, u32 evb) {
    u32 o[3];
    for (int i = 0; i < 3; i++) {
        u32 v = (chan(a, i) * eva + chan(b, i) * evb + 8) >> 4;
        o[i] = v > 63 ? 63 : v;
    }
    return pack(o[0], o[1], o[2]);
}
// the 3D layer over a 2nd target: by the 3D pixel's alpha (0-31), (a * (alpha + 1) + b * (31 - alpha)) / 32, rounded
static u32 blend3d(u32 a, u32 b, u32 alpha) {
    u32 eva = alpha + 1, evb = 31 - alpha, o[3];
    for (int i = 0; i < 3; i++) o[i] = (chan(a, i) * eva + chan(b, i) * evb + 16) >> 5;
    return pack(o[0], o[1], o[2]);
}
// brightness up and down by ev / 16, with the rounding bias of BLDY (8, 7) or MASTER_BRIGHT (0, 15)
static u32 brighten(u32 c, u32 ev, u32 bias) {
    u32 o[3];
    for (int i = 0; i < 3; i++) o[i] = chan(c, i) + (((63 - chan(c, i)) * ev + bias) >> 4);
    return pack(o[0], o[1], o[2]);
}
static u32 darken(u32 c, u32 ev, u32 bias) {
    u32 o[3];
    for (int i = 0; i < 3; i++) o[i] = chan(c, i) - ((chan(c, i) * ev + bias) >> 4);
    return pack(o[0], o[1], o[2]);
}

// ---- OBJ mosaic
// horizontally, when a line is composited: an OBJ mosaic pixel next to one shows that one's colour, but for the
// first pixel of each block (MOSAIC bits 8-11 + 1 pixels wide from the screen's left)
static void obj_mosaic_x(const Engine *e, ObjLine *obj) {
    int w = (reg16(e, REG_MOSAIC) >> 8 & 15) + 1;
    if (w == 1) return;
    int last = 0;
    for (int x = 1; x < SCREEN_W; x++) {
        if (!(obj->mosaic[last] && obj->mosaic[x]) || x % w == 0) { last = x; continue; }
        obj->value[x] = obj->value[last];
        obj->source[x] = obj->source[last];
        obj->prio[x] = obj->prio[last];
        obj->kind[x] = obj->kind[last];
        obj->alpha[x] = obj->alpha[last];
        obj->index[x] = obj->index[last];
    }
}
// vertically, after each line: every MOSAIC bits 12-15 + 1 lines, the next line becomes the one mosaic OBJs show
static void obj_mosaic_y(Engine *e, int line) {
    int h = reg16(e, REG_MOSAIC) >> 12 & 15;
    if (e->objMosaicCount == h) { e->objMosaicCount = 0; e->objMosaicLine = line + 1; }
    else e->objMosaicCount = (e->objMosaicCount + 1) & 15;
}

// ---- compositing one line of an engine's BG and OBJ layers
// an OBJ pixel's BGR555 colour: the palettes as DISPCNT bit 31 selects now (a pixel prepared for the extended
// palette shows its low 8 bits in the standard palette when it is off)
static u16 obj_color(const Engine *e, u32 dispcnt, const ObjLine *obj, int x) {
    switch (obj->source[x]) {
    case OBJ_SRC_DIRECT: return obj->value[x];
    case OBJ_SRC_EXTPAL:
        if (dispcnt & 1u << 31) return e->objExtPal ? pal16(e->objExtPal, obj->value[x] & 0xfffu) : 0;
        /* fall through */
    case OBJ_SRC_PALETTE: return pal16(e->palette + 0x200, obj->value[x] & 0xffu);
    }
    return 0;
}

enum { DBG_3D = 6 };  // (dbgTop / dbgBelow: LAYER_* or the 3D layer)
enum { EFF_NONE, EFF_ALPHA, EFF_UP, EFF_DOWN, EFF_SEMI_OBJ, EFF_BITMAP_OBJ, EFF_3D };

// gpu2d.h gpu2d_deferred's word 1 for a pixel where the 3D layer could show: `at` 0 if it would be the top layer, 1
// if one is in front of it (col0 / lay0: the front layer, else the layer below it - the top layer when the 3D layer's
// pixel is transparent)
static inline u32 pack18(u32 c) { return (c & 0x3f) | (c >> 8 & 0x3f) << 6 | (c >> 16 & 0x3f) << 12; }
static u32 deferred_3d(const ObjLine *obj, int x, int at, u32 col0, u8 lay0, int effOk, u32 first, u32 second,
                       u32 effect, u32 eva, u32 evb, u32 evy) {
    enum { KIND_C = 1u << 30, KIND_BLEND = 2u << 30, KIND_TOP = 3u << 30 };
    int below3d = second & 1;  // (the 3D layer is BG0)
    if (at == 1) {
        if (lay0 == LAYER_OBJ && obj->kind[x] != OBJ_NORMAL) {
            if (!below3d) return KIND_C | pack18(col0);
            u32 a = obj->kind[x] == OBJ_BITMAP ? obj->alpha[x] + 1u : eva, b = obj->kind[x] == OBJ_BITMAP ? 15u - obj->alpha[x] : evb;
            return KIND_BLEND | pack18(col0) | a << 18 | b << 23;
        }
        if (effOk && ((first >> lay0) & 1)) {
            if (effect == 1 && below3d) return KIND_BLEND | pack18(col0) | eva << 18 | evb << 23;
            if (effect == 2) return KIND_C | pack18(brighten(col0, evy, 8));
            if (effect == 3) return KIND_C | pack18(darken(col0, evy, 7));
        }
        return KIND_C | pack18(col0);
    }
    if ((second >> lay0) & 1) return KIND_TOP | pack18(col0) | 1u << 28;
    if (effOk && (first & 1) && (effect == 2 || effect == 3)) return KIND_TOP | evy << 18 | effect << 28;
    return KIND_TOP;
}

static void compose_line(Engine *e, int line, const u32 *line3d, u32 *dst) {
    u32 dispcnt = reg32(e, REG_DISPCNT);
    const ObjLine *obj = &e->obj;
    int hasWin = (dispcnt & 0xe000u) != 0;
    u8 mask[SCREEN_W];
    if (hasWin) window_line(e, obj, mask);
    if ((dispcnt & 0x1000u) && ((reg16(e, REG_MOSAIC) >> 8) & 15)) obj_mosaic_x(e, &e->obj);
    int has3d = e->num == 0 && (dispcnt & 8) && (dispcnt & 0x100) && line3d;
    // the 3D layer deferred: composited as if its pixels were transparent, and where one could show, how it would
    int defer3d = e->num == 0 && (dispcnt & 8) && (dispcnt & 0x100) && sDefer3d;
    if (has3d || defer3d) gpu2d_feature(e, F_3D);
    u32 *defer = e->defer + line * SCREEN_W;
    s32 hofs3d = reg16(e, REG_BGHOFS) & 0x1ff;
    if (hofs3d & 0x100) hofs3d -= 0x200;
    // the layers front to back: at each priority the OBJs, then BG0-3 (OBJ_ORDER stands for the OBJs, whose
    // priority is per pixel)
    enum { OBJ_ORDER = 4 + 4 };
    u8 order[4 * 5];
    int layers = 0;
    for (u32 p = 0; p < 4; p++) {
        if (dispcnt & 0x1000) order[layers++] = (u8)(OBJ_ORDER + p);
        for (int n = 0; n < 4; n++)
            if ((reg16(e, REG_BGCNT + 2 * n) & 3) == p && (dispcnt & 0x100u << n)) order[layers++] = (u8)n;
    }
    u16 bldcnt = reg16(e, REG_BLDCNT), bldalpha = reg16(e, REG_BLDALPHA);
    u32 effect = bldcnt >> 6 & 3, first = bldcnt & 0x3f, second = bldcnt >> 8 & 0x3f;
    u32 eva = bldalpha & 0x1f, evb = bldalpha >> 8 & 0x1f, evy = reg16(e, REG_BLDY) & 0x1f;
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    if (evy > 16) evy = 16;
#ifdef __vita__
    u32 backdrop = rgb6(e->hasBackdropOverride ? e->backdropOverride : pal16(e->palette, 0));
#else
    u32 backdrop = rgb6(pal16(e->palette, 0));
#endif
#ifdef ACWW_VITAGL_RENDER
    // Fast path: no windows, no color special effect, no deferred 3D (most scanlines in gameplay)
    if (!hasWin && effect == 0 && !defer3d && !sDiagnostics) {
        const u32 bdOut = backdrop | 0xff000000u;
        for (int x = 0; x < SCREEN_W; x++) {
            u32 col0 = backdrop;
            u8 lay0 = LAYER_BACKDROP;
            int is3d0 = 0;
            int k = 0;
            for (; k < layers; k++) {
                int n = order[k];
                if (n >= OBJ_ORDER) {
                    if (obj->source[x] && obj->prio[x] == n - OBJ_ORDER) {
                        col0 = rgb6(obj_color(e, dispcnt, obj, x));
                        lay0 = LAYER_OBJ;
                        k++;
                        break;
                    }
                } else if (n == 0 && has3d) {
                    s32 sx = x + hofs3d;
                    if (sx >= 0 && sx < SCREEN_W) {
                        is3d0 = 1;
                        lay0 = LAYER_BG0;
                        break;
                    }
                } else if (e->bg[n][x] & PIX_OPAQUE) {
                    col0 = rgb6(e->bg[n][x]);
                    lay0 = (u8)n;
                    break;
                }
            }
            if (is3d0) {
                dst[x] = 0;
                continue;
            }
            if (lay0 == LAYER_OBJ && obj->kind[x] != OBJ_NORMAL) {
                // Semi-transparent or bitmap OBJ: find second layer
                u32 col1 = backdrop;
                u8 lay1 = LAYER_BACKDROP;
                int is3d1 = 0;
                for (; k < layers; k++) {
                    int n = order[k];
                    if (n >= OBJ_ORDER) continue;
                    if (n == 0 && has3d) {
                        s32 sx = x + hofs3d;
                        if (sx >= 0 && sx < SCREEN_W) { is3d1 = 1; lay1 = LAYER_BG0; break; }
                    } else if (e->bg[n][x] & PIX_OPAQUE) {
                        col1 = rgb6(e->bg[n][x]);
                        lay1 = (u8)n;
                        break;
                    }
                }
                if ((second >> lay1) & 1) {
                    if (obj->kind[x] == OBJ_BITMAP) {
                        if (is3d1) dst[x] = col0 | ((((obj->alpha[x] + 1u) * 255u) >> 4) << 24);
                        else dst[x] = blend(col0, col1, obj->alpha[x] + 1u, 15u - obj->alpha[x]) | 0xff000000u;
                    } else {
                        if (is3d1) dst[x] = col0 | (((eva * 255u) >> 4) << 24);
                        else dst[x] = blend(col0, col1, eva, evb) | 0xff000000u;
                    }
                    continue;
                }
            }
            dst[x] = (lay0 == LAYER_BACKDROP) ? bdOut : (col0 | 0xff000000u);
        }
        return;
    }
#endif
    u32 effectsUsed = 0;  // (1 << EFF_*)
    for (int x = 0; x < SCREEN_W; x++) {
        // the two front layers at x (the backdrop behind all)
        u32 col[2] = {backdrop, backdrop};
        u8 lay[2] = {LAYER_BACKDROP, LAYER_BACKDROP};  // (the 3D layer: LAYER_BG0 with is3d)
        int is3d[2] = {0, 0}, found = 0, at3d = -1;
        u32 alpha3d = 0;
        u8 m = hasWin ? mask[x] : 0x3fu;
        for (int k = 0; k < layers && found < 2; k++) {
            int n = order[k];
            if (n >= OBJ_ORDER) {
                if ((m & 0x10) && obj->source[x] && obj->prio[x] == n - OBJ_ORDER) {
                    col[found] = rgb6(obj_color(e, dispcnt, obj, x));
                    lay[found++] = LAYER_OBJ;
                }
            } else if (!(m & 1 << n)) {
                continue;
            } else if (n == 0 && defer3d) {
                s32 sx = x + hofs3d;
                if (sx >= 0 && sx < SCREEN_W && at3d < 0) at3d = found;
            } else if (n == 0 && has3d) {
                s32 sx = x + hofs3d;
                if (sx < 0 || sx >= SCREEN_W) continue;
                u32 c = line3d[sx];
                if (!(c >> 24 & 0x1f)) continue;
                if (!found) alpha3d = c >> 24 & 0x1f;
                is3d[found] = 1;
                col[found] = c & 0x3f3f3f;
                lay[found++] = LAYER_BG0;
            } else if (e->bg[n][x] & PIX_OPAQUE) {
                col[found] = rgb6(e->bg[n][x]);
                lay[found++] = (u8)n;
            }
        }
        if (!found) lay[1] = LAYER_NONE;  // (the backdrop is the top: nothing below it to blend with)
        // the colour special effect: semi-transparent and bitmap OBJs and the 3D layer blend with a 2nd target below
        // them (BLDCNT bits 8-13) whatever the effect, others as BLDCNT says where the window's bit 5 enables it
        u32 out = col[0], eff = EFF_NONE;
#ifdef ACWW_VITAGL_RENDER
        u32 outA = 0xffu;
#endif
        int effOk = m & 0x20, below2nd = (second >> lay[1]) & 1;
        if (lay[0] == LAYER_OBJ && obj->kind[x] != OBJ_NORMAL && below2nd) {
            if (obj->kind[x] == OBJ_BITMAP) {
#ifdef ACWW_VITAGL_RENDER
                if (is3d[1]) { out = col[0]; outA = ((obj->alpha[x] + 1u) * 255u) >> 4; }
                else
#endif
                out = blend(col[0], col[1], obj->alpha[x] + 1u, 15u - obj->alpha[x]);
                eff = EFF_BITMAP_OBJ;
            } else {
#ifdef ACWW_VITAGL_RENDER
                if (is3d[1]) { out = col[0]; outA = (eva * 255u) >> 4; }
                else
#endif
                out = blend(col[0], col[1], eva, evb);
                eff = EFF_SEMI_OBJ;
            }
#ifdef ACWW_VITAGL_RENDER
        } else if (is3d[0]) {
            out = 0;
            outA = 0;
            if (effOk && ((first >> lay[0]) & 1)) {
                if (effect == 2 && evy) { out = 0x3f3f3fu; outA = (evy * 255u) >> 4; eff = EFF_UP; }
                else if (effect == 3 && evy) { out = 0; outA = (evy * 255u) >> 4; eff = EFF_DOWN; }
            }
            if (below2nd) eff = EFF_3D;
#else
        } else if (is3d[0] && below2nd) {
            out = blend3d(col[0], col[1], alpha3d);
            eff = EFF_3D;
#endif
        } else if (effOk && ((first >> lay[0]) & 1)) {
#ifdef ACWW_VITAGL_RENDER
            if (effect == 1 && below2nd) {
                if (is3d[1]) { out = col[0]; outA = (eva * 255u) >> 4; }
                else out = blend(col[0], col[1], eva, evb);
                eff = EFF_ALPHA;
            }
#else
            if (effect == 1 && below2nd) { out = blend(col[0], col[1], eva, evb); eff = EFF_ALPHA; }
#endif
            else if (effect == 2) { out = brighten(col[0], evy, 8); eff = EFF_UP; }
            else if (effect == 3) { out = darken(col[0], evy, 7); eff = EFF_DOWN; }
        }
        effectsUsed |= 1u << eff;
#ifdef ACWW_VITAGL_RENDER
        dst[x] = out | (outA << 24);
#else
        dst[x] = out;
#endif
        if (defer3d) defer[x] = at3d < 0 ? 0 : deferred_3d(obj, x, at3d, col[0], lay[0], effOk, first, second, effect,
                                                         eva, evb, evy);
#ifndef __vita__
        if (sDiagnostics) {
            int at = line * SCREEN_W + x;
            e->dbgTop[at] = is3d[0] ? DBG_3D : lay[0];
            e->dbgBelow[at] = is3d[1] ? DBG_3D : lay[1];
            e->dbgEffect[at] = (u8)eff;
            e->dbgObj[at] = obj->index[x];
            e->dbgAlpha[at] = (u8)(is3d[0] ? alpha3d : obj->alpha[x]);
            e->dbgTopColor[at] = col[0];
            e->dbgBelowColor[at] = col[1];
        }
#endif
    }
    if (effectsUsed & (1u << EFF_ALPHA | 1u << EFF_SEMI_OBJ | 1u << EFF_BITMAP_OBJ | 1u << EFF_3D)) gpu2d_feature(e, F_ALPHA);
    if (effectsUsed & 1u << EFF_UP) gpu2d_feature(e, F_BRIGHT_UP);
    if (effectsUsed & 1u << EFF_DOWN) gpu2d_feature(e, F_BRIGHT_DOWN);
}

// one line of an engine's picture: the display mode (DISPCNT bits 16-17), then master brightness
static void render_line(Engine *e, const Gpu2dFrameInput *in, int line) {
    u32 dispcnt = reg32(e, REG_DISPCNT), *dst = e->out + line * SCREEN_W;
    if (sGpu == 1) {  // (drawn by the GPU: only the state that goes from line to line, as below)
        e->lineInfo[line] = reg16(e, REG_MASTER_BRIGHT) | (u32)(reg16(e, REG_BGHOFS) & 0x1ff) << 16;
        if (e->num == 1 && !(sPowCnt & 0x200)) return;
        if (!(dispcnt & 0x80)) window_advance(e);
        obj_mosaic_y(e, line);
        return;
    }
#ifndef __vita__
    if (sDiagnostics) {  // (compose_line sets them)
        memset(e->dbgTop + line * SCREEN_W, LAYER_NONE, SCREEN_W);
        memset(e->dbgEffect + line * SCREEN_W, EFF_NONE, SCREEN_W);
    }
#endif
    u32 *defer = e->defer + line * SCREEN_W;
    if (sDefer3d) {  // (compose_line sets them where the 3D layer can show)
        memset(defer, 0, SCREEN_W * sizeof *defer);
        e->lineInfo[line] = 0;
    }
    if (e->num == 1 && !(sPowCnt & 0x200)) {  // engine B switched off (POWCNT1 bit 9): white, no brightness
        gpu2d_feature(e, F_ENGINE_B_OFF);
        for (int x = 0; x < SCREEN_W; x++) dst[x] = 0xff3f3f3fu;
        return;
    }
    if (e->num == 0 && !(sPowCnt & 2)) gpu2d_feature(e, F_ENGINE_A_OFF);
    if (e->num == 0 && (reg32(e, REG_DISPCAPCNT) & 1u << 31)) gpu2d_feature(e, F_CAPTURE);
    gpu2d_feature(e, (enum Feature)(F_MODE0 + (dispcnt & 7)));
    // the BG and OBJ picture is made whatever the display mode (the windows' state advances with it)
    u32 composed[SCREEN_W];
    if (dispcnt & 0x80) {  // forced blank: white
        gpu2d_feature(e, F_FORCED_BLANK);
        for (int x = 0; x < SCREEN_W; x++) composed[x] = 0xff3f3f3fu;
    } else {
        for (int n = 0; n < 4; n++) gpu2d_render_bg_line(e, n, line);
        compose_line(e, line, in->lines3d ? in->lines3d + line * SCREEN_W : NULL, composed);
    }
    obj_mosaic_y(e, line);
    u32 mode = dispcnt >> 16 & (e->num ? 1 : 3);
    if (sDefer3d && mode != 1) memset(defer, 0, SCREEN_W * sizeof *defer);
    if (mode == 1) {
        memcpy(dst, composed, sizeof composed);
    } else if (mode == 0) {  // display off: white, no brightness
        gpu2d_feature(e, F_DISPLAY_OFF);
        for (int x = 0; x < SCREEN_W; x++) dst[x] = 0xff3f3f3fu;
        return;
    } else if (mode == 2) {  // VRAM display: bank A-D (DISPCNT bits 18-19) as direct colours, if mapped to the LCDC
        gpu2d_feature(e, F_DISPLAY_VRAM);
        const u8 *bank = lcdc_bank(in, dispcnt >> 18 & 3);
        for (int x = 0; x < SCREEN_W; x++) dst[x] = (bank ? rgb6(pal16(bank, (u32)(line * SCREEN_W + x))) : 0) | 0xff000000u;
    } else {  // main memory display (fed by DMA): not done
        gpu2d_feature(e, F_DISPLAY_FIFO);
        for (int x = 0; x < SCREEN_W; x++) dst[x] = 0xff000000u;
    }
    u16 mb = reg16(e, REG_MASTER_BRIGHT);
    u32 f = mb & 0x1f;
    if (f > 16) f = 16;
    if (sDefer3d) {  // the pixels the 3D layer can show at: their colour before master brightness, which the caller applies
        s32 hofs3d = reg16(e, REG_BGHOFS) & 0x1ff;
        e->lineInfo[line] = mb | (u32)hofs3d << 16;
        for (int x = 0; x < SCREEN_W; x++)
            if (defer[x]) composed[x] = dst[x];
    }
    if ((mb >> 14) == 1 && f) {
        gpu2d_feature(e, F_MASTER_UP);
#ifdef ACWW_VITAGL_RENDER
        for (int x = 0; x < SCREEN_W; x++) {
            u32 a = dst[x] >> 24;
            if (a == 0xffu) dst[x] = brighten(dst[x], f, 0) | 0xff000000u;
            else if (a == 0u) dst[x] = 0x3f3f3fu | (((f * 255u) >> 4) << 24);
            else { u32 na = a + (((255u - a) * f) >> 4); dst[x] = brighten(dst[x], f, 0) | (na << 24); }
        }
#else
        for (int x = 0; x < SCREEN_W; x++) dst[x] = brighten(dst[x], f, 0);
#endif
    } else if ((mb >> 14) == 2 && f) {
        gpu2d_feature(e, F_MASTER_DOWN);
#ifdef ACWW_VITAGL_RENDER
        for (int x = 0; x < SCREEN_W; x++) {
            u32 a = dst[x] >> 24;
            if (a == 0xffu) dst[x] = darken(dst[x], f, 15) | 0xff000000u;
            else if (a == 0u) dst[x] = ((f * 255u) >> 4) << 24;
            else { u32 na = a + (((255u - a) * f) >> 4); dst[x] = darken(dst[x], f, 15) | (na << 24); }
        }
#else
        for (int x = 0; x < SCREEN_W; x++) dst[x] = darken(dst[x], f, 15);
#endif
    }
    if (sDefer3d)
        for (int x = 0; x < SCREEN_W; x++)
            if (defer[x]) dst[x] = composed[x];
}

// a BGxX / BGxY reference point: 28-bit signed
static s32 ref28(const Engine *e, u32 off) { return (s32)(reg32(e, off) << 4) >> 4; }

// ---- recording the frame for a GPU (gpu2d.h Gpu2dGpuFrame)
// where a VRAM piece the engines read is in the GPU's VRAM layout
static u32 gpu_offset(const Gpu2dFrameInput *in, const u8 *p) {
    static const u32 kOffset[9] = GPU2D_BANK_OFFSET;
    if (!p) return GPU2D_VRAM_ZERO;
    for (int i = 0; i < 9; i++)
        if (p >= in->bank[i] && p < in->bank[i] + kBankSize[i]) return kOffset[i] + (u32)(p - in->bank[i]);
    if (p >= sOverlap[0] && p < sOverlap[0] + sizeof sOverlap) return GPU2D_VRAM_OVERLAP + (u32)(p - sOverlap[0]);
    return GPU2D_VRAM_ZERO;  // (kZeroGranule)
}
static void gpu_tables(const Gpu2dFrameInput *in) {
    Gpu2dGpuFrame *f = &sGpuFrame;
    for (int n = 0; n < 2; n++) {
        const Engine *e = &sEngine[n];
        u32 *t = f->tables[n];
        memset(t, 0, 64 * sizeof *t);
        for (int k = 0; k < 32; k++) t[G2T_BG + k] = gpu_offset(in, n == 0 || k < 16 ? e->bgGran[k] : NULL);
        for (int k = 0; k < 16; k++) t[G2T_OBJ + k] = gpu_offset(in, e->objGran[k]);
        for (int k = 0; k < 4; k++) t[G2T_BGEXT + k] = gpu_offset(in, e->bgExtPal[k]);
        t[G2T_OBJEXT] = gpu_offset(in, e->objExtPal);
        for (int k = 0; k < 4; k++) t[G2T_LCDC + k] = lcdc_bank(in, k) ? gpu_offset(in, in->bank[k]) : ~0u;
    }
    f->overlap = sOverlap[0];
    f->overlapSize = (u32)sOverlapUsed * GRANULE;
}
static u32 pack_obj(const ObjLine *o, int x) {
    return o->value[x] | (u32)o->source[x] << 16 | (u32)o->prio[x] << 18 | (u32)o->kind[x] << 20 |
           (u32)o->alpha[x] << 22 | (u32)(o->mosaic[x] & 1) << 26 | (u32)(o->window[x] & 1) << 27;
}
static void gpu_line(int n, int line) {
    const Engine *e = &sEngine[n];
    u32 *l = sGpuFrame.lines[n][line];
    memset(l, 0, GPU2D_LINE_WORDS * sizeof *l);
    for (int k = 0; k < REG_SIZE / 4; k++) l[G2L_REGS + k] = reg32(e, (u32)k * 4);
    for (int i = 0; i < 2; i++) l[G2L_REF + 2 * i] = (u32)e->refX[i], l[G2L_REF + 2 * i + 1] = (u32)e->refY[i];
    l[G2L_WIN] = (u32)(e->winActive[0] & 3) | (u32)(e->winActive[1] & 3) << 2;
    l[G2L_OBJMOSAIC] = (u32)e->objMosaicLine;
    l[G2L_PALETTE] = sGpuFrame.paletteCount - 1;
    l[G2L_OAM] = sGpuFrame.oamCount - 1;
    l[G2L_POWCNT] = sPowCnt;
}
// after an H-blank: a new version of the palettes or OAM if it changed them
static void gpu_versions(const Gpu2dFrameInput *in) {
    Gpu2dGpuFrame *f = &sGpuFrame;
    if (memcmp(sPalettes[f->paletteCount - 1], in->palette, 0x800) && f->paletteCount < GPU2D_MAX_VERSIONS)
        memcpy(sPalettes[f->paletteCount++], in->palette, 0x800);
    if (memcmp(sOams[f->oamCount - 1], in->oam, 0x800) && f->oamCount < GPU2D_MAX_VERSIONS)
        memcpy(sOams[f->oamCount++], in->oam, 0x800);
}
const Gpu2dGpuFrame *gpu2d_gpu_frame(void) { return &sGpuFrame; }

#ifdef __vita__
extern int host_hblank_active(void);
extern void host_boot_log(const char *msg);

static inline void convert_line_6to8(u32 *dst, const u32 *src) {
    for (int x = 0; x < SCREEN_W; x++) {
        u32 c = src[x];
#ifdef ACWW_VITAGL_RENDER
        u32 a = c >> 24;
        if (a == 0u) {
            dst[x] = 0u;
            continue;
        }
        u32 r = c & 0x3f, g = (c >> 8) & 0x3f, b = (c >> 16) & 0x3f;
        r = (r << 2) | (r >> 4);
        g = (g << 2) | (g >> 4);
        b = (b << 2) | (b >> 4);
        if (a == 0xffu) dst[x] = 0xff000000u | (r << 16) | (g << 8) | b;
        else {
            r = (r * a + 128u) >> 8;
            g = (g * a + 128u) >> 8;
            b = (b * a + 128u) >> 8;
            dst[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
#else
        u32 r = c & 0x3f, g = (c >> 8) & 0x3f, b = (c >> 16) & 0x3f;
        r = (r << 2) | (r >> 4);
        g = (g << 2) | (g >> 4);
        b = (b << 2) | (b >> 4);
        dst[x] = 0xff000000u | (r << 16) | (g << 8) | b;
#endif
    }
}

extern uint32_t host_vram_bank_gen(int i);
extern uint32_t gpu3d_read32(uint32_t addr);
extern void gpu2d_obj_prepare(int eng_num, const u8 *oam);
extern int gpu2d_render_obj_line_prepared(Engine *e, int line, ObjLine *dst);

static u8  sLineRegs[2][SCREEN_H][REG_SIZE];
static s32 sLineRef[2][SCREEN_H][4];
static u8  sLinePalIdx[2][SCREEN_H];
static u16 sLineBackdrop[2][SCREEN_H];
static int sHBlankRegs[2];
static int sHBlankObjRegs[2];
static int sHBlankPal[2];
static int sHBlankBackdrop[2];

volatile int g_vita_skip_top2d = 0;  // set by frontend when the top-screen PiP is invisible
static Engine sVita2dSnap[2];
static u8 sVita2dPltt[0x800];
static u8 sVita2dOam[0x800];
static u16 sVita2dPowCnt;
static u16 sVita2dBankMask = 0;
static int sVita2dSkipEng[2];
static int sVita2dEndIdx = SCREEN_H * 2;
static ObjLine sVita2dObjCache[2][SCREEN_H];
static u8 sVita2dObjLineHas[2][SCREEN_H];
static int sVita2dObjCacheValid[2];
static int sVita2dObjDirty[2];

static inline int pal1k_tail_diff(const u8 *a, const u8 *b) {
    if (*(const u16 *)(a + 2) != *(const u16 *)(b + 2)) return 1;
#ifdef __ARM_NEON
    uint32x4_t acc = vdupq_n_u32(0);
    const u8 *pa = a + 4;
    const u8 *pb = b + 4;
    for (int i = 0; i < 15; i++, pa += 64, pb += 64) {
        uint32x4_t d0 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 0)),  vld1q_u32((const uint32_t *)(pb + 0)));
        uint32x4_t d1 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 16)), vld1q_u32((const uint32_t *)(pb + 16)));
        uint32x4_t d2 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 32)), vld1q_u32((const uint32_t *)(pb + 32)));
        uint32x4_t d3 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 48)), vld1q_u32((const uint32_t *)(pb + 48)));
        acc = vorrq_u32(acc, vorrq_u32(vorrq_u32(d0, d1), vorrq_u32(d2, d3)));
    }
    uint32x4_t r0 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 0)),  vld1q_u32((const uint32_t *)(pb + 0)));
    uint32x4_t r1 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 16)), vld1q_u32((const uint32_t *)(pb + 16)));
    uint32x4_t r2 = veorq_u32(vld1q_u32((const uint32_t *)(pa + 32)), vld1q_u32((const uint32_t *)(pb + 32)));
    acc = vorrq_u32(acc, vorrq_u32(vorrq_u32(r0, r1), r2));
    uint32x2_t o2 = vorr_u32(vget_low_u32(acc), vget_high_u32(acc));
    if (vget_lane_u32(vpmax_u32(o2, o2), 0) != 0) return 1;
    const u32 *ta = (const u32 *)(pa + 48);
    const u32 *tb = (const u32 *)(pb + 48);
    return ((ta[0] ^ tb[0]) | (ta[1] ^ tb[1]) | (ta[2] ^ tb[2])) != 0;
#else
    const u32 *pa = (const u32 *)(a + 4);
    const u32 *pb = (const u32 *)(b + 4);
    u32 diff = 0;
    for (int i = 0; i < 255; i++) diff |= pa[i] ^ pb[i];
    return diff != 0;
#endif
}

static void render_engine_span(int n, const Gpu2dFrameInput *in, int y0, int y1, Engine *w) {
    if (sVita2dSkipEng[n]) return;
    int screen = (sVita2dPowCnt & 0x8000) ? n : 1 - n;
    const int hbRegs = sHBlankRegs[n];
    const int hbPal = sHBlankPal[n];
    const int hbBd = sHBlankBackdrop[n];
    *w = sVita2dSnap[n];
    w->hasBackdropOverride = (u8)hbBd;
    // Fast-forward per-line state from 0 to y0
    if (y0 > 0) {
        for (int y = 0; y < y0; y++) {
            if (hbRegs) memcpy(w->regs, sLineRegs[n][y], REG_SIZE);
            window_vertical(w, y);
            obj_mosaic_y(w, y);
        }
        if (!hbRegs) {
            for (int i = 0; i < 2; i++) {
                u32 r = REG_BG2PA + 0x10 * (u32)i;
                w->refX[i] += (s16)reg16(w, r + 2) * y0;
                w->refY[i] += (s16)reg16(w, r + 6) * y0;
            }
            w->refLine = y0;
        }
    }
    int wObjZero = 0;
    for (int line = y0; line < y1; line++) {
        if (hbRegs) {
            memcpy(w->regs, sLineRegs[n][line], REG_SIZE);
            w->refX[0] = sLineRef[n][line][0];
            w->refY[0] = sLineRef[n][line][1];
            w->refX[1] = sLineRef[n][line][2];
            w->refY[1] = sLineRef[n][line][3];
            w->refLine = line;
        }
        if (hbPal) {
            w->palette = sPalettes[sLinePalIdx[n][line]] + 0x400 * n;
        }
        if (hbBd) {
            w->backdropOverride = sLineBackdrop[n][line];
        }
        window_vertical(w, line);
        if (!sVita2dObjDirty[n]) {
            if (sVita2dObjLineHas[n][line]) {
                w->obj = sVita2dObjCache[n][line];
                wObjZero = 0;
            } else {
                if (line == 0) w->objMosaicLine = w->objMosaicCount = 0;
                if (!wObjZero) {
                    memset(w->obj.source, 0, sizeof w->obj.source);
                    memset(w->obj.window, 0, sizeof w->obj.window);
                    memset(w->obj.mosaic, 0, sizeof w->obj.mosaic);
                    wObjZero = 1;
                }
            }
        } else {
            if (gpu2d_render_obj_line_prepared(w, line, &w->obj)) {
                sVita2dObjCache[n][line] = w->obj;
                sVita2dObjLineHas[n][line] = 1;
                wObjZero = 0;
            } else {
                sVita2dObjLineHas[n][line] = 0;
                if (!wObjZero) {
                    memset(w->obj.source, 0, sizeof w->obj.source);
                    memset(w->obj.window, 0, sizeof w->obj.window);
                    memset(w->obj.mosaic, 0, sizeof w->obj.mosaic);
                    wObjZero = 1;
                }
            }
        }
        render_line(w, in, line);
        convert_line_6to8(sScreen[sScreenBack[screen]][screen] + line * SCREEN_W, w->out + line * SCREEN_W);
        if (!hbRegs) {
            for (int i = 0; i < 2; i++) {
                u32 r = REG_BG2PA + 0x10 * (u32)i;
                w->refX[i] += (s16)reg16(w, r + 2);
                w->refY[i] += (s16)reg16(w, r + 6);
            }
            w->refLine = line + 1;
        }
    }
}

typedef struct {
    int idx0, idx1;  // linear engine-line range in [0..384): n = idx / 192, y = idx % 192
    const Gpu2dFrameInput *in;
    SceUID sem_start;
    SceUID sem_done;
    Engine eng;
} Vita2dWorker;

static Vita2dWorker sVita2dW[3];  // up to 3 worker cores (USER_1, USER_2, USER_3/CapUnlocker)
static int sVita2dNumW = -1;      // -1 = uninitialized
static int sVita2dInFlight = 0;
static Gpu2dFrameInput sVita2dAsyncIn;
static volatile int sVita2dNext;     // dynamic chunk counter (load balancing)
static volatile int sVita2dDoneCount = 0;
#define VITA2D_CHUNK 32  // 192/32 = 6 chunks per engine; reduces tail latency on workers
static void vita2d_drain(const Gpu2dFrameInput *in, Engine *eng) {
    for (;;) {
        int c = __atomic_fetch_add(&sVita2dNext, 1, __ATOMIC_ACQ_REL);
        int i0 = c * VITA2D_CHUNK;
        if (i0 >= sVita2dEndIdx) break;
        extern void run_linear_range_fwd(int, int, const Gpu2dFrameInput *, Engine *);
        run_linear_range_fwd(i0, i0 + VITA2D_CHUNK, in, eng);
    }
}

static void vita2d_finish_swap(void) {
    for (int wi = 0; wi < sVita2dNumW; wi++) {
        sceKernelWaitSema(sVita2dW[wi].sem_done, 1, NULL);
    }
    for (int n = 0; n < 2; n++) {
        if (sVita2dSkipEng[n]) continue;
        Engine *e = &sEngine[n];
        for (int line = 0; line < SCREEN_H; line++) {
            const u8 *r = sHBlankRegs[n] ? sLineRegs[n][line] : sVita2dSnap[n].regs;
            window_vertical_regs(e->winActive, r, line);
        }
        if (sVita2dObjLineHas[n][0]) e->objNextLine0 = sVita2dObjCache[n][0];
        else memset(&e->objNextLine0, 0, sizeof e->objNextLine0);
        e->haveNextLine0 = 1;
        sVita2dObjCacheValid[n] = !sHBlankObjRegs[n];
        int screen = (sVita2dPowCnt & 0x8000) ? n : 1 - n;
        if (n == 0) {
            sScreenHud[sScreenBack[screen]][screen][0] = sVita2dPendingHud[0];
            sScreenHud[sScreenBack[screen]][screen][1] = sVita2dPendingHud[1];
        } else {
            memset(sScreenHud[sScreenBack[screen]][screen], 0, sizeof sScreenHud[0][0]);
        }
        sScreenFront[screen] = sScreenBack[screen];
        sScreenBack[screen] = (sScreenBack[screen] + 1) % 3;
        sScreenGen[screen]++;
    }
    sFrame++;
    sVita2dBankMask = 0;
    sVita2dInFlight = 0;
}

uint16_t gpu2d_vita_inflight_bank_mask(void) {
    return sVita2dInFlight ? sVita2dBankMask : 0u;
}

void gpu2d_vita_wait(void) {
    if (!sVita2dInFlight) return;
    if (__atomic_load_n(&sVita2dDoneCount, __ATOMIC_ACQUIRE) < sVita2dNumW) return;
    vita2d_finish_swap();
}

void gpu2d_vita_wait_sync(void) {
    if (!sVita2dInFlight) return;
    vita2d_finish_swap();
}

void run_linear_range_fwd(int idx0, int idx1, const Gpu2dFrameInput *in, Engine *eng);
static void run_linear_range(int idx0, int idx1, const Gpu2dFrameInput *in, Engine *eng) {
    if (idx0 < SCREEN_H) {
        int a1 = idx1 < SCREEN_H ? idx1 : SCREEN_H;
        render_engine_span(0, in, idx0, a1, eng);
    }
    if (idx1 > SCREEN_H) {
        int b0 = idx0 > SCREEN_H ? idx0 - SCREEN_H : 0;
        int b1 = idx1 - SCREEN_H;
        render_engine_span(1, in, b0, b1, eng);
    }
}

void run_linear_range_fwd(int idx0, int idx1, const Gpu2dFrameInput *in, Engine *eng) { run_linear_range(idx0, idx1, in, eng); }

static int vita2d_worker_thread(SceSize args, void *argp) {
    (void)args;
    int wi = *(int *)argp;
    Vita2dWorker *w = &sVita2dW[wi];
    for (;;) {
        if (sceKernelWaitSema(w->sem_start, 1, NULL) < 0) break;
#ifdef ACWW_VITA_PERF_LOG
        uint64_t _w2_t0 = vita_perf_now_us();
#endif
        vita2d_drain(w->in, &w->eng);
#ifdef ACWW_VITA_PERF_LOG
        vita_perf_add_2d_worker(wi, (uint32_t)(vita_perf_now_us() - _w2_t0));
#endif
        __atomic_fetch_add(&sVita2dDoneCount, 1, __ATOMIC_RELEASE);
        sceKernelSignalSema(w->sem_done, 1);
    }
    return 0;
}

static void vita2d_mt_init(void) {
    if (sVita2dNumW >= 0) return;
    sVita2dNumW = 0;
    // Workers on Core 1 (USER_1) and Core 2 (USER_2); Core 3 (0x80000) stays dedicated to Audio/snd7.
    static const int kMasks[2] = { SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2 };
    static const int kPrios[2] = { 96, 104 };
    static const char *kNames[2] = { "acww_2d_1", "acww_2d_2" };
    for (int i = 0; i < 2; i++) {
        int wi = sVita2dNumW;
        SceUID ss = sceKernelCreateSema("acww_2ds", 0, 0, 1, NULL);
        SceUID sd = sceKernelCreateSema("acww_2dd", 0, 0, 1, NULL);
        if (ss < 0 || sd < 0) {
            if (ss >= 0) sceKernelDeleteSema(ss);
            if (sd >= 0) sceKernelDeleteSema(sd);
            break;
        }
        SceUID th = sceKernelCreateThread(kNames[i], vita2d_worker_thread, kPrios[i], 0x20000, 0, kMasks[i], NULL);
        if (th < 0) {
            sceKernelDeleteSema(ss);
            sceKernelDeleteSema(sd);
            continue;
        }
        sVita2dW[wi].sem_start = ss;
        sVita2dW[wi].sem_done = sd;
        if (sceKernelStartThread(th, sizeof(int), &wi) < 0) {
            sceKernelDeleteThread(th);
            sceKernelDeleteSema(ss);
            sceKernelDeleteSema(sd);
            continue;
        }
        sVita2dNumW++;
    }
    char buf[96];
    snprintf(buf, sizeof buf, "[boot] gpu2d_mt: %d workers (core1+core2)", sVita2dNumW);
    host_boot_log(buf);
}
#endif

void gpu2d_render_frame(const Gpu2dFrameInput *in) {
#ifdef __vita__
    if (sVita2dInFlight && sPowCnt != sVita2dPowCnt) {
        gpu2d_vita_wait_sync();
    } else {
        gpu2d_vita_wait();
    }
    if (sVita2dInFlight) {
        if (in->hblank && host_hblank_active()) {
            for (int line = 0; line < SCREEN_H; line++)
                in->hblank(line, in->hblankContext);
        }
        return;
    }
#ifdef ACWW_VITAGL_RENDER
    if (!in->gpu && !in->defer3d && !sDiagnostics && sVita2dNumW > 0 && sFastSkipValid) {
        const int skipTop = g_vita_skip_top2d;
        const int screenOf[2] = { (sPowCnt & 0x8000) ? 0 : 1, (sPowCnt & 0x8000) ? 1 : 0 };
        const int forceSkip[2] = { 0, (screenOf[1] == 0 && skipTop) };
        const int hblankOn = (in->hblank && host_hblank_active());
        const int idle3d = ((reg32(&sEngine[0], REG_DISPCNT) & 0x108u) == 0x108u) && (gpu3d_read32(0x04000604u) == 0u);
        if (skipTop == sLastSkipTop2d &&
            sPowCnt == sLastPowCnt &&
            memcmp(sVramCnt, sLastVramCnt, 9) == 0 &&
            (!hblankOn || idle3d)) {
            int allClean = 1;
            for (int n = 0; n < 2; n++) {
                if (forceSkip[n]) continue;
                const Vita2dLast *L = &sLast2d[n];
                if (!L->valid || L->screen != screenOf[n] || L->hblankPal ||
                    (sEngine[n].regs[REG_DISPCNT + 1] & 0x60)) {
                    allClean = 0;
                    break;
                }
                if (sRegGen[n] != sLastRegGenEnd[n] &&
                    !(L->hblankRegs && memcmp(sEngine[n].regs, L->regs, REG_SIZE) == 0)) {
                    allClean = 0;
                    break;
                }
                u16 bmask = sEngineBankMask[n];
                if (n == 0 && ((reg32(&sEngine[0], REG_DISPCNT) >> 16) & 3) == 2) {
                    bmask |= (u16)(1u << ((reg32(&sEngine[0], REG_DISPCNT) >> 18) & 3));
                }
                for (int i = 0; i < 9; i++) {
                    if ((bmask & (1u << i)) && host_vram_bank_gen(i) != L->bankGen[i]) {
                        allClean = 0;
                        break;
                    }
                }
                if (!allClean) break;
                const u8 *curPal = in->palette + 0x400 * n;
                if (memcmp(L->oam, in->oam + 0x400 * n, 0x400) != 0 ||
                    (memcmp(L->pal, curPal, 0x400) != 0 &&
                     !(L->hblankBackdrop && memcmp(L->endPal, curPal, 0x400) == 0))) {
                    allClean = 0;
                    break;
                }
            }
            if (allClean) {
                g_vita_2d_skipped[0]++;
                g_vita_2d_skipped[1]++;
                sFrame++;
                return;
            }
        }
    }
#endif
#endif
    sEngine[0].out = sOut[0]; sEngine[0].defer = sDefer[0];
    sEngine[1].out = sOut[1]; sEngine[1].defer = sDefer[1];
    sGpu = in->gpu;
    sDefer3d = in->defer3d || sGpu;
    map_vram(in);
    if (sGpu) {
        gpu_tables(in);
        sGpuFrame.palettes = sPalettes[0];
        sGpuFrame.oams = sOams[0];
        memcpy(sPalettes[0], in->palette, 0x800);
        memcpy(sOams[0], in->oam, 0x800);
        sGpuFrame.paletteCount = sGpuFrame.oamCount = 1;
        for (int n = 0; n < 2; n++)  // line 0's OBJs: prepared at the end of the last frame
            for (int x = 0; x < SCREEN_W; x++)
                sGpuFrame.obj0[n][x] = sEngine[n].haveNextLine0 ? pack_obj(&sEngine[n].objNextLine0, x) : 0;
        sGpuFrame.tables[0][G2T_SCREEN_A] = 0;
    }
    for (int n = 0; n < 2; n++) {
        Engine *e = &sEngine[n];
        e->palette = in->palette + 0x400 * n;
        e->oam = in->oam + 0x400 * n;
        for (int i = 0; i < 2; i++) {
            e->refX[i] = ref28(e, 0x28 + 0x10 * (u32)i);
            e->refY[i] = ref28(e, 0x2c + 0x10 * (u32)i);
            e->refWritten[i] = 0;
        }
        e->refLine = 0;
    }
#ifdef __vita__
    vita2d_mt_init();
    if (sVita2dNumW > 0 && !sGpu && !sDefer3d && !sDiagnostics) {
        const int skipTop = g_vita_skip_top2d;
        const int screenOf[2] = { (sPowCnt & 0x8000) ? 0 : 1, (sPowCnt & 0x8000) ? 1 : 0 };
        const int forceSkip[2] = { 0, (screenOf[1] == 0 && skipTop) };
        u8 initRegs[2][REG_SIZE];
        s32 initRef[2][4];
        u32 regGenStart[2] = { sRegGen[0], sRegGen[1] };
        for (int n = 0; n < 2; n++) {
            memcpy(initRegs[n], sEngine[n].regs, REG_SIZE);
            initRef[n][0] = sEngine[n].refX[0];
            initRef[n][1] = sEngine[n].refY[0];
            initRef[n][2] = sEngine[n].refX[1];
            initRef[n][3] = sEngine[n].refY[1];
        }
        for (int n = 0; n < 2; n++) {
            if (initRegs[n][REG_DISPCNT + 1] & 0x60) {
                for (int line = SCREEN_H; line < FRAME_LINES; line++)
                    window_vertical_regs(sEngine[n].winActive, initRegs[n], line);
            }
        }
        sHBlankRegs[0] = sHBlankRegs[1] = 0;
        sHBlankObjRegs[0] = sHBlankObjRegs[1] = 0;
        sHBlankPal[0] = sHBlankPal[1] = 0;
        sHBlankBackdrop[0] = sHBlankBackdrop[1] = 0;
        int hadHBlank = 0;

        if (in->hblank && host_hblank_active()) {
            hadHBlank = 1;
            int palCount[2] = { 1, 1 };
            memcpy(sPalettes[0], in->palette, 0x800);
            u16 initBackdrop[2] = {
                *(const u16 *)(sPalettes[0]),
                *(const u16 *)(sPalettes[0] + 0x400)
            };
            for (int line = 0; line < SCREEN_H; line++) {
                for (int n = 0; n < 2; n++) {
                    if (forceSkip[n]) continue;
                    sLineBackdrop[n][line] = *(const u16 *)(in->palette + 0x400 * n);
                    sLinePalIdx[n][line] = (u8)(palCount[n] - 1);
                    if (sHBlankRegs[n]) {
                        Engine *e = &sEngine[n];
                        memcpy(sLineRegs[n][line], e->regs, REG_SIZE);
                        sLineRef[n][line][0] = e->refX[0];
                        sLineRef[n][line][1] = e->refY[0];
                        sLineRef[n][line][2] = e->refX[1];
                        sLineRef[n][line][3] = e->refY[1];
                    }
                }
                in->hblank(line, in->hblankContext);
                for (int n = 0; n < 2; n++) {
                    if (forceSkip[n]) continue;
                    Engine *e = &sEngine[n];
                    if (!sHBlankRegs[n] && sRegGen[n] != regGenStart[n]) {
                        s32 pb0 = (s16)(initRegs[n][REG_BG2PA + 2] | (initRegs[n][REG_BG2PA + 3] << 8));
                        s32 pd0 = (s16)(initRegs[n][REG_BG2PA + 6] | (initRegs[n][REG_BG2PA + 7] << 8));
                        s32 pb1 = (s16)(initRegs[n][REG_BG2PA + 0x12] | (initRegs[n][REG_BG2PA + 0x13] << 8));
                        s32 pd1 = (s16)(initRegs[n][REG_BG2PA + 0x16] | (initRegs[n][REG_BG2PA + 0x17] << 8));
                        for (int y = 0; y <= line; y++) {
                            memcpy(sLineRegs[n][y], initRegs[n], REG_SIZE);
                            sLineRef[n][y][0] = initRef[n][0] + pb0 * y;
                            sLineRef[n][y][1] = initRef[n][1] + pd0 * y;
                            sLineRef[n][y][2] = initRef[n][2] + pb1 * y;
                            sLineRef[n][y][3] = initRef[n][3] + pd1 * y;
                        }
                        e->refX[0] = sLineRef[n][line][0];
                        e->refY[0] = sLineRef[n][line][1];
                        e->refX[1] = sLineRef[n][line][2];
                        e->refY[1] = sLineRef[n][line][3];
                        e->refLine = line;
                        sHBlankRegs[n] = 1;
                    }
                    if (sHBlankRegs[n]) {
                        if (!sHBlankObjRegs[n] &&
                            (memcmp(e->regs, initRegs[n], 4) != 0 ||
                             memcmp(e->regs + REG_MOSAIC, initRegs[n] + REG_MOSAIC, 2) != 0)) {
                            sHBlankObjRegs[n] = 1;
                        }
                        for (int i = 0; i < 2; i++) {
                            u32 r = REG_BG2PA + 0x10 * (u32)i;
                            e->refX[i] = e->refWritten[i] & 1 ? ref28(e, 0x28 + 0x10 * (u32)i)
                                                              : e->refX[i] + (s16)reg16(e, r + 2) * (line + 1 - e->refLine);
                            e->refY[i] = e->refWritten[i] & 2 ? ref28(e, 0x2c + 0x10 * (u32)i)
                                                              : e->refY[i] + (s16)reg16(e, r + 6) * (line + 1 - e->refLine);
                            e->refWritten[i] = 0;
                        }
                        e->refLine = line + 1;
                    }
                    if (*(const u16 *)(in->palette + 0x400 * n) != initBackdrop[n]) sHBlankBackdrop[n] = 1;
                    if (palCount[n] < GPU2D_MAX_VERSIONS &&
                        pal1k_tail_diff(sPalettes[palCount[n] - 1] + 0x400 * n, in->palette + 0x400 * n)) {
                        memcpy(sPalettes[palCount[n]++] + 0x400 * n, in->palette + 0x400 * n, 0x400);
                        sHBlankPal[n] = 1;
                    }
                }
            }
        }

        for (int n = 0; n < 2; n++) {
            if (forceSkip[n]) {
                if (initRegs[n][REG_DISPCNT + 1] & 0x60) {
                    for (int line = 0; line < SCREEN_H; line++)
                        window_vertical_regs(sEngine[n].winActive, initRegs[n], line);
                }
#ifdef ACWW_VITAGL_RENDER
                sLast2d[n].valid = 0;
#endif
                sVita2dSkipEng[n] = 1;
                g_vita_2d_skipped[n]++;
                continue;
            }
#ifdef ACWW_VITAGL_RENDER
            const u8 *basePal = hadHBlank ? (sPalettes[0] + 0x400 * n) : (in->palette + 0x400 * n);
            const u8 *baseRegs = hadHBlank ? initRegs[n] : sEngine[n].regs;
            u16 bmask = sEngineBankMask[n];
            if (n == 0 && ((reg32(&sEngine[0], REG_DISPCNT) >> 16) & 3) == 2) {
                bmask |= (u16)(1u << ((reg32(&sEngine[0], REG_DISPCNT) >> 18) & 3));
            }
            Vita2dLast *L = &sLast2d[n];
            int bankDirty = 0;
            if (L->valid) {
                for (int i = 0; i < 9; i++) {
                    if ((bmask & (1u << i)) && host_vram_bank_gen(i) != L->bankGen[i]) {
                        bankDirty = 1;
                        break;
                    }
                }
            }
            int clean = L->valid &&
                        L->screen == screenOf[n] &&
                        L->powCnt == sPowCnt &&
                        sHBlankRegs[n] == L->hblankRegs &&
                        (!sHBlankRegs[n] || (memcmp(L->lineRegs, sLineRegs[n], sizeof L->lineRegs) == 0 &&
                                             memcmp(L->lineRef, sLineRef[n], sizeof L->lineRef) == 0)) &&
                        !sHBlankPal[n] && !L->hblankPal &&
                        sHBlankBackdrop[n] == L->hblankBackdrop &&
                        (!sHBlankBackdrop[n] || memcmp(L->lineBackdrop, sLineBackdrop[n], sizeof L->lineBackdrop) == 0) &&
                        !bankDirty &&
                        memcmp(L->regs, baseRegs, REG_SIZE) == 0 &&
                        memcmp(L->pal, basePal, 0x400) == 0 &&
                        memcmp(L->oam, in->oam + 0x400 * n, 0x400) == 0 &&
                        memcmp(L->vramCnt, sVramCnt, 9) == 0;
            if (clean) {
                if (initRegs[n][REG_DISPCNT + 1] & 0x60) {
                    for (int line = 0; line < SCREEN_H; line++)
                        window_vertical_regs(sEngine[n].winActive, initRegs[n], line);
                }
                sVita2dSkipEng[n] = 1;
                g_vita_2d_skipped[n]++;
                continue;
            }
            int objDirty = 0;
            if (L->valid) {
                for (int i = 0; i < 9; i++) {
                    if ((sEngineObjBankMask[n] & (1u << i)) && host_vram_bank_gen(i) != L->bankGen[i]) {
                        objDirty = 1;
                        break;
                    }
                }
            }
            int objChanged = !L->valid || sHBlankObjRegs[n] || objDirty ||
                             memcmp(L->oam, in->oam + 0x400 * n, 0x400) != 0 ||
                             memcmp(L->vramCnt, sVramCnt, 9) != 0 ||
                             memcmp(L->regs, baseRegs, 4) != 0 ||
                             memcmp(L->regs + REG_MOSAIC, baseRegs + REG_MOSAIC, 2) != 0;
            L->valid = 1;
            L->screen = screenOf[n];
            L->hblankRegs = sHBlankRegs[n];
            L->hblankPal = sHBlankPal[n];
            L->hblankBackdrop = sHBlankBackdrop[n];
            L->powCnt = sPowCnt;
            memcpy(L->vramCnt, sVramCnt, 9);
            for (int i = 0; i < 9; i++) L->bankGen[i] = host_vram_bank_gen(i);
            memcpy(L->regs, baseRegs, REG_SIZE);
            memcpy(L->pal, basePal, 0x400);
            memcpy(L->endPal, in->palette + 0x400 * n, 0x400);
            memcpy(L->oam, in->oam + 0x400 * n, 0x400);
            if (sHBlankBackdrop[n]) memcpy(L->lineBackdrop, sLineBackdrop[n], sizeof L->lineBackdrop);
            if (sHBlankRegs[n]) {
                memcpy(L->lineRegs, sLineRegs[n], sizeof L->lineRegs);
                memcpy(L->lineRef, sLineRef[n], sizeof L->lineRef);
            }
            sVita2dObjDirty[n] = objChanged || !sVita2dObjCacheValid[n];
#else
            sVita2dObjDirty[n] = 1;
#endif
            sVita2dSkipEng[n] = 0;
            g_vita_2d_rendered[n]++;
        }

#ifdef ACWW_VITAGL_RENDER
        sFastSkipValid = 1;
        sLastSkipTop2d = skipTop;
        sLastPowCnt = sPowCnt;
        memcpy(sLastVramCnt, sVramCnt, 9);
        sLastRegGenEnd[0] = sRegGen[0];
        sLastRegGenEnd[1] = sRegGen[1];
#endif
        if (sVita2dSkipEng[0] && sVita2dSkipEng[1]) {
            sFrame++;
            return;
        }

        // Dispatch non-skipped engine-lines asynchronously across worker cores (USER_1, USER_2, USER_3/CapUnlocker)
        // into sScreen[sScreenBack] so Core 0 immediately runs gpu3d_run_frame + gpu3d_vitagl_draw in parallel!
        memcpy(sVita2dPltt, hadHBlank ? sPalettes[0] : in->palette, 0x800);
        memcpy(sVita2dOam, in->oam, 0x800);
        for (int n = 0; n < 2; n++) {
            if (!sVita2dSkipEng[n] && sVita2dObjDirty[n]) {
                gpu2d_obj_prepare(n, sVita2dOam + 0x400 * n);
            }
        }
        if (!sVita2dSkipEng[0]) {
            vita_port_get_hw_hud_rects(&sVita2dPendingHud[0], &sVita2dPendingHud[1]);
        }
        sVita2dAsyncIn = *in;
        sVita2dAsyncIn.palette = sVita2dPltt;
        sVita2dAsyncIn.oam = sVita2dOam;
        for (int n = 0; n < 2; n++) {
            if (sVita2dSkipEng[n]) continue;
            sVita2dSnap[n] = sEngine[n];
            if (sHBlankRegs[n]) memcpy(sVita2dSnap[n].regs, initRegs[n], REG_SIZE);
            sVita2dSnap[n].refX[0] = initRef[n][0];
            sVita2dSnap[n].refY[0] = initRef[n][1];
            sVita2dSnap[n].refX[1] = initRef[n][2];
            sVita2dSnap[n].refY[1] = initRef[n][3];
            sVita2dSnap[n].refLine = 0;
            sVita2dSnap[n].palette = sVita2dPltt + 0x400 * n;
            sVita2dSnap[n].oam = sVita2dOam + 0x400 * n;
        }
        sVita2dPowCnt = sPowCnt;
        {
            u16 mask = 0;
            if (!sVita2dSkipEng[0]) {
                mask |= sEngineBankMask[0];
                if (((reg32(&sEngine[0], REG_DISPCNT) >> 16) & 3) == 2) {
                    mask |= (u16)(1u << ((reg32(&sEngine[0], REG_DISPCNT) >> 18) & 3));
                }
            }
            if (!sVita2dSkipEng[1]) mask |= sEngineBankMask[1];
            sVita2dBankMask = mask;
        }
        sVita2dNext = sVita2dSkipEng[0] ? (SCREEN_H / VITA2D_CHUNK) : 0;
        sVita2dEndIdx = sVita2dSkipEng[1] ? SCREEN_H : (SCREEN_H * 2);
        __atomic_store_n(&sVita2dDoneCount, 0, __ATOMIC_RELEASE);
        for (int wi = 0; wi < sVita2dNumW; wi++) {
            sVita2dW[wi].in = &sVita2dAsyncIn;
            sceKernelSignalSema(sVita2dW[wi].sem_start, 1);
        }
        sVita2dInFlight = 1;
        return;
    }
#endif
    // line by line, both engines: after each line its H-blank (in->hblank), whose register and palette writes the
    // lines below show
    for (int line = 0; line < SCREEN_H; line++) {
        for (int n = 0; n < 2; n++) {
            Engine *e = &sEngine[n];
            window_vertical(e, line);
            // OBJs are prepared a line ahead (during the line before): line 0's during the previous frame's
            // last line, before this frame's register, OAM and VRAM changes
            if (sGpu) gpu_line(n, line);
            if (sGpu == 1) {}  // (the GPU draws the OBJs)
            else if (line == 0 && e->haveNextLine0) e->obj = e->objNextLine0;
            else if (line == 0) memset(&e->obj, 0, sizeof e->obj);
            else gpu2d_render_obj_line(e, line, &e->obj);
            render_line(e, in, line);
        }
        if (in->hblank) in->hblank(line, in->hblankContext);
        if (sGpu) gpu_versions(in);
        for (int n = 0; n < 2; n++) {  // the internal reference points: the next line's
            Engine *e = &sEngine[n];
            for (int i = 0; i < 2; i++) {
                u32 r = REG_BG2PA + 0x10 * (u32)i;
                e->refX[i] = e->refWritten[i] & 1 ? ref28(e, 0x28 + 0x10 * (u32)i)
                                                  : e->refX[i] + (s16)reg16(e, r + 2) * (line + 1 - e->refLine);
                e->refY[i] = e->refWritten[i] & 2 ? ref28(e, 0x2c + 0x10 * (u32)i)
                                                  : e->refY[i] + (s16)reg16(e, r + 6) * (line + 1 - e->refLine);
                e->refWritten[i] = 0;
            }
            e->refLine = line + 1;
        }
    }
    for (int n = 0; n < 2; n++) {
        Engine *e = &sEngine[n];
        for (int line = SCREEN_H; line < FRAME_LINES; line++) window_vertical(e, line);
        gpu2d_render_obj_line(e, 0, &e->objNextLine0);
        e->haveNextLine0 = 1;
    }
    // to the screens: engine A on the top screen if POWCNT1 bit 15 is set
    if (sGpu) sGpuFrame.tables[0][G2T_SCREEN_A] = (sPowCnt & 0x8000) ? 0 : 1;
    for (int n = 0; n < 2; n++) {
        int screen = (sPowCnt & 0x8000) ? n : 1 - n;
        if (sGpu == 1) {  // (the pictures are the GPU's: the lines' master brightness and 3D scroll only)
            memcpy(sDeferredLines[screen], sEngine[n].lineInfo, sizeof sEngine[n].lineInfo);
            continue;
        }
        if (sDefer3d) {
            const Engine *e = &sEngine[n];
            u32 *d = sDeferred[screen];
            for (int i = 0; i < SCREEN_W * SCREEN_H; i++) d[2 * i] = pack18(e->out[i]), d[2 * i + 1] = e->defer[i];
            memcpy(sDeferredLines[screen], e->lineInfo, sizeof e->lineInfo);
            continue;
        }
#ifdef __vita__
        u32 *s = sScreen[sScreenFront[screen]][screen];
        if (n == 0) {
            vita_port_get_hw_hud_rects(&sScreenHud[sScreenFront[screen]][screen][0],
                                       &sScreenHud[sScreenFront[screen]][screen][1]);
        } else {
            memset(sScreenHud[sScreenFront[screen]][screen], 0, sizeof sScreenHud[0][0]);
        }
#else
        u32 *s = sScreen[screen];
#endif
        const u32 *src = sEngine[n].out;
        for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
            u32 c = src[i], r = c & 0x3f, g = c >> 8 & 0x3f, b = c >> 16 & 0x3f;
            r = r << 2 | r >> 4; g = g << 2 | g >> 4; b = b << 2 | b >> 4;
#ifdef ACWW_VITAGL_RENDER
            u32 a = c >> 24;
            if (a == 0xffu) s[i] = 0xff000000u | r << 16 | g << 8 | b;
            else if (a == 0u) s[i] = 0u;
            else {
                r = (r * a + 128u) >> 8;
                g = (g * a + 128u) >> 8;
                b = (b * a + 128u) >> 8;
                s[i] = (a << 24) | r << 16 | g << 8 | b;
            }
#else
            s[i] = 0xff000000u | r << 16 | g << 8 | b;
#endif
        }
    }
    sFrame++;
}

#ifdef __vita__
const uint32_t *gpu2d_screen(int screen) { return sScreen[sScreenFront[screen & 1]][screen & 1]; }
uint32_t gpu2d_screen_gen(int screen) { return sScreenGen[screen & 1]; }
void gpu2d_screen_hud_rects(int screen, VitaHudRect *clock_r, VitaHudRect *wallet_r) {
    int s = screen & 1;
    int f = sScreenFront[s];
    if (clock_r) *clock_r = sScreenHud[f][s][0];
    if (wallet_r) *wallet_r = sScreenHud[f][s][1];
}
#else
const uint32_t *gpu2d_screen(int screen) { return sScreen[screen & 1]; }
#endif
const uint32_t *gpu2d_deferred(int screen) { return sDeferred[screen & 1]; }
const uint32_t *gpu2d_deferred_lines(int screen) { return sDeferredLines[screen & 1]; }

void gpu2d_describe_pixel(int screen, int x, int y, char *buf, size_t size) {
#ifdef __vita__
    (void)screen; (void)x; (void)y;
    if (buf && size) buf[0] = 0;
#else
    int n = (sPowCnt & 0x8000) ? screen : 1 - screen;
    const Engine *e = &sEngine[n];
    static const char *const kLayer[8] = {"BG0", "BG1", "BG2", "BG3", "OBJ", "backdrop", "3D", "none"};
    static const char *const kEffect[7] = {"none", "alpha", "brightness up", "brightness down",
                                           "semi-transparent OBJ", "bitmap OBJ alpha", "3D alpha"};
    int at = y * SCREEN_W + x;
    char top[16];
    if (e->dbgTop[at] == LAYER_OBJ) snprintf(top, sizeof top, "OBJ#%u", e->dbgObj[at]);
    else snprintf(top, sizeof top, "%s", kLayer[e->dbgTop[at] & 7]);
    u32 dispcnt = reg32(e, REG_DISPCNT);
    snprintf(buf, size, "engine %c (mode %u, dispcnt %08x, bldcnt %04x %04x %04x, master %04x): %s %06x (alpha %u) "
             "over %s %06x, effect %s", 'A' + n, dispcnt & 7, dispcnt, reg16(e, REG_BLDCNT), reg16(e, REG_BLDALPHA),
             reg16(e, REG_BLDY), reg16(e, REG_MASTER_BRIGHT), top, e->dbgTopColor[at], e->dbgAlpha[at],
             kLayer[e->dbgBelow[at] & 7], e->dbgBelowColor[at], kEffect[e->dbgEffect[at] % 7]);
    size_t used = strlen(buf);
    if (e->dbgTop[at] == LAYER_OBJ && e->oam) {
        const u8 *o = e->oam + e->dbgObj[at] * 8;
        used += (size_t)snprintf(buf + used, size - used, "; OBJ attributes %04x %04x %04x", o[0] | o[1] << 8,
                                 o[2] | o[3] << 8, o[4] | o[5] << 8);
        if (o[1] & 1) {
            const u8 *g = e->oam + ((o[2] | o[3] << 8) >> 9 & 31) * 32;
            used += (size_t)snprintf(buf + used, size - used, " (matrix %04x %04x %04x %04x)", g[6] | g[7] << 8,
                                     g[14] | g[15] << 8, g[22] | g[23] << 8, g[30] | g[31] << 8);
        }
    }
    used += (size_t)snprintf(buf + used, size - used, "; bgcnt %04x %04x %04x %04x", reg16(e, REG_BGCNT),
                             reg16(e, REG_BGCNT + 2), reg16(e, REG_BGCNT + 4), reg16(e, REG_BGCNT + 6));
    if (dispcnt & 0xe000)
        snprintf(buf + used, size - used, "; windows %04x %04x / %04x %04x in %04x out %04x", reg16(e, REG_WIN0H),
                 reg16(e, REG_WIN0V), reg16(e, REG_WIN1H), reg16(e, REG_WIN1V), reg16(e, REG_WININ),
                 reg16(e, REG_WINOUT));
#endif
}
