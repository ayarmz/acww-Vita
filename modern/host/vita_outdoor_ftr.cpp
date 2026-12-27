#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "vita_config.h"
#include "vita_perf.h"
#include "sys/Heap.h"
#include "actor/Actor.h"
#include "town/BlockMap.h"
#include "proto/autoload_2/unk_020e8558.h"
#include "net/CommManager.h"

struct FtrFp { s32 kind, dir; };
struct FtrTile { s16 x, z; };
extern "C" {
u16 *BlockMap_GetItemPtr(BlockMap *g, s32 hx, s32 hy, s32 lx, s32 ly, u8 layer);
FtrFp *FtrFootprint_Init(FtrFp *p, u16 *item);
s32 FtrFootprint_GetTileCount(FtrFp *p);
FtrTile *FtrFootprint_GetTileOffset(FtrFp *p, u32 idx);
void *PlayerActor_GetActor(s32 id);
BOOL Scene_InTown();
BOOL TownBlockMap_IsBuried(void *g, s32 x, s32 z);
void *GameProc_CreateChild(u32 profile, void *parent, u32 param, u32 d);
extern BlockMap *gSceneBlockMap;
extern void *gActorDefaultParent;
extern void *sFurnitureManager;
int gpu3d_port_slot_free(void);
BOOL FtrMgr_HasActorAtTown(s32 x, s32 z);
BOOL FtrActor_IsPosClearOfCharacters(void *pos, s32 a, s32 b, s32 c, s32 d);
void FieldPos_FromUnitCenter(void *v, s32 x, s32 z);
void FieldPos_ToUnit(s32 *ox, s32 *oz, VecFx32 *v);
void PlayerActor_OffsetByAngle(VecFx32 *out, void *o, const VecFx32 *in, const s16 *ang, const s32 *p);
s32 Item_GetFurnitureIndex(void *p);
const char *pxi7_save_path(void);
extern void *gCommManager;
extern u32 sPlttVramUsed, sPlttVramSize;
}

enum {
    FTR_LO = 0x3000, FTR_END = 0x4ba4, COVERED = 0xf031, EMPTY = 0xfff1, LEAVES = 8,
    FTR_MGR = 0xc5,
    POOL_TEX = 0x2000, POOL_PLTT = 0x80, PLTT_SPARE = 0x400, PORT_SLOT = 0x60000, PORT_SIZE = 0x20000,
};

extern "C" {
s32 gFtrSpawnBlockX, gFtrSpawnBlockZ;
}
static int sPoolTown;
static u32 sPoolTexNext;
static u32 sTownMax;

extern "C" void Port_FtrPoolBegin(int on) {
    sPoolTown = on && gpu3d_port_slot_free();
    sPoolTexNext = 0;
    if (on) {
        sTownMax = (sPoolTown && sPlttVramSize - sPlttVramUsed >= PORT_SIZE / POOL_TEX * POOL_PLTT + PLTT_SPARE)
                   ? (PORT_SIZE / POOL_TEX) : 0;
    }
}
extern "C" void Port_FtrPoolEnd(void) { sPoolTown = 0; }
extern "C" u32 Port_FtrTownMax(void) { return sTownMax; }
extern "C" int Port_FtrPoolTexKey(u32 size, u32 *key) {
    if (!sPoolTown || sPoolTexNext + size > PORT_SIZE) return 0;
    *key = ((PORT_SLOT + sPoolTexNext) >> 3) & 0xffff;
    sPoolTexNext += size;
    return 1;
}

static BOOL is_ftr(u16 v) { return v >= FTR_LO && v < FTR_END; }
static u16 *tile(s32 x, s32 z) {
    BlockMap *g = gSceneBlockMap;
    return (g && x >= 0 && z >= 0) ? BlockMap_GetItemPtr(g, x >> 4, z >> 4, x & 15, z & 15, 0) : 0;
}
static u16 key_of(s32 x, s32 z) { return (u16)((x & 0xff) | ((z & 0xff) << 8)); }

