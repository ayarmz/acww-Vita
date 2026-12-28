// PS Vita display-list cache + object-space AABB frustum culling for gpu3d_geom.c (ACWW_VITAGL_RENDER).
// Modeled after acww-3ds/ports/3ds/overlay/modern/host/gpu3d/gpu3d_geom_list.h.
// Included once inside gpu3d_geom.c immediately after execute().

enum { DL_SLOTS = 2048, DL_MAXPRIM = 1024 };
enum { DL_OK, DL_CMD, DL_CUT, DL_NOBEGIN, DL_RELATIVE, DL_BIG, DL_CHANGING, DL_WHYS };

typedef struct {
    s16 xyz[3];
    u8 ck, tk;   // 0: inherit from before piece, 1: COLOR word (cw), 2: normal index (cw)
    u32 cw, tw;
} DlVtx;

typedef struct {
    u8 nv;
    u16 v[4];
} DlPoly;

typedef struct {
    u32 first, nvtx, nnormal, npoly;
    DlVtx *vtx;
    u32 *normal;
    DlPoly *poly;
    u32 gfirst, gcount;
    u8 glit;
    s16 bb[6];
    u8 cullable;
    u8 cross_ref;
    u8 gpu_ok;
    u8 run;
    u8 fck, ftk, hasNormal;
    u32 fcw, ftw, lastNormal;
    int inpoly, strip;
} DlPiece;

typedef struct {
    u8 cmd;
    u32 param, piece;
} DlStep;

typedef struct {
    const u32 *ptr;
    u32 n, *words;
    u8 pre, state, why, changed;
    s8 gpu;
    DlStep *step;
    DlPiece *piece;
    u32 nstep, npiece, nvtx, maxnormal;
    u8 perm[4];
    s32 lastw[4];
    s16 seg_vtx[4][3];
    u8 seg_nvtx;
} DlEntry;

static DlEntry sDl[DL_SLOTS];
static uint32_t sDlSeen, sDlHits, sDlRan, sDlCulled, sDlGpuDraws, sDlWhy[DL_WHYS];
void host_boot_log(const char *msg);

static void dl_piece_free(DlPiece *p) {
    free(p->vtx);
    free(p->normal);
    free(p->poly);
}

static void dl_free(DlEntry *e) {
    for (u32 i = 0; i < e->npiece && e->piece; i++) {
        dl_piece_free(&e->piece[i]);
    }
    free(e->piece);
    free(e->step);
    free(e->words);
    memset(e, 0, sizeof *e);
}

typedef struct {
    DlStep *step;
    DlPiece *piece, cur;
    DlVtx *tv;
    u16 *tv_piece;
    u32 *tn;
    DlPoly *tp;
    u32 nstep, npiece, nvtx, pv0, nn, pp0, np;
    int any;
    int inpoly, strip;
} DlBuild;

static int dl_flush(DlBuild *b) {
    DlPiece *c = &b->cur;
    if (b->any) {
        c->first = b->pv0;
        c->nvtx = b->nvtx - b->pv0;
        c->nnormal = b->nn;
        c->npoly = b->np - b->pp0;
        c->inpoly = b->inpoly;
        c->strip = b->strip;
        c->vtx = malloc((size_t)c->nvtx * sizeof *c->vtx + 1);
        c->normal = malloc((size_t)c->nnormal * sizeof *c->normal + 1);
        c->poly = malloc((size_t)c->npoly * sizeof *c->poly + 1);
        if (!c->vtx || !c->normal || !c->poly) {
            dl_piece_free(c);
            memset(c, 0, sizeof *c);
            return 0;
        }
        memcpy(c->vtx, b->tv + b->pv0, c->nvtx * sizeof *c->vtx);
        memcpy(c->normal, b->tn, c->nnormal * sizeof *c->normal);
        memcpy(c->poly, b->tp + b->pp0, c->npoly * sizeof *c->poly);
        if (c->nvtx > 0) {
            s16 minx = c->vtx[0].xyz[0], maxx = minx;
            s16 miny = c->vtx[0].xyz[1], maxy = miny;
            s16 minz = c->vtx[0].xyz[2], maxz = minz;
            for (u32 j = 1; j < c->nvtx; j++) {
                const s16 *p = c->vtx[j].xyz;
                if (p[0] < minx) minx = p[0]; else if (p[0] > maxx) maxx = p[0];
                if (p[1] < miny) miny = p[1]; else if (p[1] > maxy) maxy = p[1];
                if (p[2] < minz) minz = p[2]; else if (p[2] > maxz) maxz = p[2];
            }
            c->bb[0] = minx; c->bb[1] = miny; c->bb[2] = minz;
            c->bb[3] = maxx; c->bb[4] = maxy; c->bb[5] = maxz;
            c->cullable = 1;
        } else {
            c->cullable = 0;
        }
        b->step[b->nstep++] = (DlStep){0, 0, b->npiece};
        b->piece[b->npiece++] = *c;
    }
    memset(c, 0, sizeof *c);
    b->any = 0;
    b->pv0 = b->nvtx;
    b->nn = 0;
    b->pp0 = b->np;
    return 1;
}

