#ifdef __vita__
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

extern "C" void Port_FtrSetUnit(int x, int z, unsigned short old, unsigned short item) {
    if (!vita_config_get_outdoor_ftr() || !Scene_InTown() || old == item) return;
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