static u16 sLeaf[LEAVES];
static u8 sLeafLanded[LEAVES], sLeafNext;
static int sLeafActive = 0;

static int leaf_find(u16 k) {
    if (!sLeafActive) return -1;
    for (int i = 0; i < LEAVES; i++)
        if (sLeaf[i] == k + 1) return i;
    return -1;
}
static void leaf_purge(void) {
    if (!sLeafActive) return;
    for (int i = 0; i < LEAVES; i++) {
        if (sLeaf[i]) {
            u16 k = (u16)(sLeaf[i] - 1), *t = tile(k & 0xff, k >> 8);
            if (t && is_ftr(*t)) sLeafLanded[i] = 1;
            else if (sLeafLanded[i]) { sLeaf[i] = 0; sLeafActive--; }
        }
    }
}
static u32 footprint(FtrFp *fp, u16 *item) {
    FtrFootprint_Init(fp, item);
    return (fp->kind >= 0 && fp->kind < 3) ? (u32)FtrFootprint_GetTileCount(fp) : 1;
}
static BOOL solid_ftr(s32 x, s32 z) {
    u16 *t = tile(x, z);
    return t && is_ftr(*t) && leaf_find(key_of(x, z)) < 0 && !TownBlockMap_IsBuried(gSceneBlockMap, x, z);
}
static BOOL covered_by_other(s32 x, s32 z, s32 ax, s32 az, s32 *ox = 0, s32 *oz = 0) {
    for (s32 dz = -1; dz <= 1; dz++) {
        for (s32 dx = -1; dx <= 1; dx++) {
            s32 px = x + dx, pz = z + dz;
            if ((px == ax && pz == az) || !solid_ftr(px, pz)) continue;
            FtrFp fp;
            u32 n = footprint(&fp, tile(px, pz));
            for (u32 i = 1; i < n; i++) {
                FtrTile *t = FtrFootprint_GetTileOffset(&fp, i);
                if (px + t->x == x && pz + t->z == z) {
                    if (ox) *ox = px, *oz = pz;
                    return TRUE;
                }
            }
        }
    }
    return FALSE;
}
enum { TRACKED_MAX = 512 };
static BlockMap *sTrackedMap;
static int sTrackedValid;
static int sTrackedFull;
static u16 sTracked[TRACKED_MAX];
static int sTrackedCount;

static void track_add(s32 x, s32 z) {
    if (sTrackedFull || x < 0 || z < 0 || x > 255 || z > 255) return;
    u16 k = key_of(x, z);
    for (int i = 0; i < sTrackedCount; i++) {
        if (sTracked[i] == k) return;
    }
    if (sTrackedCount < TRACKED_MAX) sTracked[sTrackedCount++] = k;
    else sTrackedFull = 1;
}