static int dl_convert(DlEntry *e, const u32 *v, u32 n) {
    DlBuild b = {0};
    b.step = malloc((4 * (size_t)n + 2) * sizeof *b.step);
    b.piece = malloc((4 * (size_t)n + 2) * sizeof *b.piece);
    b.tv = malloc((size_t)n * sizeof *b.tv);
    b.tv_piece = malloc((size_t)n * sizeof *b.tv_piece);
    b.tn = malloc((size_t)n * sizeof *b.tn);
    b.tp = malloc((size_t)n * sizeof *b.tp);
    int why = DL_OK;
    if (!b.step || !b.piece || !b.tv || !b.tv_piece || !b.tn || !b.tp) why = DL_CMD;
    int begun = 0, haveVtx = 0, type = 0;
    u32 prim = 0, vi[4] = {0}, i = 0;
    u8 pt[4] = {0, 1, 2, 3};
    s32 lastw[4] = {-1, -1, -1, -1};
    s16 xyz[3] = {0};
    while (i < n && !why) {
        u32 cmds = v[i], need = 0;
        for (u32 c = cmds; c; c >>= 8) need += kParams[c & 0xff];
        if (i + 1 + need > n) { why = DL_CUT; break; }
        i++;
        for (; cmds && !why; cmds >>= 8) {
            u8 c = (u8)(cmds & 0xff);
            const u32 *p = &v[i];
            i += kParams[c];
            if (!c || c == 0x41) continue;
            if (c == 0x14 || c == 0x40) {
                if (!dl_flush(&b)) { why = DL_CMD; break; }
                b.step[b.nstep++] = (DlStep){c, p[0], 0};
                if (c == 0x40) {
                    type = (int)(p[0] & 3u);
                    b.inpoly = 0;
                    b.strip = 0;
                    prim = 0;
                    begun = 1;
                }
                continue;
            }
            DlPiece *cur = &b.cur;
            if (c == 0x20) { cur->fck = 1; cur->fcw = p[0] & 0x7fff; b.any = 1; continue; }
            if (c == 0x21) {
                u32 key = p[0] & 0x3fffffffu, k = 0;
                while (k < b.nn && b.tn[k] != key) k++;
                if (k == b.nn) b.tn[b.nn++] = key;
                cur->fck = 2;
                cur->fcw = k;
                cur->hasNormal = 1;
                cur->lastNormal = key;
                b.any = 1;
                continue;
            }
            if (c == 0x22) { cur->ftk = 1; cur->ftw = p[0]; b.any = 1; continue; }
            if (c < 0x23 || c > 0x28) { why = DL_CMD; break; }
            if (!begun) { why = DL_NOBEGIN; break; }
            if (!haveVtx && c != 0x23 && c != 0x24) { why = DL_RELATIVE; break; }
            haveVtx = 1;
            switch (c) {
            case 0x23:
                xyz[0] = (s16)p[0];
                xyz[1] = (s16)(p[0] >> 16);
                xyz[2] = (s16)p[1];
                break;
            case 0x24:
                xyz[0] = (s16)((p[0] & 0x3ff) << 6);
                xyz[1] = (s16)((p[0] >> 10 & 0x3ff) << 6);
                xyz[2] = (s16)((p[0] >> 20 & 0x3ff) << 6);
                break;
            case 0x25: xyz[0] = (s16)p[0]; xyz[1] = (s16)(p[0] >> 16); break;
            case 0x26: xyz[0] = (s16)p[0]; xyz[2] = (s16)(p[0] >> 16); break;
            case 0x27: xyz[1] = (s16)p[0]; xyz[2] = (s16)(p[0] >> 16); break;
            case 0x28:
                xyz[0] += (s16)((p[0] & 0x3ff) << 6) >> 6;
                xyz[1] += (s16)((p[0] >> 10 & 0x3ff) << 6) >> 6;
                xyz[2] += (s16)((p[0] >> 20 & 0x3ff) << 6) >> 6;
                break;
            }
            if (++prim > DL_MAXPRIM) { why = DL_BIG; break; }
            DlVtx *d = &b.tv[b.nvtx];
            memcpy(d->xyz, xyz, sizeof xyz);
            d->ck = cur->fck;
            d->cw = cur->fcw;
            d->tk = cur->ftk;
            d->tw = cur->ftw;
            b.tv_piece[b.nvtx] = (u16)b.npiece;
            b.any = 1;
            lastw[pt[b.inpoly]] = (s32)b.nvtx;
            vi[b.inpoly] = b.nvtx++;
            b.inpoly++;
            if (b.inpoly != (type & 1 ? 4 : 3)) continue;
            DlPoly *pl = &b.tp[b.np++];
            pl->nv = (u8)(type & 1 ? 4 : 3);
            if (type == 2 && (b.strip & 1)) {
                pl->v[0] = (u16)vi[1]; pl->v[1] = (u16)vi[0]; pl->v[2] = (u16)vi[2];
            } else if (type == 3) {
                pl->v[0] = (u16)vi[0]; pl->v[1] = (u16)vi[1]; pl->v[2] = (u16)vi[3]; pl->v[3] = (u16)vi[2];
            } else {
                for (u32 k = 0; k < pl->nv; k++) pl->v[k] = (u16)vi[k];
            }
            if (type == 2) {
                b.strip++;
                u8 t = pt[0]; pt[0] = pt[1]; pt[1] = pt[2]; pt[2] = t;
                u32 u = vi[0]; vi[0] = vi[1]; vi[1] = vi[2]; vi[2] = u;
                b.inpoly = 2;
            } else if (type == 3) {
                b.strip++;
                u8 t0 = pt[0], t1 = pt[1];
                pt[0] = pt[2]; pt[1] = pt[3]; pt[2] = t0; pt[3] = t1;
                u32 u0 = vi[0], u1 = vi[1];
                vi[0] = vi[2]; vi[1] = vi[3]; vi[2] = u0; vi[3] = u1;
                b.inpoly = 2;
            } else {
                b.inpoly = 0;
            }
        }
    }
    if (!why && !dl_flush(&b)) why = DL_CMD;
    if (!why) {
        // Cross-piece vertex references (strips across BEGIN_VTXS/MTX_RESTORE) or unfinished trailing primitives
        // cannot be safely box-culled without skipping shared vertices.
        for (u32 p = 0; p < b.npiece; p++) {
            DlPiece *pc = &b.piece[p];
            for (u32 k = 0; k < pc->npoly; k++) {
                const DlPoly *pl = &pc->poly[k];
                for (u8 m = 0; m < pl->nv; m++) {
                    u32 vidx = pl->v[m];
                    if (vidx < pc->first || vidx >= pc->first + pc->nvtx) {
                        pc->cullable = 0;
                        pc->cross_ref = 1;
                        u16 owner = b.tv_piece[vidx];
                        if (owner < b.npiece) {
                            b.piece[owner].cullable = 0;
                            b.piece[owner].cross_ref = 1;
                        }
                    }
                }
            }
        }
        e->step = malloc((size_t)b.nstep * sizeof *b.step + 1);
        e->piece = malloc((size_t)b.npiece * sizeof *b.piece + 1);
        if (!e->step || !e->piece) {
            why = DL_CMD;
        } else {
            memcpy(e->step, b.step, b.nstep * sizeof *b.step);
            memcpy(e->piece, b.piece, b.npiece * sizeof *b.piece);
            e->nstep = b.nstep;
            e->npiece = b.npiece;
            e->nvtx = b.nvtx;
            for (u32 k = 0; k < b.npiece; k++) {
                if (b.piece[k].nnormal > e->maxnormal) e->maxnormal = b.piece[k].nnormal;
            }
            for (int k = 0; k < 4; k++) {
                e->perm[k] = pt[k];
                e->lastw[k] = lastw[k];
            }
            e->seg_nvtx = 0;
            for (u32 pi = 0; pi < e->npiece && e->seg_nvtx < 4; pi++) {
                const DlPiece *pc = &e->piece[pi];
                for (u32 vi = 0; vi < pc->nvtx && e->seg_nvtx < 4; vi++) {
                    e->seg_vtx[e->seg_nvtx][0] = pc->vtx[vi].xyz[0];
                    e->seg_vtx[e->seg_nvtx][1] = pc->vtx[vi].xyz[1];
                    e->seg_vtx[e->seg_nvtx][2] = pc->vtx[vi].xyz[2];
                    e->seg_nvtx++;
                }
            }
        }
    }
    if (why) {
        for (u32 k = 0; k < b.npiece && b.piece; k++) dl_piece_free(&b.piece[k]);
        dl_piece_free(&b.cur);
        free(e->step);
        free(e->piece);
        e->step = 0;
        e->piece = 0;
    }
    free(b.step);
    free(b.piece);
    free(b.tv);
    free(b.tv_piece);
    free(b.tn);
    free(b.tp);
    return why;
}

