// Host build: DS VRAM banking without fixed mappings. The nine banks (A-I) are host memory (the renderer's view:
// host_vram_bank); the CPU sees VRAM through five windows (engine A's BG and OBJ, engine B's BG and OBJ, the LCDC
// window), host arrays that HostVram_CpuPtr resolves a DS address into. VRAMCNT decides which bank shows where in
// the windows, as on the DS: a window holds the contents of the banks mapped into it, kept in step with the banks -
// the windows are written back to their banks before anything reads the banks (host_vram_flush: the renderer at
// each frame, the debug dumps) and at every VRAMCNT change, which then fills the windows from the banks' new places
// (the parts with no bank read 0, as before, when the windows were remapped with mmap). So a pointer the game keeps
// across a VRAMCNT change sees what the DS would show at that address, and a copy that runs from one bank into the
// next in a window works as on the DS. Banks used for textures, texture palettes, extended palettes or the ARM7
// aren't visible to the CPU. Where two banks overlap in a window the later one (in A-I order) shows.

#include <stdio.h>
#include <string.h>

#include "host.h"
#include "host_mem.h"

enum { BANK_TOTAL = 0xa4000, GRANULE = 0x4000 };
static const u32 kSize[9] = {0x20000, 0x20000, 0x20000, 0x20000, 0x10000, 0x4000, 0x4000, 0x8000, 0x4000};
static const u32 kLcdc[9] = {0x06800000, 0x06820000, 0x06840000, 0x06860000, 0x06880000, 0x06890000, 0x06894000,
                             0x06898000, 0x068a0000};
static u32 sOffset[9];
#if HOST_MEM_RUNTIME_ALIGN
static u8 (*sBanksBlock)[BANK_TOTAL];  // (allocated by host_vram_init: include/host_mem.h)
#define sBanks (*sBanksBlock)
#else
static u8 sBanks[BANK_TOTAL] __attribute__((aligned(0x1000)));
#endif
static u8 sCnt[9];

u8 *host_vram_bank(int i) { return sBanks + sOffset[i]; }
u32 host_vram_bank_size(int i) { return kSize[i]; }

// the windows: their DS address, size and alignment (the size, at most 128 KB); their memory (sWinMem)
static const struct { u32 base, size, align; } kWindows[] = {
    {0x06000000, 0x80000, 0x80000},  // engine A BG
    {0x06200000, 0x20000, 0x20000},  // engine B BG
    {0x06400000, 0x40000, 0x40000},  // engine A OBJ
    {0x06600000, 0x20000, 0x20000},  // engine B OBJ
    {0x06800000, 0xa4000, 0x20000},  // LCDC
};
#define NWIN (sizeof kWindows / sizeof kWindows[0])
#if HOST_MEM_RUNTIME_ALIGN
static u8 *sWinMem[NWIN];  // (allocated by host_vram_init)
#else
static u8 sWinBgA[0x80000] __attribute__((aligned(0x1000)));
static u8 sWinBgB[0x20000] __attribute__((aligned(0x1000)));
static u8 sWinObjA[0x40000] __attribute__((aligned(0x1000)));
static u8 sWinObjB[0x20000] __attribute__((aligned(0x1000)));
static u8 sWinLcdc[0xa4000] __attribute__((aligned(0x1000)));
static u8 *const sWinMem[NWIN] = {sWinBgA, sWinBgB, sWinObjA, sWinObjB, sWinLcdc};
#endif

// the windows in granules of 16 KB (every bank's size and place is a multiple): which bank shows there (-1: none)
// and at which offset in the bank
enum { NGRAN = (0x80000 + 0x20000 + 0x40000 + 0x20000 + 0xa4000) / GRANULE };
static struct { u8 *win; s32 bank; u32 off; u8 win_idx; } sGran[NGRAN];

// the CPU address of bank i under control value c, or 0
static u32 bank_address(int i, u8 c) {
    if (!(c & 0x80)) return 0;
    u32 mst = c & 7, ofs = c >> 3 & 3;
    switch (i) {
    case 0: case 1:
        if (mst == 0) return kLcdc[i];
        if (mst == 1) return 0x06000000 + 0x20000 * ofs;
        if (mst == 2) return 0x06400000 + 0x20000 * (ofs & 1);
        return 0;
    case 2: case 3:
        if (mst == 0) return kLcdc[i];
        if (mst == 1) return 0x06000000 + 0x20000 * ofs;
        if (mst == 4) return i == 2 ? 0x06200000 : 0x06600000;
        return 0;
    case 4:
        if (mst == 0) return kLcdc[i];
        if (mst == 1) return 0x06000000;
        if (mst == 2) return 0x06400000;
        return 0;
    case 5: case 6:
        if (mst == 0) return kLcdc[i];
        if (mst == 1) return 0x06000000 + 0x4000 * (ofs & 1) + 0x10000 * (ofs >> 1);
        if (mst == 2) return 0x06400000 + 0x4000 * (ofs & 1) + 0x10000 * (ofs >> 1);
        return 0;
    case 7:
        if (mst == 0) return kLcdc[i];
        if ((mst & 3) == 1) return 0x06200000;
        return 0;
    case 8:
        if (mst == 0) return kLcdc[i];
        if ((mst & 3) == 1) return 0x06208000;
        if ((mst & 3) == 2) return 0x06600000;
        return 0;
    }
    return 0;
}