static void squares(u16 item, s32 x, s32 z, BOOL mark) {
    FtrFp fp;
    u32 n = footprint(&fp, &item);
    for (u32 i = 1; i < n; i++) {
        FtrTile *t = FtrFootprint_GetTileOffset(&fp, i);
        u16 *q = tile(x + t->x, z + t->z);
        if (!q) continue;
        if (mark && *q == EMPTY) { *q = COVERED; track_add(x + t->x, z + t->z); }
        else if (!mark && *q == COVERED && !covered_by_other(x + t->x, z + t->z, x, z)) *q = EMPTY;
    }
}
static void rescan(BOOL on) {
    BlockMap *g = gSceneBlockMap;
    if (!g) return;
    if (g != sTrackedMap || !sTrackedValid || sTrackedFull) {
        sTrackedCount = 0;
        sTrackedFull = 0;
        s32 bw = g->width, bh = g->height;
        for (s32 bz = 0; bz < bh; bz++) {
            for (s32 bx = 0; bx < bw; bx++) {
                u16 *t0 = BlockMap_GetItemPtr(g, bx, bz, 0, 0, 0);
                if (!t0) continue;
                u16 *t1 = BlockMap_GetItemPtr(g, bx, bz, 1, 0, 0);
                u16 *t16 = BlockMap_GetItemPtr(g, bx, bz, 0, 1, 0);
                u16 *t255 = BlockMap_GetItemPtr(g, bx, bz, 15, 15, 0);
                if (t1 == t0 + 1 && t16 == t0 + 16 && t255 == t0 + 255) {
                    for (s32 i = 0; i < 256; i++) {
                        u16 v = t0[i];
                        if (v == COVERED || is_ftr(v)) {
                            track_add((bx << 4) | (i & 15), (bz << 4) | (i >> 4));
                        }
                    }
                } else {
                    for (s32 ly = 0; ly < 16; ly++) {
                        for (s32 lx = 0; lx < 16; lx++) {
                            u16 *t = BlockMap_GetItemPtr(g, bx, bz, lx, ly, 0);
                            if (t && (*t == COVERED || is_ftr(*t))) {
                                track_add((bx << 4) | lx, (bz << 4) | ly);
                            }
                        }
                    }
                }
            }
        }
        sTrackedMap = g;
        sTrackedValid = 1;
    }
    if (sTrackedFull) {
        s32 w = g->width * 16, h = g->height * 16;
        for (s32 z = 0; z < h; z++) {
            for (s32 x = 0; x < w; x++) {
                u16 *t = tile(x, z);
                if (t && *t == COVERED && (!on || !covered_by_other(x, z, -1, -1))) *t = EMPTY;
            }
        }
        for (s32 z = 0; on && z < h; z++) {
            for (s32 x = 0; x < w; x++) {
                if (solid_ftr(x, z)) squares(*tile(x, z), x, z, TRUE);
            }
        }
        return;
    }
    int n = sTrackedCount;
    for (int i = 0; i < n; i++) {
        s32 x = sTracked[i] & 0xff, z = sTracked[i] >> 8;
        u16 *t = tile(x, z);
        if (t && *t == COVERED && (!on || !covered_by_other(x, z, -1, -1))) *t = EMPTY;
    }
    if (on) {
        for (int i = 0; i < n; i++) {
            s32 x = sTracked[i] & 0xff, z = sTracked[i] >> 8;
            if (solid_ftr(x, z)) squares(*tile(x, z), x, z, TRUE);
        }
    }
    int out = 0;
    for (int i = 0; i < sTrackedCount; i++) {
        s32 x = sTracked[i] & 0xff, z = sTracked[i] >> 8;
        u16 *t = tile(x, z);
        if (t && (*t == COVERED || is_ftr(*t))) sTracked[out++] = sTracked[i];
    }
    sTrackedCount = out;
}

static BOOL piece_on(s32 x, s32 z, s32 *px, s32 *pz) {
    if (solid_ftr(x, z)) return *px = x, *pz = z, TRUE;
    u16 *t = tile(x, z);
    return t && *t == COVERED && covered_by_other(x, z, -1, -1, px, pz);
}

extern "C" void Port_FtrReachAhead(void *player, VecFx32 *v) {
    if (!vita_config_get_outdoor_ftr() || !Scene_InTown()) return;
    s32 x, z, px, pz;
    FieldPos_ToUnit(&x, &z, v);
    if (solid_ftr(x, z)) return;
    if (!piece_on(x, z, &px, &pz)) {
        Actor *p = (Actor *)player;
        static const s32 kFar = 0xccd * 2;
        VecFx32 t;
        PlayerActor_OffsetByAngle(&t, p, &p->position, &p->rotY, &kFar);
        FieldPos_ToUnit(&x, &z, &t);
        if (!piece_on(x, z, &px, &pz)) return;
    }
    s32 c[3];
    FieldPos_FromUnitCenter(c, px, pz);
    v->x = c[0], v->z = c[2];
}

extern "C" u16 Port_FtrTownItem(s32 x, s32 z) {
    return (vita_config_get_outdoor_ftr() && solid_ftr(x, z)) ? *tile(x, z) : 0;
}