static DlEntry *dl_entry(const u32 *v, u32 n, u32 pre) {
    sDlSeen++;
    u32 h = (((uintptr_t)v >> 2) * 2654435761u) >> 21;
    DlEntry *e = 0;
    for (u32 k = 0; k < 4; k++) {
        DlEntry *c = &sDl[(h + k) & (DL_SLOTS - 1)];
        if (c->ptr == v) { e = c; break; }
        if (!e && !c->state) e = c;
    }
    if (!e) e = &sDl[h & (DL_SLOTS - 1)];
    u32 skip = pre != 0;
    if (e->state == 1 && e->why == DL_CHANGING && e->ptr == v) { sDlWhy[DL_CHANGING]++; return 0; }
    int same = e->state && e->ptr == v && e->n == n + skip && e->pre == skip && (!skip || e->words[0] == pre);
    if (same && n > 0) {
        u32 m = n - 1u;
        same &= (e->words[skip] == v[0]) &
                (e->words[skip + (m >> 2)] == v[m >> 2]) &
                (e->words[skip + (m >> 1)] == v[m >> 1]) &
                (e->words[skip + m] == v[m]);
    }
    if (same) {
        sDlHits++;
    } else {
        u8 changed = (u8)(e->state && e->ptr == v ? e->changed + 1 : 0);
        dl_free(e);
        if (changed >= 3) {
            e->ptr = v;
            e->state = 1;
            e->why = DL_CHANGING;
            e->changed = changed;
            sDlWhy[DL_CHANGING]++;
            return 0;
        }
        e->words = malloc((size_t)(n + skip) * sizeof *v);
        if (!e->words) return 0;
        if (skip) e->words[0] = pre;
        memcpy(e->words + skip, v, n * sizeof *v);
        e->ptr = v;
        e->n = n + skip;
        e->pre = (u8)skip;
        e->changed = changed;
#ifdef ACWW_VITA_PERF_LOG
        {
            extern uint64_t vita_perf_now_us(void);
            extern void vita_perf_add_dl_convert(uint32_t us);
            uint64_t _dlc_t0 = vita_perf_now_us();
            e->why = (u8)dl_convert(e, e->words, n + skip);
            vita_perf_add_dl_convert((uint32_t)(vita_perf_now_us() - _dlc_t0));
        }
#else
        e->why = (u8)dl_convert(e, e->words, n + skip);
#endif
        e->state = e->why ? 1 : 2;
    }
    if (e->state == 1) { sDlWhy[e->why]++; return 0; }
    return e;
}

static G3Vertex *sLv;
static int *sLvRamIdx;
static u32 sLvN;
static u8 (*sLit)[3];
static u32 sLitN;

static int dl_scratch(const DlEntry *e) {
    if (e->nvtx > sLvN) {
        G3Vertex *p = realloc(sLv, (size_t)e->nvtx * sizeof *p);
        if (!p) return 0;
        sLv = p;
        int *ri = realloc(sLvRamIdx, (size_t)e->nvtx * sizeof *ri);
        if (!ri) return 0;
        sLvRamIdx = ri;
        sLvN = e->nvtx;
    }
    if (e->maxnormal > sLitN) {
        void *p = realloc(sLit, (size_t)e->maxnormal * sizeof *sLit);
        if (!p) return 0;
        sLit = p;
        sLitN = e->maxnormal;
    }
    return 1;
}

static int sDlMore, sDlMoreLit, sDlOwed, sDlRunOut, sLvRamIdxReady;
static u32 sDlMoreEnd, sDlCurNvtx;
static void dl_owed(void) {
    if (sDlOwed) { sDlOwed = 0; lighting(); }
}