// the granule index of CPU address a, or -1
static int granule(u32 a) {
    int g = 0;
    for (unsigned w = 0; w < NWIN; w++) {
        if (a >= kWindows[w].base && a - kWindows[w].base < kWindows[w].size) return g + (int)((a - kWindows[w].base) / GRANULE);
        g += (int)(kWindows[w].size / GRANULE);
    }
    return -1;
}

// the windows' contents back into the banks that show there
static u32 sBankGen[9] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
static u32 sTexVramGen = 1;
#ifdef __vita__
static u32 sVramTouchGen = 1;
static u32 sVramFlushedGen = 0;
static u16 sVramDeferredMask = 0;
static u8 sVramDirtyWinMask = 0x1fu;
#endif
#ifdef __vita__
#include <arm_neon.h>
static u32 vram_granule_diff(const u8 *a, const u8 *b) {
    for (u32 off = 0; off < GRANULE; off += 64) {
        uint32x4_t d0 = veorq_u32(vld1q_u32((const uint32_t *)(a + off)),      vld1q_u32((const uint32_t *)(b + off)));
        uint32x4_t d1 = veorq_u32(vld1q_u32((const uint32_t *)(a + off + 16)), vld1q_u32((const uint32_t *)(b + off + 16)));
        uint32x4_t d2 = veorq_u32(vld1q_u32((const uint32_t *)(a + off + 32)), vld1q_u32((const uint32_t *)(b + off + 32)));
        uint32x4_t d3 = veorq_u32(vld1q_u32((const uint32_t *)(a + off + 48)), vld1q_u32((const uint32_t *)(b + off + 48)));
        uint32x4_t o = vorrq_u32(vorrq_u32(d0, d1), vorrq_u32(d2, d3));
        uint32x2_t o2 = vorr_u32(vget_low_u32(o), vget_high_u32(o));
        if (vget_lane_u32(vpmax_u32(o2, o2), 0) != 0) return off;
    }
    return GRANULE;
}
#else
static inline u32 vram_granule_diff(const u8 *a, const u8 *b) { return memcmp(a, b, GRANULE) != 0 ? 0u : GRANULE; }
#endif
u32 host_vram_bank_gen(int i) { return (i >= 0 && i < 9) ? sBankGen[i] : 0; }
void host_vram_flush_masked(u16 skip_bank_mask) {
#ifdef __vita__
    u32 touch = sVramTouchGen;
    if (touch == sVramFlushedGen && (sVramDeferredMask & ~skip_bank_mask) == 0) {
        return;
    }
#endif
    for (int g = 0; g < NGRAN; g++) {
        if (sGran[g].bank >= 0) {
#ifdef __vita__
            if (!(sVramDirtyWinMask & (1u << sGran[g].win_idx)) && !(sVramDeferredMask & (1u << sGran[g].bank))) continue;
#endif
            if (skip_bank_mask & (1u << sGran[g].bank)) continue;
            u8 *dst = sBanks + sOffset[sGran[g].bank] + sGran[g].off;
            u32 off = vram_granule_diff(dst, sGran[g].win);
            if (off < GRANULE) {
                memcpy(dst + off, sGran[g].win + off, GRANULE - off);
                sBankGen[sGran[g].bank]++;
                if (sGran[g].bank < 7) sTexVramGen++;
            }
        }
    }
#ifdef __vita__
    sVramDeferredMask = (touch != sVramFlushedGen) ? (u16)(sVramDeferredMask | skip_bank_mask) : (u16)(sVramDeferredMask & skip_bank_mask);
    sVramFlushedGen = touch;
    sVramDirtyWinMask = 0;
#endif
}
void host_vram_flush(void) {
    host_vram_flush_masked(0);
}