extern "C" BOOL Port_FtrTownClear(s32 x, s32 z, u16 item) {
    FtrFp fp;
    u32 n = footprint(&fp, &item);
    Actor *me = (Actor *)PlayerActor_GetActor(4);
    for (u32 i = 0; i < n; i++) {
        s32 tx = x, tz = z;
        if (i) {
            FtrTile *t = FtrFootprint_GetTileOffset(&fp, i);
            tx += t->x, tz += t->z;
        }
        s32 v[3];
        FieldPos_FromUnitCenter(v, tx, tz);
        if (!FtrActor_IsPosClearOfCharacters(v, 0x1000, 0x1000, 0x800, 0x800)) return FALSE;
        if (me && (u32)(me->position.x - v[0] + 0x1800) < 0x3000 && (u32)(me->position.z - v[2] + 0x1800) < 0x3000)
            return FALSE;
    }
    return TRUE;
}

static int sScanned = -1;
static void *sOwner;

extern "C" void Port_FtrBeginDraw(void *fo) {
#if defined(__vita__) && defined(ACWW_VITA_PERF_LOG)
    struct ScopedFtrDraw {
        uint64_t t0;
        ScopedFtrDraw() : t0(vita_perf_now_us()) {}
        ~ScopedFtrDraw() { vita_perf_add_ftr_draw((uint32_t)(vita_perf_now_us() - t0)); }
    } _perf_fd;
#endif
    int on = vita_config_get_outdoor_ftr() && Scene_InTown();
    if (fo != sOwner) sOwner = fo, sScanned = -1;
    if (on != sScanned) rescan(on), sScanned = on;
    if (!on) return;
    leaf_purge();
    if (!sFurnitureManager) GameProc_CreateChild(FTR_MGR, gActorDefaultParent, 0, 0);
}

extern "C" void Port_FtrRelease(void) {
    sOwner = 0;
    sScanned = -1;
    sTrackedMap = 0;
    sTrackedValid = 0;
    sTrackedFull = 0;
    sTrackedCount = 0;
    sLeafActive = 0;
    __builtin_memset(sLeaf, 0, sizeof sLeaf);
}

extern "C" int Port_FtrDraw(void *fo, unsigned short *cell, int x, int z, void *mtx) {
    (void)fo, (void)mtx;
    if (!is_ftr(*cell)) return 0;
    return vita_config_get_outdoor_ftr() && leaf_find(key_of(x, z)) < 0 && FtrMgr_HasActorAtTown(x, z);
}

extern "C" BOOL Port_FtrTownUsable(void) {
    return vita_config_get_outdoor_ftr() && !((CommManager *)gCommManager)->isOnline();
}

extern "C" const unsigned char *Port_FtrShape(unsigned short *p, int x, int z) {
    static const u8 kNone[4] = {0, 0, 0, 0};
    (void)x, (void)z;
    if (!p) return 0;
    u16 v = *p;
    if (v != COVERED && !is_ftr(v)) return 0;
    return (vita_config_get_outdoor_ftr() && Scene_InTown()) ? kNone : 0;
}

enum { OFTR_MAGIC = 0x5254464Fu, OFTR_VER = 1, OFTR_MAX = 512 };
struct OftrHeader { u32 magic; u16 version; u16 count; u32 reserved; };
struct OftrEntry  { u8 x; u8 z; u16 ftrIndex; u8 flags; u8 gyroidBeat; u16 reserved; };

static OftrEntry sTownStates[OFTR_MAX];
static u16 sTownStateCount = 0;
static int sStateLoaded = 0;
static volatile int sStateDirty = 0;
static volatile int sStateLock = 0;

static inline void oftr_lock(void) { while (__atomic_test_and_set(&sStateLock, __ATOMIC_ACQUIRE)) {} }
static inline void oftr_unlock(void) { __atomic_clear(&sStateLock, __ATOMIC_RELEASE); }

static int oftr_read_all(SceUID fd, void *dst, u32 n) {
    u8 *p = (u8 *)dst;
    u32 got = 0;
    while (got < n) {
        int r = sceIoRead(fd, p + got, n - got);
        if (r <= 0) return 0;
        got += (u32)r;
    }
    return 1;
}