static int dl_box_out(const DlPiece *pc) {
    if (pc->bb[0] > pc->bb[3]) return 1;
    update_clip();
    static float plane[6][4], planeAbs[6][3];
    static u32 planeGen = 0;
    if (planeGen != sClipGen) {
    planeGen = sClipGen;
    for (int i = 0; i < 3; i++) {
        float f = (float)sClipNum[i] / (float)sClipDen[i] + (i < 2 ? 0.15f : 0.0f);
        for (int side = 0; side < 2; side++) {
            float *pl = plane[2 * i + side];
            float sg = side ? -1.0f : 1.0f;
            for (int j = 0; j < 3; j++) {
                float v = sg * (float)sClip.m[4 * j + i] + f * (float)sClip.m[4 * j + 3];
                pl[j] = v;
                planeAbs[2 * i + side][j] = v < 0.0f ? -v : v;
            }
            pl[3] = 4096.0f * (sg * (float)sClip.m[12 + i] + f * (float)sClip.m[15]);
        }
    }
    }
    float c[3], e[3];
    for (int j = 0; j < 3; j++) {
        c[j] = ((float)pc->bb[j] + (float)pc->bb[3 + j]) * 0.5f;
        e[j] = ((float)pc->bb[3 + j] - (float)pc->bb[j]) * 0.5f;
    }
    for (int k = 0; k < 6; k++) {
        float d = plane[k][0] * c[0] + plane[k][1] * c[1] + plane[k][2] * c[2] + plane[k][3] +
                  planeAbs[k][0] * e[0] + planeAbs[k][1] * e[1] + planeAbs[k][2] * e[2];
        if (d < 0.0f) return 1;
    }
    return 0;
}

static void dl_texcoord(u32 w, s16 raw[2], s16 coord[2]) {
    raw[0] = (s16)w;
    raw[1] = (s16)(w >> 16);
    if ((sTexParam >> 30) == 1) {
        for (int i = 0; i < 2; i++)
            coord[i] = (s16)(((s64)raw[0] * sTex.m[i] + (s64)raw[1] * sTex.m[4 + i] + sTex.m[8 + i] + sTex.m[12 + i]) >> 12);
    } else {
        coord[0] = raw[0];
        coord[1] = raw[1];
    }
}

static void dl_polygon(const DlPoly *pl) {
    sPolyDone = 1;
    sPolySerial++;
    const int nv = (int)pl->nv;
    const G3Vertex *v[4];
    for (int i = 0; i < nv; i++) v[i] = &sLv[pl->v[i]];
    s64 ax = v[1]->pos[0] - v[0]->pos[0], ay = v[1]->pos[1] - v[0]->pos[1], aw = v[1]->pos[3] - v[0]->pos[3];
    s64 bx = v[2]->pos[0] - v[0]->pos[0], by = v[2]->pos[1] - v[0]->pos[1], bw = v[2]->pos[3] - v[0]->pos[3];
    s64 nx = ay * bw - aw * by, ny = aw * bx - ax * bw, nw = ax * by - ay * bx;
    s64 dot = nx * v[0]->pos[0] + ny * v[0]->pos[1] + nw * v[0]->pos[3];
    int facing = dot >= 0;
    u32 attr = sCurPolyAttr;
    int culled = facing ? !(attr & 0x80) : !(attr & 0x40);
    sPolyOutcome = 0;
    sPolyNOut = 0;
    if (culled) {
        sStripValid = 0;
        sPolyOutcome = 1;
        return;
    }
    int anyFront = 0, far = 0;
    for (int i = 0; i < nv; i++) {
        if (v[i]->pos[3] > 0) anyFront = 1;
        if (v[i]->pos[2] > v[i]->pos[3]) far = 1;
    }
    if (!anyFront || (far && !(attr & (1u << 12)))) {
        sPolyOutcome = far ? 3 : 2;
        sStripValid = 0;
        return;
    }
    int need = 0;
    for (int i = 0; i < nv; i++) {
        if (sLvRamIdx[pl->v[i]] < 0) need++;
    }
    if (sNumPolys >= MAX_POLYGONS || sNumVerts + need > MAX_VERTICES) {
        sRamOverflow = 1;
        g3_feature(F_RAM_OVERFLOW);
        sPolyOutcome = 5;
        sStripValid = 0;
        return;
    }
    G3Polygon *poly = &sPolyRam[sBank][sNumPolys];
    G3Vertex *ram = sVertexRam[sBank];
    for (int i = 0; i < nv; i++) {
        u16 vi = pl->v[i];
        int idx = sLvRamIdx[vi];
        if (idx < 0) {
            idx = sNumVerts++;
            sLvRamIdx[vi] = idx;
            ram[idx] = sLv[vi];
        }
        poly->v[i] = &ram[idx];
    }
    poly->nv = nv;
    poly->attr = attr;
    poly->texparam = sTexParam;
    poly->texpal = sTexPal;
    poly->facing = (u8)facing;
    u32 alpha = attr >> 16 & 31;
    int fmt = sTexParam >> 26 & 7;
    poly->translucent = (u8)((alpha > 0 && alpha < 31) || fmt == 1 || fmt == 6);
    {
        int mode = (int)(attr >> 4 & 3u);
        poly->shadowMask = (u8)(mode == 3 && (attr >> 24 & 63) == 0);
        poly->shadow = (u8)(mode == 3 && (attr >> 24 & 63) != 0);
    }
    poly->line = 0;
    poly->degenerate = 0;
    poly->wbuffer = (u8)(sFlushParam >> 1 & 1);
    poly->index = sNumPolys;
    poly->sortKey = poly->translucent ? 0x10000u : 0;
    sNumPolys++;
    if (!poly->translucent) sNumOpaque++;
    sPolyNOut = nv;
}

typedef struct { u32 tw, cw; u8 tk, kind; } DlCarry;