static void remap(void) {
    // Only the granules whose mapping changed are written back / reloaded (a VRAMCNT write used to copy all of VRAM twice).
    static struct { s32 bank; u32 off; } nw[NGRAN];
    for (int g = 0; g < NGRAN; g++) nw[g].bank = -1;
    for (int i = 0; i < 9; i++) {
        u32 a = bank_address(i, sCnt[i]);
        if (!a) continue;
        for (u32 off = 0; off < kSize[i]; off += GRANULE) {
            int g = granule(a + off);
            if (g < 0) { fprintf(stderr, "vram: bank %c at %08x outside the windows\n", 'A' + i, a + off); continue; }
            nw[g].bank = i;
            nw[g].off = off;
        }
    }
#ifdef __vita__
    extern uint16_t gpu2d_vita_inflight_bank_mask(void);
    extern void gpu2d_vita_wait_sync(void);
    uint16_t inflight_mask = gpu2d_vita_inflight_bank_mask();
#endif
    for (int g = 0; g < NGRAN; g++) {  // pass 1: write back what leaves
        if (sGran[g].bank >= 0 && (sGran[g].bank != nw[g].bank || sGran[g].off != nw[g].off)) {
            u8 *dst = sBanks + sOffset[sGran[g].bank] + sGran[g].off;
            u32 off = vram_granule_diff(dst, sGran[g].win);
            if (off < GRANULE) {
#ifdef __vita__
                if (inflight_mask & (1u << sGran[g].bank)) {
                    gpu2d_vita_wait_sync();
                    inflight_mask = 0;
                }
#endif
                memcpy(dst + off, sGran[g].win + off, GRANULE - off);
                sBankGen[sGran[g].bank]++;
                if (sGran[g].bank < 7) sTexVramGen++;
            }
        }
    }
    for (int g = 0; g < NGRAN; g++) {  // pass 2: load what arrives
        if (sGran[g].bank == nw[g].bank && (nw[g].bank < 0 || sGran[g].off == nw[g].off)) continue;
        sGran[g].bank = nw[g].bank;
        sGran[g].off = nw[g].off;
        if (nw[g].bank >= 0) memcpy(sGran[g].win, sBanks + sOffset[nw[g].bank] + nw[g].off, GRANULE);
        else memset(sGran[g].win, 0, GRANULE);
    }
}

u32 host_vram_tex_gen(void) { return sTexVramGen; }

void *host_vram_lcdc_direct(unsigned int addr, unsigned int len) {
    if (addr >= 0x06800000u && addr < 0x06800000u + BANK_TOTAL) {
        u32 off = addr - 0x06800000u;
        u32 end = off + len;
        if (end > BANK_TOTAL) end = BANK_TOTAL;
#ifdef __vita__
        extern uint16_t gpu2d_vita_inflight_bank_mask(void);
        extern void gpu2d_vita_wait_sync(void);
        uint16_t inflight_mask = gpu2d_vita_inflight_bank_mask();
#endif
        for (int i = 0; i < 9; i++) {
            u32 b0 = sOffset[i];
            u32 b1 = b0 + kSize[i];
            if (off < b1 && end > b0) {
#ifdef __vita__
                if (inflight_mask & (1u << i)) {
                    gpu2d_vita_wait_sync();
                    inflight_mask = 0;
                }
#endif
                sBankGen[i]++;
                if (i < 7) sTexVramGen++;
            }
        }
        return sBanks + off;
    }
    return HostVram_CpuPtr(addr);
}

// VRAMCNT_A..I: 0x04000240-0x04000246, 0x04000248-0x04000249 (0x04000247 is WRAMCNT)
void host_vram_control(u32 addr, u8 value) {
    int i = addr == 0x04000248 ? 7 : addr == 0x04000249 ? 8 : (int)(addr - 0x04000240);
    if (i < 0 || i > 8 || addr == 0x04000247) return;
    if (sCnt[i] == value) return;
#ifdef __vita__
    sVramTouchGen++;
    sVramDirtyWinMask = 0x1fu;
#endif
    sCnt[i] = value;
    sBankGen[i]++;
    if (i < 7) sTexVramGen++;
    remap();
}

// the CPU's view of VRAM address a. An address outside the windows (a mirror the DS has and the host doesn't) is
// reported once and gets a scratch area, as the anonymous pages there did before
static u8 sScratch[0x80000];
void *HostVram_CpuPtr(unsigned int a) {
    for (unsigned w = 0; w < NWIN; w++)
        if (a >= kWindows[w].base && a - kWindows[w].base < kWindows[w].size) {
#ifdef __vita__
            sVramTouchGen++;
            sVramDirtyWinMask |= (u8)(1u << w);
#endif
            return sWinMem[w] + (a - kWindows[w].base);
        }
    static int reported;
    if (!reported++) fprintf(stderr, "vram: CPU address %08x outside the VRAM windows (frame %llu)\n", a, (unsigned long long)host_frame());
    return sScratch;
}

void host_vram_init(void) {
#if HOST_MEM_RUNTIME_ALIGN
    sBanksBlock = HostMem_AlignedBlock(sizeof sBanks, 0x20000);
    for (unsigned w = 0; w < NWIN; w++) sWinMem[w] = HostMem_AlignedBlock(kWindows[w].size, kWindows[w].align);
#endif
    u32 total = 0;
    for (int i = 0; i < 9; i++) { sOffset[i] = total; total += kSize[i]; }
    int g = 0;
    for (unsigned w = 0; w < NWIN; w++)
        for (u32 off = 0; off < kWindows[w].size; off += GRANULE, g++) { sGran[g].win = sWinMem[w] + off; sGran[g].win_idx = (u8)w; }
    remap();
}