static int oftr_write_all(SceUID fd, const void *src, u32 n) {
    const u8 *p = (const u8 *)src;
    u32 put = 0;
    while (put < n) {
        int r = sceIoWrite(fd, p + put, n - put);
        if (r <= 0) return 0;
        put += (u32)r;
    }
    return 1;
}

static void oftr_ensure_loaded_locked(void) {
    if (sStateLoaded) return;
    sStateLoaded = 1;
    sTownStateCount = 0;
    const char *sp = pxi7_save_path();
    if (!sp || !*sp) return;
    char path[1088];
    snprintf(path, sizeof path, "%s.oftr", sp);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return;
    OftrHeader hdr;
    if (oftr_read_all(fd, &hdr, sizeof hdr) &&
        hdr.magic == OFTR_MAGIC &&
        hdr.version == OFTR_VER &&
        hdr.count <= OFTR_MAX) {
        if (hdr.count == 0 || oftr_read_all(fd, sTownStates, (u32)hdr.count * sizeof(OftrEntry))) {
            sTownStateCount = hdr.count;
        }
    }
    sceIoClose(fd);
}

static int oftr_find_locked(u8 x, u8 z) {
    for (u16 i = 0; i < sTownStateCount; i++) {
        if (sTownStates[i].x == x && sTownStates[i].z == z) return (int)i;
    }
    return -1;
}

static int oftr_remove_locked(u8 x, u8 z) {
    int idx = oftr_find_locked(x, z);
    if (idx < 0) return 0;
    sTownStateCount--;
    if ((u16)idx < sTownStateCount) {
        sTownStates[idx] = sTownStates[sTownStateCount];
    }
    __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
    return 1;
}

extern "C" void Port_FtrTrackTile(s32 x, s32 z) {
    if (vita_config_get_outdoor_ftr() && Scene_InTown()) {
        track_add(x, z);
    }
}

extern "C" int Port_FtrTownFindBest(s32 px, s32 pz, s32 maxDist, s32 *ox, s32 *oz, u16 *oit) {
    if (!sTrackedValid || sTrackedFull || gSceneBlockMap != sTrackedMap) return 0;
    s32 best = maxDist;
    s32 bx = 0, bz = 0;
    u16 bit = 0;
    for (int i = 0; i < sTrackedCount; i++) {
        s32 x = sTracked[i] & 0xff, z = sTracked[i] >> 8;
        s32 dx = x >= px ? x - px : px - x;
        s32 dz = z >= pz ? z - pz : pz - z;
        s32 d = dx > dz ? dx : dz;
        if (d >= best) continue;
        if (FtrMgr_HasActorAtTown(x, z)) continue;
        u16 it = Port_FtrTownItem(x, z);
        if (it != 0 && Port_FtrTownClear(x, z, it)) {
            best = d;
            bx = x;
            bz = z;
            bit = it;
        }
    }
    *ox = bx;
    *oz = bz;
    *oit = bit;
    return 1;
}

extern "C" s32 Port_FtrTownGetSwitch(s32 x, s32 z) {
    if (x < 0 || z < 0 || x > 255 || z > 255) return 0;
    u16 *t = tile(x, z);
    if (!t || !is_ftr(*t)) return 0;
    u16 fi = (u16)Item_GetFurnitureIndex(t);
    s32 res = 0;
    oftr_lock();
    oftr_ensure_loaded_locked();
    int idx = oftr_find_locked((u8)x, (u8)z);
    if (idx >= 0 && sTownStates[idx].ftrIndex == fi && (sTownStates[idx].flags & 1u)) {
        res = 1;
    }
    oftr_unlock();
    return res;
}