static int dl_gpu_store(DlPiece *pc, DlCarry *cy) {
    if (pc->cross_ref) {
        for (u32 j = 0; j < pc->nvtx; j++) {
            const DlVtx *d = &pc->vtx[j];
            if (d->tk) { cy->tw = d->tw; cy->tk = 1; }
            if (d->ck) { cy->kind = d->ck; cy->cw = d->ck == 2 ? pc->normal[d->cw] : d->cw; }
        }
        pc->gcount = 0;
        return 0;
    }
    u32 ni = 0, bad = 0;
    for (u32 k = 0; k < pc->npoly; k++) {
        ni += (pc->poly[k].nv - 2) * 3;
        for (u32 i = 0; i < pc->poly[k].nv; i++) {
            bad |= ((u32)pc->poly[k].v[i] - pc->first >= pc->nvtx);
        }
    }
    G3GpuVertex *gv = malloc(pc->nvtx * sizeof *gv + 1);
    G3GpuVertex *tri = malloc(ni * sizeof *tri + 1);
    if (!gv || !tri) bad = 1;
    for (u32 j = 0; j < pc->nvtx; j++) {
        const DlVtx *d = &pc->vtx[j];
        if (d->tk) { cy->tw = d->tw; cy->tk = 1; }
        if (d->ck) { cy->kind = d->ck; cy->cw = d->ck == 2 ? pc->normal[d->cw] : d->cw; }
        if (bad) continue;
        if (!j) pc->glit = (u8)(cy->kind == 2);
        if (!cy->tk || !cy->kind || pc->glit != (cy->kind == 2)) { bad = 1; continue; }
        G3GpuVertex *o = &gv[j];
        o->pos[0] = (float)d->xyz[0];
        o->pos[1] = (float)d->xyz[1];
        o->pos[2] = (float)d->xyz[2];
        if (pc->glit) {
            o->cn[0] = (float)sx10(cy->cw);
            o->cn[1] = (float)sx10(cy->cw >> 10);
            o->cn[2] = (float)sx10(cy->cw >> 20);
        } else {
            for (int c = 0; c < 3; c++) {
                u32 c5 = (cy->cw >> (5 * c)) & 31u;
                o->cn[c] = c5 ? (float)(c5 * 2u + 1u) * (1.0f / 63.0f) : 0.0f;
            }
        }
        o->tc[0] = (float)(s16)cy->tw;
        o->tc[1] = (float)(s16)(cy->tw >> 16);
    }
    if (!bad && ni > 0) {
        u32 n = 0;
        for (u32 k = 0; k < pc->npoly; k++) {
            for (u32 i = 1; i + 1 < pc->poly[k].nv; i++) {
                tri[n++] = gv[(u32)pc->poly[k].v[0] - pc->first];
                tri[n++] = gv[(u32)pc->poly[k].v[i] - pc->first];
                tri[n++] = gv[(u32)pc->poly[k].v[i + 1] - pc->first];
            }
        }
    }
    pc->gcount = ni;
    int ok = !bad && (!ni || gpu3d_vita_mesh_store(tri, ni, &pc->gfirst));
    free(gv);
    free(tri);
    return ok;
}

static int dl_gpu_entry(DlEntry *e) {
    if (!e->gpu) {
        e->gpu = 1;
        DlCarry cy = {0};
        DlPiece *run = 0;
        for (u32 k = 0; k < e->nstep; k++) {
            if (e->step[k].cmd == 0x14 && cy.kind == 2) cy.kind = 0;
            if (e->step[k].cmd) {
                if (e->step[k].cmd != 0x40) run = 0;
                continue;
            }
            DlPiece *pc = &e->piece[e->step[k].piece];
            pc->gpu_ok = (u8)dl_gpu_store(pc, &cy);
            if (!pc->gpu_ok) {
                run = 0;
                pc->run = 0;
                continue;
            }
            int first = !run;
            if (first) {
                run = pc;
                pc->run = 1;
            }
            if (!pc->nvtx) {
                if (first) {
                    static const s16 kEmptyBb[6] = { 32767, 32767, 32767, -32768, -32768, -32768 };
                    memcpy(pc->bb, kEmptyBb, sizeof pc->bb);
                }
                continue;
            }
            for (int c = 0; c < 3; c++) {
                if (pc->bb[c] < run->bb[c]) run->bb[c] = pc->bb[c];
                if (pc->bb[3 + c] > run->bb[3 + c]) run->bb[3 + c] = pc->bb[3 + c];
            }
        }
    }
    return 1;
}

static const DlEntry *sDlCurEntry = 0;

static inline void dl_seg_add_vtx(u16 seg, s32 x, s32 y, s32 z) {
    if (seg == NO_SEG) return;
    G3Seg *sg = &sSegRam[sBank][seg];
    if (sg->n < 4) {
        if (sg->n == 0) {
            sg->anchor[0] = x;
            sg->anchor[1] = y;
            sg->anchor[2] = z;
            g3_seg_set_world(sg, x, y, z);
        }
        sg->sig = (sg->sig ^ (u32)x) * 16777619u;
        sg->sig = (sg->sig ^ (u32)y) * 16777619u;
        sg->sig = (sg->sig ^ (u32)z) * 16777619u;
        sg->n++;
    }
}

static inline u16 dl_ensure_seg(void) {
    if (sCurSeg == NO_SEG && sNumSegs < MAX_SEGS) {
        G3Seg *sg = &sSegRam[sBank][sNumSegs];
        memcpy(sg->m, sClip.m, sizeof sg->m);
        sg->sig = 2166136261u;
        sg->n = 0;
        sg->paired = 0;
        sg->has_world = 0;
        sCurSeg = (u16)sNumSegs++;
        if (sDlCurEntry && sDlCurEntry->seg_nvtx > 0) {
            for (u8 i = 0; i < sDlCurEntry->seg_nvtx; i++) {
                dl_seg_add_vtx(sCurSeg,
                               sDlCurEntry->seg_vtx[i][0],
                               sDlCurEntry->seg_vtx[i][1],
                               sDlCurEntry->seg_vtx[i][2]);
            }
        }
    }
    return sCurSeg;
}

