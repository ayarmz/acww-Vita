// mwcc-flags: -nothumb -O4,p
// NitroSDK gx_load3d.c: GX_LoadTex, autoload_2 0x021120a8-0x0211220c. ARM code, mwcc 1.2/base.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#include "uptr.h"
#include "host_mem.h"
typedef int s32;

extern s32 data_0213bfec; // GXi_DmaId
extern u32 data_021fcbf4; // sTexLCDCBlk1 (VRAM addresses: LCDC)
extern u32 data_021fcc04; // sTexLCDCBlk2
extern u32 data_021fcc08; // sSzTexBlk1
void MI_DmaCopy32(s32 dmaNo, const void *src, void *dest, u32 size); // MI_DmaCopy32
void MIi_CpuCopy32(const void *src, void *dest, u32 size);            // MI_CpuCopy32
void MI_DmaCopy32Async(s32 dmaNo, const void *src, void *dest, u32 size, void *callback, void *arg); // MI_DmaCopy32Async

// GXi_DmaCopy32
static inline void GXi_DmaCopy32(s32 dmaNo, const void *src, void *dest, u32 size) {
    if (dmaNo != -1 && size > 48) {
        MI_DmaCopy32(dmaNo, src, dest, size);
    } else {
        MIi_CpuCopy32(src, dest, size);
    }
}

// GXi_DmaCopy32Async
static inline void GXi_DmaCopy32Async(s32 dmaNo, const void *src, void *dest, u32 size, void *callback, void *arg) {
    if (dmaNo != -1) {
        MI_DmaCopy32Async(dmaNo, src, dest, size, callback, arg);
    } else {
        MIi_CpuCopy32(src, dest, size);
    }
}

// GX_LoadTex
void GX_LoadTex(const void *pSrc, u32 dstSlotOffset, u32 szByte) {
#ifdef __vita__
    extern int gpu3d_port_slot_free(void);
    extern void gpu3d_port_slot_write(u32 off, const void *src, u32 len);
    if (!pSrc || !szByte) return;
    if (dstSlotOffset >= 0x60000u && dstSlotOffset + szByte <= 0x80000u && gpu3d_port_slot_free()) {
        gpu3d_port_slot_write(dstSlotOffset - 0x60000u, pSrc, szByte);
        return;
    }
    if (!data_021fcbf4) return;
    if (data_021fcc04 && dstSlotOffset + szByte >= data_021fcc08) {
        if (dstSlotOffset >= data_021fcc08) {
            MIi_CpuCopy32(pSrc, host_vram_lcdc_direct(data_021fcc04 + dstSlotOffset - data_021fcc08, szByte), szByte);
        } else {
            u32 sz = data_021fcc08 - dstSlotOffset;
            MIi_CpuCopy32(pSrc, host_vram_lcdc_direct(data_021fcbf4 + dstSlotOffset, sz), sz);
            MIi_CpuCopy32((const u8 *)pSrc + sz, host_vram_lcdc_direct(data_021fcc04, szByte - sz), szByte - sz);
        }
    } else {
        MIi_CpuCopy32(pSrc, host_vram_lcdc_direct(data_021fcbf4 + dstSlotOffset, szByte), szByte);
    }
#else
    void *pLCDC;

    if (0 == data_021fcc04) {
        pLCDC = HostVram_CpuPtr(data_021fcbf4 + dstSlotOffset);
    } else {
        if (dstSlotOffset + szByte < data_021fcc08) {
            pLCDC = HostVram_CpuPtr(data_021fcbf4 + dstSlotOffset);
        } else if (dstSlotOffset >= data_021fcc08) {
            pLCDC = HostVram_CpuPtr(data_021fcc04 + dstSlotOffset - data_021fcc08);
        } else {
            void *pLCDC2 = HostVram_CpuPtr(data_021fcc04);
            u32 sz = data_021fcc08 - dstSlotOffset;

            pLCDC = HostVram_CpuPtr(data_021fcbf4 + dstSlotOffset);
            GXi_DmaCopy32(data_0213bfec, pSrc, pLCDC, sz);
            GXi_DmaCopy32Async(data_0213bfec, (void *)((u8 *)pSrc + sz), pLCDC2, szByte - sz, 0, 0);
            return;
        }
    }
    GXi_DmaCopy32Async(data_0213bfec, pSrc, pLCDC, szByte, 0, 0);
#endif
}