extern "C" void Port_FtrTownSetSwitch(s32 x, s32 z, u8 on) {
    if (x < 0 || z < 0 || x > 255 || z > 255) return;
    u16 *t = tile(x, z);
    oftr_lock();
    oftr_ensure_loaded_locked();
    if (!t || !is_ftr(*t)) {
        oftr_remove_locked((u8)x, (u8)z);
        oftr_unlock();
        return;
    }
    u16 fi = (u16)Item_GetFurnitureIndex(t);
    int idx = oftr_find_locked((u8)x, (u8)z);
    if (idx >= 0) {
        OftrEntry *e = &sTownStates[idx];
        u8 oldFlags = (e->ftrIndex == fi) ? e->flags : 0u;
        u8 newFlags = (u8)((oldFlags & ~1u) | (on ? 1u : 0u));
        if (newFlags == 0u) {
            oftr_remove_locked((u8)x, (u8)z);
        } else if (e->ftrIndex != fi || e->flags != newFlags) {
            e->ftrIndex = fi;
            e->flags = newFlags;
            if (!(oldFlags & 2u)) e->gyroidBeat = 0;
            __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
        }
    } else if (on && sTownStateCount < OFTR_MAX) {
        OftrEntry *e = &sTownStates[sTownStateCount++];
        e->x = (u8)x;
        e->z = (u8)z;
        e->ftrIndex = fi;
        e->flags = 1u;
        e->gyroidBeat = 0u;
        e->reserved = 0u;
        __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
    }
    oftr_unlock();
}

extern "C" s32 Port_FtrTownGetGyroidBeat(s32 x, s32 z) {
    if (x < 0 || z < 0 || x > 255 || z > 255) return -1;
    u16 *t = tile(x, z);
    if (!t || !is_ftr(*t)) return -1;
    u16 fi = (u16)Item_GetFurnitureIndex(t);
    s32 res = -1;
    oftr_lock();
    oftr_ensure_loaded_locked();
    int idx = oftr_find_locked((u8)x, (u8)z);
    if (idx >= 0 && sTownStates[idx].ftrIndex == fi && (sTownStates[idx].flags & 2u)) {
        res = (s32)sTownStates[idx].gyroidBeat;
    }
    oftr_unlock();
    return res;
}

extern "C" s32 Port_FtrTownSetGyroidBeat(s32 x, s32 z, s32 beat) {
    if (x < 0 || z < 0 || x > 255 || z > 255) return 0;
    u16 *t = tile(x, z);
    if (!t || !is_ftr(*t)) return 0;
    u16 fi = (u16)Item_GetFurnitureIndex(t);
    u8 b = (u8)(beat & 0xf);
    oftr_lock();
    oftr_ensure_loaded_locked();
    int idx = oftr_find_locked((u8)x, (u8)z);
    if (idx >= 0) {
        OftrEntry *e = &sTownStates[idx];
        u8 oldFlags = (e->ftrIndex == fi) ? e->flags : 0u;
        u8 newFlags = (u8)(oldFlags | 2u);
        if (e->ftrIndex != fi || e->flags != newFlags || e->gyroidBeat != b) {
            e->ftrIndex = fi;
            e->flags = newFlags;
            e->gyroidBeat = b;
            __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
        }
    } else if (sTownStateCount < OFTR_MAX) {
        OftrEntry *e = &sTownStates[sTownStateCount++];
        e->x = (u8)x;
        e->z = (u8)z;
        e->ftrIndex = fi;
        e->flags = 2u;
        e->gyroidBeat = b;
        e->reserved = 0u;
        __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
    }
    oftr_unlock();
    return 1;
}

extern "C" s32 Port_FtrTownRemoveGyroidBeat(s32 x, s32 z) {
    if (x < 0 || z < 0 || x > 255 || z > 255) return 0;
    oftr_lock();
    oftr_ensure_loaded_locked();
    int idx = oftr_find_locked((u8)x, (u8)z);
    if (idx >= 0) {
        OftrEntry *e = &sTownStates[idx];
        if (e->flags & 2u) {
            e->flags &= ~2u;
            e->gyroidBeat = 0u;
            if (e->flags == 0u) {
                oftr_remove_locked((u8)x, (u8)z);
            } else {
                __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
            }
        }
    }
    oftr_unlock();
    return 1;
}