static int dl_piece_gpu(const DlPiece *pc) {
    if (!pc->gcount) return 1;
    const u32 attr = sCurPolyAttr;
    if (!(attr & 0xc0u)) return 1;
    if (((attr >> 4) & 3u) == 3u) return 0;  // shadow polygons stay on CPU path
    if ((sTexParam >> 30) >= 2u) return 0;
    if ((sTexParam >> 30) == 1u && (sTex.m[1] || sTex.m[4])) return 0;
    if (sNumGpuDraws >= MAX_GPU_DRAWS) return 0;

    G3GpuDraw *d = &sGpuDrawRam[sBank][sNumGpuDraws];
    const u32 pa = (attr >> 16) & 31u;
    const float alpha = (float)(pa ? pa : 31u) * (1.0f / 31.0f);
    if (pc->glit) {
        memset(d->lcol, 0, sizeof d->lcol);
        memset(d->ldir, 0, sizeof d->ldir);
        for (int k = 0; k < 3; k++) d->base[k] = (float)sEmission[k];
        for (int l = 0; l < 4; l++) {
            if (!(attr & (1u << l))) continue;
            for (int k = 0; k < 3; k++) {
                if (sSpecular[k] * sLightColor[l][k]) return 0;
                d->base[k] += (float)(sAmbient[k] * sLightColor[l][k]) * (1.0f / 32.0f);
                d->lcol[l][k] = (float)(sDiffuse[k] * sLightColor[l][k]) * (1.0f / (32.0f * 31.0f));
            }
            for (int j = 0; j < 3; j++) {
                d->ldir[l][j] = -((float)sLightDir[l][0] * (float)sVec.m[4 * j] +
                                  (float)sLightDir[l][1] * (float)sVec.m[4 * j + 1] +
                                  (float)sLightDir[l][2] * (float)sVec.m[4 * j + 2]) *
                                 (1.0f / (512.0f * 4096.0f * 4096.0f));
            }
        }
        for (int k = 0; k < 3; k++) d->base[k] *= (1.0f / 31.0f);
    }
    d->base[3] = alpha;

    const int fmt = (int)((sTexParam >> 26) & 7u);
    const int trans = (pa > 0 && pa < 31u) || fmt == 1 || fmt == 6;
    static const float wide_clip_sx = 128.0f / (128.0f + (float)GPU3D_WIDE_X);
    static const float wide_clip_sy = 96.0f / (96.0f + (float)GPU3D_WIDE_Y);

    update_clip();
    u16 seg = dl_ensure_seg();
    if (!sDlCurEntry || sDlCurEntry->seg_nvtx == 0) {
        for (u32 j = 0; j < pc->nvtx && j < 4; j++) {
            dl_seg_add_vtx(seg, pc->vtx[j].xyz[0], pc->vtx[j].xyz[1], pc->vtx[j].xyz[2]);
        }
    }
    static u32 sGpuClipGen = 0;
    static float sGpuClip[16];
    if (sGpuClipGen != sClipGen) {
        sGpuClipGen = sClipGen;
        for (int j = 0; j < 3; j++) {
            float m0 = (float)sClip.m[4 * j + 0] * (1.0f / 16777216.0f);
            float m1 = (float)sClip.m[4 * j + 1] * (1.0f / 16777216.0f);
            float m2 = (float)sClip.m[4 * j + 2] * (1.0f / 16777216.0f);
            float m3 = (float)sClip.m[4 * j + 3] * (1.0f / 16777216.0f);
            sGpuClip[0 + j]  = m0 * wide_clip_sx;
            sGpuClip[4 + j]  = m1 * wide_clip_sy;
            sGpuClip[8 + j]  = m2;
            sGpuClip[12 + j] = m3;
        }
        {
            float m0 = (float)sClip.m[12 + 0] * (1.0f / 4096.0f);
            float m1 = (float)sClip.m[12 + 1] * (1.0f / 4096.0f);
            float m2 = (float)sClip.m[12 + 2] * (1.0f / 4096.0f);
            float m3 = (float)sClip.m[12 + 3] * (1.0f / 4096.0f);
            sGpuClip[3]  = m0 * wide_clip_sx;
            sGpuClip[7]  = m1 * wide_clip_sy;
            sGpuClip[11] = m2;
            sGpuClip[15] = m3;
        }
    }
    memcpy(d->clip, sGpuClip, sizeof d->clip);

    static const float kInvTexDim[8] = {
        1.0f / 128.0f, 1.0f / 256.0f, 1.0f / 512.0f, 1.0f / 1024.0f,
        1.0f / 2048.0f, 1.0f / 4096.0f, 1.0f / 8192.0f, 1.0f / 16384.0f
    };
    const float inv_tw = kInvTexDim[(sTexParam >> 20) & 7u];
    const float inv_th = kInvTexDim[(sTexParam >> 23) & 7u];
    if ((sTexParam >> 30) == 1u) {
        d->tex_sb[0] = (float)sTex.m[0] * (1.0f / 4096.0f) * inv_tw;
        d->tex_sb[1] = (float)sTex.m[5] * (1.0f / 4096.0f) * inv_th;
        d->tex_sb[2] = (float)(sTex.m[8] + sTex.m[12]) * (1.0f / 4096.0f) * inv_tw;
        d->tex_sb[3] = (float)(sTex.m[9] + sTex.m[13]) * (1.0f / 4096.0f) * inv_th;
    } else {
        d->tex_sb[0] = inv_tw;
        d->tex_sb[1] = inv_th;
        d->tex_sb[2] = 0.0f;
        d->tex_sb[3] = 0.0f;
    }

    d->first = pc->gfirst;
    d->count = pc->gcount;
    d->attr = attr;
    d->texparam = sTexParam;
    d->texpal = sTexPal;
    d->glit = pc->glit;
    d->translucent = (uint8_t)trans;
    d->wbuffer = (uint8_t)((sFlushParam >> 1) & 1u);
    d->seg = seg;

    sNumGpuDraws++;
    sDlGpuDraws++;
    return 1;
}

static void dl_piece(const DlPiece *pc, int use_gpu) {
    u8 col0[3];
    s16 tc0[2] = {sTexCoord[0], sTexCoord[1]};
    memcpy(col0, sVtxColor, 3);
    const int piece_gpu = use_gpu && pc->gpu_ok;

    if (!piece_gpu && pc->cullable && dl_box_out(pc)) {
        sDlMore = 0;
        sDlCulled++;
        if (pc->nvtx) memcpy(sVtx, pc->vtx[pc->nvtx - 1].xyz, sizeof sVtx);
        sVtxCount += (int)pc->nvtx;
        if (pc->fck == 0) {
            memcpy(sVtxColor, col0, 3);
        } else if (pc->fck == 1) {
            sVtxColor[0] = (u8)(pc->fcw & 31);
            sVtxColor[1] = (u8)((pc->fcw >> 5) & 31);
            sVtxColor[2] = (u8)((pc->fcw >> 10) & 31);
            sCurLightRec = -1;
        } else if (pc->hasNormal) {
            u32 w = pc->lastNormal;
            sNormal[0] = sx10(w);
            sNormal[1] = sx10(w >> 10);
            sNormal[2] = sx10(w >> 20);
            sDlOwed = 1;
        }
        if (pc->fck == 1) sDlOwed = 0;
        if (pc->ftk) dl_texcoord(pc->ftw, sTexRaw, sTexCoord);
        if (pc->hasNormal) {
            sNormal[0] = sx10(pc->lastNormal);
            sNormal[1] = sx10(pc->lastNormal >> 10);
            sNormal[2] = sx10(pc->lastNormal >> 20);
        }
        sVtxInPoly = pc->inpoly;
        sStripPolys = pc->strip;
        sStripValid = 0;
        return;
    }

    int gpu_ok = 0;
    if (piece_gpu) {
        if (pc->run) sDlRunOut = dl_box_out(pc);
        if (sDlRunOut) {
            sDlMore = 0;
            sDlCulled++;
            gpu_ok = 1;
        } else if (sDlMore && pc->gcount && pc->gfirst == sDlMoreEnd && pc->glit == sDlMoreLit && sNumGpuDraws > 0) {
            sGpuDrawRam[sBank][sNumGpuDraws - 1].count += pc->gcount;
            sDlMoreEnd += pc->gcount;
            gpu_ok = 1;
        } else {
            gpu_ok = dl_piece_gpu(pc);
            sDlMore = gpu_ok && pc->gcount && (sCurPolyAttr & 0xc0u);
            sDlMoreEnd = pc->gfirst + pc->gcount;
            sDlMoreLit = pc->glit;
        }
    }
    if (gpu_ok) {
        if (pc->nvtx) memcpy(sVtx, pc->vtx[pc->nvtx - 1].xyz, sizeof sVtx);
        sVtxCount += (int)pc->nvtx;
        if (pc->fck == 0) {
            memcpy(sVtxColor, col0, 3);
        } else if (pc->fck == 1) {
            sVtxColor[0] = (u8)(pc->fcw & 31);
            sVtxColor[1] = (u8)((pc->fcw >> 5) & 31);
            sVtxColor[2] = (u8)((pc->fcw >> 10) & 31);
            sCurLightRec = -1;
        } else if (pc->hasNormal) {
            u32 w = pc->lastNormal;
            sNormal[0] = sx10(w);
            sNormal[1] = sx10(w >> 10);
            sNormal[2] = sx10(w >> 20);
            sDlOwed = 1;
        }
        if (pc->fck == 1) sDlOwed = 0;
        if (pc->ftk) dl_texcoord(pc->ftw, sTexRaw, sTexCoord);
        if (pc->hasNormal) {
            sNormal[0] = sx10(pc->lastNormal);
            sNormal[1] = sx10(pc->lastNormal >> 10);
            sNormal[2] = sx10(pc->lastNormal >> 20);
        }
        sVtxInPoly = pc->inpoly;
        sStripPolys = pc->strip;
        sStripValid = 0;
        return;
    }

    sDlMore = 0;
    if (!sLvRamIdxReady && sDlCurNvtx > 0) {
        memset(sLvRamIdx, -1, (size_t)sDlCurNvtx * sizeof *sLvRamIdx);
        sLvRamIdxReady = 1;
    }
    if (sDlOwed) {
        s16 n0[3] = {sNormal[0], sNormal[1], sNormal[2]};
        (void)n0;
        dl_owed();
        memcpy(col0, sVtxColor, 3);
    }
    for (u32 k = 0; k < pc->nnormal; k++) {
        u32 w = pc->normal[k];
        sNormal[0] = sx10(w);
        sNormal[1] = sx10(w >> 10);
        sNormal[2] = sx10(w >> 20);
        lighting();
        memcpy(sLit[k], sVtxColor, 3);
    }

    if (pc->nvtx) {
        update_clip();
        u16 seg = dl_ensure_seg();
        u32 lastTw = 0;
        s16 raw[2] = {0}, coord[2] = {0};
        int haveTw = 0;
        for (u32 j = 0; j < pc->nvtx; j++) {
            const DlVtx *d = &pc->vtx[j];
            G3Vertex *o = &sLv[pc->first + j];
            s64 x = d->xyz[0], y = d->xyz[1], z = d->xyz[2];
            for (int i = 0; i < 4; i++)
                o->pos[i] = (s32)((x * sClip.m[i] + y * sClip.m[4 + i] + z * sClip.m[8 + i] + 0x1000 * (s64)sClip.m[12 + i]) >> 12);
            o->obj[0] = (s32)x;
            o->obj[1] = (s32)y;
            o->obj[2] = (s32)z;
            o->seg = seg;
            if (!sDlCurEntry || sDlCurEntry->seg_nvtx == 0) {
                dl_seg_add_vtx(seg, (s32)x, (s32)y, (s32)z);
            }
            u8 cw[3];
            const u8 *c = col0;
            if (d->ck == 1) {
                cw[0] = (u8)(d->cw & 31);
                cw[1] = (u8)((d->cw >> 5) & 31);
                cw[2] = (u8)((d->cw >> 10) & 31);
                c = cw;
            } else if (d->ck == 2) {
                c = sLit[d->cw];
            }
            for (int i = 0; i < 3; i++) o->color[i] = c[i] ? (c[i] << 4 | 0xf) : 0;
            if (d->tk) {
                if (!haveTw || lastTw != d->tw) {
                    dl_texcoord(d->tw, raw, coord);
                    lastTw = d->tw;
                    haveTw = 1;
                }
                o->tex[0] = coord[0];
                o->tex[1] = coord[1];
            } else {
                o->tex[0] = tc0[0];
                o->tex[1] = tc0[1];
            }
        }
        for (u32 k = 0; k < pc->npoly; k++) dl_polygon(&pc->poly[k]);
        memcpy(sVtx, pc->vtx[pc->nvtx - 1].xyz, sizeof sVtx);
    }

    sVtxCount += (int)pc->nvtx;
    if (pc->fck == 0) {
        memcpy(sVtxColor, col0, 3);
    } else if (pc->fck == 1) {
        sVtxColor[0] = (u8)(pc->fcw & 31);
        sVtxColor[1] = (u8)((pc->fcw >> 5) & 31);
        sVtxColor[2] = (u8)((pc->fcw >> 10) & 31);
        sCurLightRec = -1;
    } else {
        memcpy(sVtxColor, sLit[pc->fcw], 3);
    }
    if (pc->ftk) dl_texcoord(pc->ftw, sTexRaw, sTexCoord);
    if (pc->hasNormal) {
        sNormal[0] = sx10(pc->lastNormal);
        sNormal[1] = sx10(pc->lastNormal >> 10);
        sNormal[2] = sx10(pc->lastNormal >> 20);
    }
    sVtxInPoly = pc->inpoly;
    sStripPolys = pc->strip;
    sStripValid = 0;
}