extern "C" void vita_outdoor_ftr_flush_sidecar(void) {
    if (!__atomic_load_n(&sStateDirty, __ATOMIC_ACQUIRE)) return;
    const char *sp = pxi7_save_path();
    if (!sp || !*sp) return;
    static OftrEntry sSnap[OFTR_MAX];
    oftr_lock();
    u16 cnt = sTownStateCount;
    if (cnt > 0) memcpy(sSnap, sTownStates, (size_t)cnt * sizeof(OftrEntry));
    __atomic_store_n(&sStateDirty, 0, __ATOMIC_RELEASE);
    oftr_unlock();

    char dst[1088], tmp[1096];
    snprintf(dst, sizeof dst, "%s.oftr", sp);
    snprintf(tmp, sizeof tmp, "%s.oftr.tmp", sp);
    SceUID fd = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
        return;
    }
    OftrHeader hdr;
    hdr.magic = OFTR_MAGIC;
    hdr.version = OFTR_VER;
    hdr.count = cnt;
    hdr.reserved = 0u;
    int ok = oftr_write_all(fd, &hdr, sizeof hdr);
    if (ok && cnt > 0) {
        ok = oftr_write_all(fd, sSnap, (u32)cnt * sizeof(OftrEntry));
    }
    sceIoClose(fd);
    if (ok) {
        sceIoRemove(dst);
        if (sceIoRename(tmp, dst) < 0) {
            sceIoRemove(tmp);
            __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
        }
    } else {
        sceIoRemove(tmp);
        __atomic_store_n(&sStateDirty, 1, __ATOMIC_RELEASE);
    }
}

extern "C" void Port_FtrSetUnit(int x, int z, unsigned short old, unsigned short item) {
    if (!vita_config_get_outdoor_ftr() || !Scene_InTown() || old == item) return;
    if (is_ftr(old) && (!is_ftr(item) || ((old & ~3u) != (item & ~3u)))) {
        if (x >= 0 && z >= 0 && x <= 255 && z <= 255) {
            oftr_lock();
            oftr_ensure_loaded_locked();
            oftr_remove_locked((u8)x, (u8)z);
            oftr_unlock();
        }
    }
    if (is_ftr(old)) squares(old, x, z, FALSE);
    if (is_ftr(item) || item == COVERED) track_add(x, z);
    if (solid_ftr(x, z)) squares(item, x, z, TRUE);
}

static u16 sDropping;
extern "C" unsigned short Port_FtrDropItem(unsigned short item) {
    sDropping = 0;
    if (!vita_config_get_outdoor_ftr() || !is_ftr(item) || !Scene_InTown()) return item;
    Actor *p = (Actor *)PlayerActor_GetActor(4);
    if (p) item = (u16)((item & ~3) | (((u32)(u16)(p->rotY + 0x2000) >> 14) & 3));
    leaf_purge();
    sDropping = item;
    return item;
}
extern "C" void Port_FtrDropDone(void) { sDropping = 0; }
extern "C" int Port_FtrDropFits(void *checkFreeUnit, unsigned kind, void *map, int x, int z, void *from) {
    u16 *(*check)(u32, BlockMap *, s32, s32, void *) = (u16 *(*)(u32, BlockMap *, s32, s32, void *))checkFreeUnit;
    BlockMap *m = (BlockMap *)map;
    if (!sDropping) return TRUE;
    FtrFp fp;
    u32 n = footprint(&fp, &sDropping);
    for (u32 i = 1; i < n; i++) {
        FtrTile *t = FtrFootprint_GetTileOffset(&fp, i);
        u16 *q = check(kind, m, x + t->x, z + t->z, from);
        if (!q || *q != EMPTY) return FALSE;
    }
    return TRUE;
}

extern "C" void Port_FtrTreeDrop(int x, int z, unsigned short item) {
    if (!vita_config_get_outdoor_ftr() || !is_ftr(item) || leaf_find(key_of(x, z)) >= 0) return;
    leaf_purge();
    if (!sLeaf[sLeafNext]) sLeafActive++;
    sLeaf[sLeafNext] = (u16)(key_of(x, z) + 1);
    sLeafLanded[sLeafNext] = 0;
    sLeafNext = (u8)((sLeafNext + 1) % LEAVES);
}
#endif