static void dl_run(DlEntry *e) {
    G3Vertex old[4];
    memcpy(old, sTemp, sizeof old);
    int use_gpu = dl_gpu_entry(e);
    sLvRamIdxReady = 0;
    sDlCurNvtx = e->nvtx;
    sDlMore = 0;
    sDlOwed = 0;
    sDlRunOut = 0;
    sCurSeg = NO_SEG;
    sDlCurEntry = e;
    for (u32 k = 0; k < e->nstep; k++) {
        const DlStep *st = &e->step[k];
        if (st->cmd) {
            if (st->cmd == 0x14) sDlCurEntry = 0;
            if (st->cmd != 0x40) { dl_owed(); sDlMore = 0; sDlRunOut = 0; }
            execute(st->cmd, &st->param);
        } else dl_piece(&e->piece[st->piece], use_gpu);
    }
    dl_owed();
    sDlCurEntry = 0;
    if (sLvRamIdxReady) {
        for (int i = 0; i < 4; i++) {
            if (e->lastw[i] >= 0) old[i] = sLv[e->lastw[i]];
        }
    }
    for (int i = 0; i < 4; i++) {
        sTemp[i] = old[e->perm[i]];
    }
    if (e->pre) {
        sPackCmds = 0;
        sPackLeft = 0;
        sPackParamsLeft = 0;
    }
}

static int dl_try(const u32 *v, u32 n, u32 pre) {
    if ((sTexParam >> 30) >= 2) return 0;
    DlEntry *e = dl_entry(v, n, pre);
    if (!e || !dl_scratch(e)) return 0;
    dl_run(e);
    sDlRan++;
    return 1;
}

// The GPU mesh store (gpu3d_vitagl.c) is a bump allocator that is reset when it runs full: every display list's GPU copy
// is dropped (it is rebuilt lazily when the list is next drawn) and the GPU draws queued so far are discarded.
void gpu3d_vita_dl_reset_gpu(void) {
    for (u32 i = 0; i < DL_SLOTS; i++) {
        if (sDl[i].state && sDl[i].gpu) sDl[i].gpu = 0;
    }
    sNumGpuDraws = 0;
}

// DO NOT REMOVE / DO NOT REFACTOR:
// Clears the display-list cache (including permanent DL_CHANGING blacklists) on scene/room
// transitions. ACWW reloads room/acre .nsbmd display lists into the same deterministic scene
// heap addresses; without this reset, entering a house a 2nd time trips changed >= 3
// (DL_CHANGING) permanently until restart, forcing floors off the GPU path onto the CPU path
// and causing 60 FPS floor wobble and outdoor tile seams. Pure CPU free/memset (no GL calls).
void gpu3d_vita_dl_reset_scene(void) {
    for (u32 i = 0; i < DL_SLOTS; i++) {
        if (sDl[i].state) dl_free(&sDl[i]);
    }
    sNumGpuDraws = 0;
}

void gpu3d_vita_log_dl_stats(void) {
    char buf[224];
    snprintf(buf, sizeof buf,
             "[g3d] dl: seen=%u hits=%u ran=%u cull=%u gpu=%u why=cmd:%u/cut:%u/nob:%u/rel:%u/big:%u/chg:%u npoly=%d",
             (unsigned)sDlSeen, (unsigned)sDlHits, (unsigned)sDlRan, (unsigned)sDlCulled, (unsigned)sDlGpuDraws,
             (unsigned)sDlWhy[DL_CMD], (unsigned)sDlWhy[DL_CUT], (unsigned)sDlWhy[DL_NOBEGIN],
             (unsigned)sDlWhy[DL_RELATIVE], (unsigned)sDlWhy[DL_BIG], (unsigned)sDlWhy[DL_CHANGING],
             gG3Render.npoly);
    host_boot_log(buf);
    sDlSeen = sDlHits = sDlRan = sDlCulled = sDlGpuDraws = 0;
    memset(sDlWhy, 0, sizeof sDlWhy);
}
