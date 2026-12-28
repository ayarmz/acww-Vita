// vitaGL hardware backend for the 3D engine (Phase 2): draws the polygon list of gpu3d_geom.c at 960x544.
// Only built with ACWW_HAVE_VITAGL. Texturing is still TODO (flat vertex colours for now).
#if defined(__vita__) && defined(ACWW_HAVE_VITAGL)

#include <stdint.h>
#include <vitaGL.h>

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

void host_boot_log(const char *msg);

#include "gpu3d.h"
#include "../vita_perf.h"
#include "../vita_port.h"
// own copy of the static texel fetch state (sImgFlat/sPalFlat) of this translation unit; shares gG3Banks/gG3VramCnt
#include "gpu3d_tex.h"

#define VGL_W 960
#define VGL_H 544
#define DS_W  256.0f
#define DS_H  192.0f
#define MAX_POLY_VERTS 10

static int g_vgl_ready = 0;
volatile int g_vita_hwdiag_mode = 0; // 0:Baseline, 1:NoDiscard, 2:RGBA8, 3:Both
static int s_tex_force_rgba8 = 0;
static G3RenderState g_render_snap;
static uint32_t s_snap_tex_gen = 0;
static int s_snap_tex_init = 0;

static uint32_t s_img_slot_gen[4];
static uint32_t s_pal_slot_gen[8];
uint32_t host_vram_bank_gen(int i);

static inline uint32_t mix_gen(uint32_t h, uint32_t v) {
    h ^= v;
    h *= 16777619u;
    return h;
}

static void update_slot_gens(const G3RenderState *rs) {
    uint32_t ig[4] = { 2166136261u, 2166136261u, 2166136261u, 2166136261u };
    uint32_t pg[8] = {
        2166136261u, 2166136261u, 2166136261u, 2166136261u,
        2166136261u, 2166136261u, 2166136261u, 2166136261u
    };
    for (int b = 0; b < 7; b++) {
        uint8_t c = rs->vramCnt[b];
        if (!(c & 0x80u) || (c & 7u) != 3u) continue;
        uint32_t bg = host_vram_bank_gen(b);
        uint32_t tag = (((uint32_t)b << 24) | ((uint32_t)c << 16)) ^ bg;
        int ofs = (c >> 3) & 3;
        if (b < 4) {
            ig[ofs] = mix_gen(ig[ofs], tag);
        } else if (b == 4) {
            for (int s = 0; s < 4; s++) pg[s] = mix_gen(pg[s], tag);
        } else {
            int s = (ofs & 1) + (ofs >> 1) * 4;
            pg[s] = mix_gen(pg[s], tag);
        }
    }
    memcpy(s_img_slot_gen, ig, sizeof(ig));
    memcpy(s_pal_slot_gen, pg, sizeof(pg));
}

static void scene_transition_reset(G3RenderState *rs);
static void mesh_store_maintenance(G3RenderState *rs);

#ifdef __vita__
extern volatile uint32_t g_vita_port_tex_slot_gen;
extern volatile uint32_t g_vita_port_tex_dirty_lo;
extern volatile uint32_t g_vita_port_tex_dirty_hi;
#endif

void gpu3d_vitagl_snapshot(void) {
    static uint32_t s_snap_port_tex_gen = 0;
    g_render_snap = gG3Render;
    scene_transition_reset(&g_render_snap);
    mesh_store_maintenance(&g_render_snap);
#ifdef __vita__
    uint32_t pgen = __atomic_load_n(&g_vita_port_tex_slot_gen, __ATOMIC_ACQUIRE);
    int port_dirty = (pgen != s_snap_port_tex_gen);
    if (gG3Banks && (!s_snap_tex_init || g_render_snap.texVramGen != s_snap_tex_gen)) {
        g3_tex_setup();
        update_slot_gens(&g_render_snap);
        if (!sNImg[3] && g_vita_port_tex_slot_used) {
            s_img_slot_gen[3] = mix_gen(s_img_slot_gen[3], pgen);
        }
        __atomic_store_n(&g_vita_port_tex_dirty_lo, IMG_SLOT, __ATOMIC_RELAXED);
        __atomic_store_n(&g_vita_port_tex_dirty_hi, 0u, __ATOMIC_RELAXED);
        s_snap_tex_gen = g_render_snap.texVramGen;
        s_snap_port_tex_gen = pgen;
        s_snap_tex_init = 1;
    } else if (gG3Banks && port_dirty) {
        if (!sNImg[3] && g_vita_port_tex_slot_used) {
            uint32_t lo = __atomic_exchange_n(&g_vita_port_tex_dirty_lo, IMG_SLOT, __ATOMIC_ACQUIRE);
            uint32_t hi = __atomic_exchange_n(&g_vita_port_tex_dirty_hi, 0u, __ATOMIC_ACQUIRE);
            if (lo < hi && hi <= IMG_SLOT) {
                memcpy(sImgFlat + 3 * IMG_SLOT + lo, g_vita_port_tex_slot + lo, hi - lo);
            } else {
                memcpy(sImgFlat + 3 * IMG_SLOT, g_vita_port_tex_slot, IMG_SLOT);
            }
            s_img_slot_gen[3] = mix_gen(s_img_slot_gen[3], pgen);
        }
        s_snap_port_tex_gen = pgen;
    }
#else
    if (gG3Banks && (!s_snap_tex_init || g_render_snap.texVramGen != s_snap_tex_gen)) {
        g3_tex_setup();
        update_slot_gens(&g_render_snap);
        s_snap_tex_gen = g_render_snap.texVramGen;
        s_snap_tex_init = 1;
    }
#endif
}

// ---- texture cache: (texparam, texpal) -> GL texture, 16-bit RGBA5551 / 32-bit RGBA8888 (open-addressed hash) ----
#define TEX_CACHE_SIZE 2048
#define TEX_CACHE_MASK (TEX_CACHE_SIZE - 1)
#define TEX_CACHE_MAX  1400
typedef struct { uint32_t texparam, texpal, last_frame, checked_frame, slot_gen, hash; uint16_t w, h; GLuint id; } TexEntry;
volatile uint32_t g_vita_tex_uploads = 0;
static TexEntry g_tex_cache[TEX_CACHE_SIZE];
static int g_tex_count = 0;
static uint32_t g_frame_num = 0;
static int g_tex_setup_done = 0;  // g3_tex_setup() ran for this frame
static uint8_t g_tex_scratch[256 * 256 * 4];
static uint16_t g_tex_scratch16[256 * 256];
static uint8_t g_tex_unfold32[256 * 256 * 4];
static uint16_t g_tex_unfold16[256 * 256];
uint32_t host_vram_tex_gen(void);

// Defer glDeleteTextures by 6 frames so vitaGL/GXM never frees or overwrites a texture still in flight
#define DEFER_DEL_RINGS 6
#define DEFER_DEL_CAP   512
static GLuint g_defer_del[DEFER_DEL_RINGS][DEFER_DEL_CAP];
static int g_defer_del_n[DEFER_DEL_RINGS];

static void tex_defer_delete(GLuint id) {
    if (!id) return;
    int r = (int)(g_frame_num % DEFER_DEL_RINGS);
    if (g_defer_del_n[r] < DEFER_DEL_CAP) {
        g_defer_del[r][g_defer_del_n[r]++] = id;
    } else {
        glDeleteTextures(1, &id);
    }
}

static void tex_flush_deferred(void) {
    int r = (int)(g_frame_num % DEFER_DEL_RINGS);
    int n = g_defer_del_n[r];
    if (n > 0) {
        glDeleteTextures(n, g_defer_del[r]);
        g_defer_del_n[r] = 0;
    }
}

static uint32_t fnv_range(uint32_t h, const uint8_t *buf, uint32_t mask, uint32_t start, uint32_t len) {
    uint32_t off = start & mask;
    if (off + len <= mask + 1u) {
        const uint32_t *w = (const uint32_t *)(buf + (off & ~3u));
        uint32_t n = len >> 2;
        for (uint32_t i = 0; i < n; i++) h = (h ^ w[i]) * 16777619u;
        if (n == 0 && len > 0) h = (h ^ w[0]) * 16777619u;
    } else {
        for (uint32_t i = 0; i < len; i += 4) h = (h ^ buf[(start + i) & mask]) * 16777619u;
    }
    return h;
}

static uint32_t tex_hash(uint32_t texparam, uint32_t texpal) {
    const int fmt = (int)((texparam >> 26) & 7u);
    const uint32_t w = 8u << ((texparam >> 20) & 7u);
    const uint32_t h = 8u << ((texparam >> 23) & 7u);
    const uint32_t npix = w * h;
    const uint32_t base = (texparam & 0xffffu) << 3;
    uint32_t hv = 2166136261u ^ texparam ^ (texpal << 16);
    uint32_t img_bytes = npix;
    uint32_t pal_base = (texpal & 0x1fffu) << 4;
    uint32_t pal_bytes = 0;
    switch (fmt) {
    case 1: img_bytes = npix;      pal_bytes = 64;  break;
    case 2: img_bytes = npix >> 2; pal_base = (texpal & 0x1fffu) << 3; pal_bytes = 8; break;
    case 3: img_bytes = npix >> 1; pal_bytes = 32;  break;
    case 4: img_bytes = npix;      pal_bytes = 512; break;
    case 5: {
        img_bytes = npix >> 2;
        uint32_t idx_base = 0x20000u + ((base & 0x1ffffu) >> 1) + (base >= 0x40000u ? 0x10000u : 0u);
        uint32_t nblocks = npix >> 4;
        hv = fnv_range(hv, sImgFlat, 0x7ffffu, idx_base, nblocks << 1);
        // Compute exact palette range referenced by the 4x4 block info words (info & 0x3fff) * 4
        uint32_t min_p = 0xffffffffu, max_p = 0u;
        for (uint32_t b = 0; b < nblocks; b++) {
            uint32_t ia = (idx_base + (b << 1)) & 0x7ffffu;
            uint32_t info = (uint32_t)sImgFlat[ia] | ((uint32_t)sImgFlat[(ia + 1u) & 0x7ffffu] << 8);
            uint32_t off = (info & 0x3fffu) << 2;
            if (off < min_p) min_p = off;
            if (off > max_p) max_p = off;
        }
        if (min_p <= max_p) {
            pal_base += min_p;
            pal_bytes = (max_p - min_p) + 8u;
            if (pal_bytes > 0x20000u) pal_bytes = 0x20000u;
        } else {
            pal_bytes = 0u;
        }
        break;
    }
    case 6: img_bytes = npix;      pal_bytes = 16;  break;
    case 7: img_bytes = npix << 1; pal_bytes = 0;   break;
    default: return hv;
    }
    hv = fnv_range(hv, sImgFlat, 0x7ffffu, base, img_bytes);
    if (pal_bytes) hv = fnv_range(hv, sPalFlat, 0x1ffffu, pal_base, pal_bytes);
    return hv;
}

static const uint8_t k5to8[32] = {
    0, 8, 16, 25, 33, 41, 49, 58, 66, 74, 82, 90, 99, 107, 115, 123,
    132, 140, 148, 156, 165, 173, 181, 189, 197, 206, 214, 222, 230, 239, 247, 255
};

static uint8_t s_tex_wrap[4096];

static void tex_cache_clear(void) {
    for (int i = 0; i < TEX_CACHE_SIZE; i++) {
        if (g_tex_cache[i].id) {
            if (g_tex_cache[i].id < 4096u) s_tex_wrap[g_tex_cache[i].id] = 0xffu;
            tex_defer_delete(g_tex_cache[i].id);
            g_tex_cache[i].id = 0;
        }
    }
    g_tex_count = 0;
}

static void tex_evict_old(void) {
    for (int i = 0; i < TEX_CACHE_SIZE; i++) {
        TexEntry *e = &g_tex_cache[i];
        if (e->id && (g_frame_num - e->last_frame > 120u)) {
            tex_defer_delete(e->id);
            memset(e, 0, sizeof(*e));
            g_tex_count--;
        }
    }
    static TexEntry tmp[TEX_CACHE_SIZE];
    memcpy(tmp, g_tex_cache, sizeof(tmp));
    memset(g_tex_cache, 0, sizeof(g_tex_cache));
    for (int i = 0; i < TEX_CACHE_SIZE; i++) {
        if (!tmp[i].id) continue;
        uint32_t j = ((tmp[i].texparam ^ (tmp[i].texparam >> 13)) + tmp[i].texpal * 2654435761u) & TEX_CACHE_MASK;
        while (g_tex_cache[j].id) j = (j + 1) & TEX_CACHE_MASK;
        g_tex_cache[j] = tmp[i];
    }
}

// call when the DS rewrote texture/palette VRAM (e.g. after a scene change)
static int s_cache_valid = 0;
void gpu3d_vitagl_invalidate_textures(void) {
    s_cache_valid = 0;
    for (int i = 0; i < TEX_CACHE_SIZE; i++) {
        if (g_tex_cache[i].id) {
            g_tex_cache[i].slot_gen = 0;
            g_tex_cache[i].checked_frame = 0;
        }
    }
}

void gpu3d_vitagl_set_vram(const uint8_t *const *banks) {
    gG3Banks = banks;
    g_tex_setup_done = 0;
    s_snap_tex_init = 0;
}

static inline void tex_apply_wrap(uint8_t wrap) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
        !(wrap & 1u) ? GL_CLAMP_TO_EDGE : (wrap & 4u) ? GL_MIRRORED_REPEAT : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
        !(wrap & 2u) ? GL_CLAMP_TO_EDGE : (wrap & 8u) ? GL_MIRRORED_REPEAT : GL_REPEAT);
}

static inline void tex_apply_wrap_cached(GLuint tex, uint8_t wrap) {
    if (tex < 4096u) {
        if (s_tex_wrap[tex] == wrap) return;
        s_tex_wrap[tex] = wrap;
    }
    tex_apply_wrap(wrap);
}

static uint32_t tex_slot_gen(uint32_t texparam, uint32_t texpal) {
    const int fmt = (int)((texparam >> 26) & 7u);
    const uint32_t w = 8u << ((texparam >> 20) & 7u);
    const uint32_t h = 8u << ((texparam >> 23) & 7u);
    const uint32_t npix = w * h;
    const uint32_t base = (texparam & 0xffffu) << 3;
    uint32_t img_bytes = npix;
    uint32_t pal_base = (texpal & 0x1fffu) << 4;
    uint32_t pal_bytes = 0;
    switch (fmt) {
    case 1: img_bytes = npix;      pal_bytes = 64;  break;
    case 2: img_bytes = npix >> 2; pal_base = (texpal & 0x1fffu) << 3; pal_bytes = 8; break;
    case 3: img_bytes = npix >> 1; pal_bytes = 32;  break;
    case 4: img_bytes = npix;      pal_bytes = 512; break;
    case 5: img_bytes = npix >> 2; pal_bytes = 0;   break;
    case 6: img_bytes = npix;      pal_bytes = 16;  break;
    case 7: img_bytes = npix << 1; pal_bytes = 0;   break;
    default: return 1u;
    }
    uint32_t sg = 2166136261u;
    if (img_bytes > 0) {
        uint32_t s0 = (base >> 17) & 3u;
        uint32_t nslots = ((base & 0x1ffffu) + img_bytes + 0x1ffffu) >> 17;
        if (nslots > 4u) nslots = 4u;
        for (uint32_t k = 0; k < nslots; k++) {
            sg = mix_gen(sg, s_img_slot_gen[(s0 + k) & 3u]);
        }
    }
    if (fmt == 5) {
        sg = mix_gen(sg, s_img_slot_gen[1]);
        for (int s = 0; s < 8; s++) sg = mix_gen(sg, s_pal_slot_gen[s]);
    } else if (pal_bytes > 0) {
        uint32_t p0 = (pal_base >> 14) & 7u;
        uint32_t p1 = ((pal_base + pal_bytes - 1u) >> 14) & 7u;
        sg = mix_gen(sg, s_pal_slot_gen[p0]);
        if (p1 != p0) sg = mix_gen(sg, s_pal_slot_gen[p1]);
    }
    return sg ? sg : 1u;
}

static inline uint16_t bgr555_to_5551(uint16_t c, uint16_t a1) {
    return (uint16_t)(((c & 31u) << 11) | (((c >> 5) & 31u) << 6) | (((c >> 10) & 31u) << 1) | a1);
}

static inline int wrap_has_mirror(uint8_t wrap) {
    return ((wrap & 5u) == 5u) || ((wrap & 10u) == 10u);
}

static inline int wrap_can_unfold_mirror(uint32_t texparam) {
    const uint8_t wrap = (uint8_t)((texparam >> 16) & 0xfu);
    const int ms = ((wrap & 5u) == 5u);
    const int mt = ((wrap & 10u) == 10u);
    if (!ms && !mt) return 0;
    const int w = 8 << ((texparam >> 20) & 7u);
    const int h = 8 << ((texparam >> 23) & 7u);
    const int w2 = ms ? (w << 1) : w;
    const int h2 = mt ? (h << 1) : h;
    return (w2 <= 512 && h2 <= 512);
}

static inline uint32_t tex_cache_key_tp(uint32_t texparam) {
    uint32_t raw = texparam & 0x3ff0ffffu;
    if (wrap_can_unfold_mirror(texparam)) {
        const uint8_t wrap = (uint8_t)((texparam >> 16) & 0xfu);
        if ((wrap & 5u) == 5u) raw |= (1u << 18);
        if ((wrap & 10u) == 10u) raw |= (1u << 19);
    }
    return raw;
}

static GLuint tex_get(uint32_t texparam, uint32_t texpal, GLuint bound_tex) {
    const uint32_t raw_tp = texparam & 0x3ff0ffffu;  // drop the texgen mode (30..31) and wrap (16..19) bits
    const uint32_t key_tp = tex_cache_key_tp(texparam);
    const int unfold_s = (int)((key_tp >> 18) & 1u);
    const int unfold_t = (int)((key_tp >> 19) & 1u);
    const int fmt = (int)((raw_tp >> 26) & 7u);
    texpal = fmt == 7 ? 0u : (texpal & 0x1fffu);
    const uint32_t cur_gen = tex_slot_gen(raw_tp, texpal);
    uint32_t slot = ((key_tp ^ (key_tp >> 13)) + texpal * 2654435761u) & TEX_CACHE_MASK;
    TexEntry *hit = NULL;
    for (;;) {
        TexEntry *e = &g_tex_cache[slot];
        if (!e->id) break;
        if (e->texparam == key_tp && e->texpal == texpal) {
            e->last_frame = g_frame_num;
            if (e->slot_gen == cur_gen) return e->id;
            hit = e;
            break;
        }
        slot = (slot + 1) & TEX_CACHE_MASK;
    }

    if (!gG3Banks || !s_snap_tex_init) return hit ? hit->id : 0;  // no VRAM snapshot yet: draw untextured
    const uint32_t hv = tex_hash(raw_tp, texpal);
    if (hit) {
        hit->slot_gen = cur_gen;
        hit->checked_frame = g_frame_num;
        if (hit->hash == hv) return hit->id;
    }

    if (!hit && g_tex_count >= TEX_CACHE_MAX) {
        tex_evict_old();
        if (g_tex_count >= TEX_CACHE_MAX) tex_cache_clear();
        slot = ((key_tp ^ (key_tp >> 13)) + texpal * 2654435761u) & TEX_CACHE_MASK;
        while (g_tex_cache[slot].id) slot = (slot + 1) & TEX_CACHE_MASK;
    }

    const int w = 8 << (raw_tp >> 20 & 7), h = 8 << (raw_tp >> 23 & 7);
    const int w2 = unfold_s ? (w << 1) : w;
    const int h2 = unfold_t ? (h << 1) : h;
    const uint32_t npix = (uint32_t)w * (uint32_t)h;
    const uint32_t npix2 = (uint32_t)w2 * (uint32_t)h2;
    const uint32_t base = (raw_tp & 0xffffu) << 3;
    const int zero = (int)((raw_tp >> 29) & 1u);
    GLuint id = 0;

    if (fmt == 1 || fmt == 6) {
        const size_t bytes = (size_t)npix * 4u;
        uint8_t *px = bytes <= sizeof(g_tex_scratch) ? g_tex_scratch : (uint8_t *)malloc(bytes);
        if (!px) return hit ? hit->id : 0;
        uint8_t *p = px;
        const uint32_t palbase = (texpal & 0x1fffu) << 4;
        if (fmt == 1) {
            for (uint32_t i = 0; i < npix; i++) {
                uint8_t v = img8(base + i);
                uint32_t a5 = ((uint32_t)(v >> 5) << 2) + ((uint32_t)(v >> 5) >> 1);
                uint16_t c = pal16(palbase + (uint32_t)(v & 31u) * 2u);
                p[0] = k5to8[c & 31u];
                p[1] = k5to8[(c >> 5) & 31u];
                p[2] = k5to8[(c >> 10) & 31u];
                p[3] = k5to8[a5];
                p += 4;
            }
        } else {
            for (uint32_t i = 0; i < npix; i++) {
                uint8_t v = img8(base + i);
                uint16_t c = pal16(palbase + (uint32_t)(v & 7u) * 2u);
                p[0] = k5to8[c & 31u];
                p[1] = k5to8[(c >> 5) & 31u];
                p[2] = k5to8[(c >> 10) & 31u];
                p[3] = k5to8[v >> 3];
                p += 4;
            }
        }
        uint8_t *up = px;
        int up_w = w, up_h = h;
        if (unfold_s || unfold_t) {
            const size_t bytes2 = (size_t)npix2 * 4u;
            uint8_t *dst = bytes2 <= sizeof(g_tex_unfold32) ? g_tex_unfold32 : (uint8_t *)malloc(bytes2);
            if (dst) {
                const uint32_t *src32 = (const uint32_t *)px;
                uint32_t *dst32 = (uint32_t *)dst;
                for (int y = 0; y < h; y++) {
                    const uint32_t *srow = src32 + y * w;
                    uint32_t *drow = dst32 + y * w2;
                    if (unfold_s) {
                        for (int x = 0; x < w; x++) {
                            uint32_t c = srow[x];
                            drow[x] = c;
                            drow[w2 - 1 - x] = c;
                        }
                    } else {
                        memcpy(drow, srow, (size_t)w * 4u);
                    }
                    if (unfold_t) {
                        memcpy(dst32 + (h2 - 1 - y) * w2, drow, (size_t)w2 * 4u);
                    }
                }
                up = dst;
                up_w = w2;
                up_h = h2;
            }
        }
        glGenTextures(1, &id);
        if (id < 4096u) s_tex_wrap[id] = 0xffu;
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, up_w, up_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, up);
        if (up != px && up != g_tex_unfold32) free(up);
        if (px != g_tex_scratch) free(px);
    } else {
        const size_t bytes = (size_t)npix * 2u;
        uint16_t *px16 = bytes <= sizeof(g_tex_scratch16) ? g_tex_scratch16 : (uint16_t *)malloc(bytes);
        if (!px16) return hit ? hit->id : 0;
        if (fmt == 2) {
            uint16_t pal[4];
            const uint32_t palbase = (texpal & 0x1fffu) << 3;
            for (int k = 0; k < 4; k++) {
                uint16_t col = pal16(palbase + (uint32_t)k * 2u);
                pal[k] = (zero && k == 0) ? 0 : bgr555_to_5551(col, 1u);
            }
            for (uint32_t i = 0; i < npix; i += 4) {
                uint8_t b = img8(base + (i >> 2));
                px16[i + 0] = pal[b & 3u];
                px16[i + 1] = pal[(b >> 2) & 3u];
                px16[i + 2] = pal[(b >> 4) & 3u];
                px16[i + 3] = pal[(b >> 6) & 3u];
            }
        } else if (fmt == 3) {
            uint16_t pal[16];
            const uint32_t palbase = (texpal & 0x1fffu) << 4;
            for (int k = 0; k < 16; k++) {
                uint16_t col = pal16(palbase + (uint32_t)k * 2u);
                pal[k] = (zero && k == 0) ? 0 : bgr555_to_5551(col, 1u);
            }
            for (uint32_t i = 0; i < npix; i += 2) {
                uint8_t b = img8(base + (i >> 1));
                px16[i + 0] = pal[b & 15u];
                px16[i + 1] = pal[b >> 4];
            }
        } else if (fmt == 4) {
            uint16_t pal[256];
            const uint32_t palbase = (texpal & 0x1fffu) << 4;
            for (int k = 0; k < 256; k++) {
                uint16_t col = pal16(palbase + (uint32_t)k * 2u);
                pal[k] = (zero && k == 0) ? 0 : bgr555_to_5551(col, 1u);
            }
            for (uint32_t i = 0; i < npix; i++) {
                px16[i] = pal[img8(base + i)];
            }
        } else if (fmt == 7) {
            for (uint32_t i = 0; i < npix; i++) {
                uint16_t v = img16(base + i * 2u);
                px16[i] = (v & 0x8000u) ? bgr555_to_5551(v, 1u) : 0;
            }
        } else {
            uint16_t *p = px16;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    uint32_t c = g3_texel(raw_tp, texpal, x, y);
                    *p++ = (c >> 16) ? bgr555_to_5551((uint16_t)c, 1u) : 0;
                }
            }
        }
        uint16_t *up16 = px16;
        int up_w = w, up_h = h;
        uint32_t up_npix = npix;
        if (unfold_s || unfold_t) {
            const size_t bytes2 = (size_t)npix2 * 2u;
            uint16_t *dst = bytes2 <= sizeof(g_tex_unfold16) ? g_tex_unfold16 : (uint16_t *)malloc(bytes2);
            if (dst) {
                for (int y = 0; y < h; y++) {
                    const uint16_t *srow = px16 + y * w;
                    uint16_t *drow = dst + y * w2;
                    if (unfold_s) {
                        for (int x = 0; x < w; x++) {
                            uint16_t c = srow[x];
                            drow[x] = c;
                            drow[w2 - 1 - x] = c;
                        }
                    } else {
                        memcpy(drow, srow, (size_t)w * 2u);
                    }
                    if (unfold_t) {
                        memcpy(dst + (h2 - 1 - y) * w2, drow, (size_t)w2 * 2u);
                    }
                }
                up16 = dst;
                up_w = w2;
                up_h = h2;
                up_npix = npix2;
            }
        }
        glGenTextures(1, &id);
        if (id < 4096u) s_tex_wrap[id] = 0xffu;
        glBindTexture(GL_TEXTURE_2D, id);
        if (s_tex_force_rgba8) {
            const size_t bytes8 = (size_t)up_npix * 4u;
            uint8_t *px8 = bytes8 <= sizeof(g_tex_scratch) ? g_tex_scratch : (uint8_t *)malloc(bytes8);
            if (px8) {
                uint8_t *p = px8;
                for (uint32_t i = 0; i < up_npix; i++) {
                    uint16_t v = up16[i];
                    p[0] = k5to8[(v >> 11) & 31u];
                    p[1] = k5to8[(v >> 6) & 31u];
                    p[2] = k5to8[(v >> 1) & 31u];
                    p[3] = (v & 1u) ? 255u : 0u;
                    p += 4;
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, up_w, up_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px8);
                if (px8 != g_tex_scratch) free(px8);
            } else {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, up_w, up_h, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, up16);
            }
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, up_w, up_h, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, up16);
        }
        if (up16 != px16 && up16 != g_tex_unfold16) free(up16);
        if (px16 != g_tex_scratch16) free(px16);
    }

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    // Restore the caller's currently bound texture so a pending batch flushes with its own texture
    if (bound_tex) glBindTexture(GL_TEXTURE_2D, bound_tex);
    __atomic_fetch_add(&g_vita_tex_uploads, 1, __ATOMIC_RELAXED);
#ifdef ACWW_VITA_PERF_LOG
    vita_perf_add_tex_upload();
#endif

    if (hit) {
        tex_defer_delete(hit->id);
        hit->id = id;
        hit->w = (uint16_t)w2;
        hit->h = (uint16_t)h2;
        hit->hash = hv;
        return id;
    }

    g_tex_cache[slot].texparam = key_tp;
    g_tex_cache[slot].texpal = texpal;
    g_tex_cache[slot].last_frame = g_frame_num;
    g_tex_cache[slot].checked_frame = g_frame_num;
    g_tex_cache[slot].slot_gen = cur_gen;
    g_tex_cache[slot].hash = hv;
    g_tex_cache[slot].w = (uint16_t)w2;
    g_tex_cache[slot].h = (uint16_t)h2;
    g_tex_cache[slot].id = id;
    g_tex_count++;
    return id;
}

// ---- Custom Cg 3D shader: exact DS Modulation & Decal, alpha test, and hardware clip-space depth ----
// Uses standard `float4 main(...) : COLOR` (no DEPTH output) so discard, GL_BLEND, and PowerVR Early-Z all work
// reliably on both real PS Vita hardware and Vita3K; true clip-space vk->pos[0..3] eliminates W-buffer Z-fighting.
typedef struct {
    GLuint prog;
    GLint u_mode;
    GLint u_wrap;
    GLint u_aref;
    GLint u_split;
    GLint u_fog_mode;
    GLint u_fog_col;
    GLint u_clear_col;
} Shader3D;

typedef struct {
    GLuint prog;
    GLint u_mode;
    GLint u_wrap;
    GLint u_aref;
    GLint u_split;
    GLint u_fog_mode;
    GLint u_fog_col;
    GLint u_clear_col;
    GLint u_fog_range;
    GLint u_fog_poly;
    GLint u_clip0, u_clip1, u_clip2, u_clip3;
    GLint u_base;
    GLint u_ldir0, u_ldir1, u_ldir2, u_ldir3;
    GLint u_lcol0, u_lcol1, u_lcol2, u_lcol3;
    GLint u_tex_sb;
    GLint u_glit;
    GLint u_wbuf;
    GLint u_zbias;
} Shader3DGpu;

static Shader3D g_sh_3d;
static Shader3D g_sh_3d_opaque;
static Shader3D g_sh_3d_mirror;
static Shader3D g_sh_3d_mod_op_nofog;
static Shader3D g_sh_3d_mod_op_fog;
static Shader3D g_sh_3d_mod_at_nofog;
static Shader3D g_sh_3d_mod_at_fog;
static Shader3DGpu g_sh_3d_gpu;
static Shader3DGpu g_sh_3d_gpu_opaque;
static Shader3DGpu g_sh_3d_gpu_mirror;
static Shader3DGpu g_sh_3d_gpu_mod_op_nofog;
static Shader3DGpu g_sh_3d_gpu_mod_op_fog;
static Shader3DGpu g_sh_3d_gpu_mod_at_nofog;
static Shader3DGpu g_sh_3d_gpu_mod_at_fog;

#define VGL_MESH_MAX_VERTS 262144
static G3GpuVertex g_mesh_vtx[VGL_MESH_MAX_VERTS];
static uint32_t g_mesh_count = 0;
static uint32_t g_mesh_uploaded = 0;
static GLuint g_mesh_vbo = 0;
static volatile int g_mesh_full = 0;      // a display list did not fit: reset the store at the next safe point
static uint32_t g_mesh_resets = 0;
static uint32_t g_mesh_last_reset_frame = 0;
void gpu3d_vita_dl_reset_gpu(void);
void gpu3d_vita_dl_reset_scene(void);

int gpu3d_vita_mesh_store(const G3GpuVertex *v, uint32_t count, uint32_t *first_out) {
    if (count == 0) { *first_out = 0; return 1; }
    if (g_mesh_count + count > VGL_MESH_MAX_VERTS) {
        if (!g_mesh_full) {
            g_mesh_full = 1;
            char msg[96];
            snprintf(msg, sizeof msg, "[g3d] mesh store full (%u verts): reset pending", (unsigned)g_mesh_count);
            host_boot_log(msg);
        }
        return 0;
    }
    uint32_t f = g_mesh_count;
    memcpy(&g_mesh_vtx[f], v, (size_t)count * sizeof(G3GpuVertex));
    g_mesh_count += count;
    *first_out = f;
    return 1;
}

// Called from the game thread while the render thread is idle (frontend_backend_frame waited for it): the mesh store
// is a bump allocator that is never freed, and display lists come and go (acre loads), so it eventually fills; every
// list then falls back to the CPU polygon path (capped at the DS's 2048 polygons / 6144 vertices) and the overflow
// shows up as missing ground (the clear colour). Reset it: all lists rebuild their GPU copies lazily; the GPU draws
// that refer to the old store are dropped for this one frame. At most once per 5 s so it can't thrash.
static void mesh_store_maintenance(G3RenderState *rs) {
    static uint32_t frames = 0;
    frames++;
    if (!g_mesh_full) return;
    if (g_mesh_resets && frames - g_mesh_last_reset_frame < 300) return;
    g_mesh_full = 0;
    g_mesh_count = 0;
    g_mesh_uploaded = 0;
    g_mesh_resets++;
    g_mesh_last_reset_frame = frames;
    gpu3d_vita_dl_reset_gpu();
    rs->ngpuDraws = 0;
    char msg[64];
    snprintf(msg, sizeof msg, "[g3d] mesh store reset #%u", (unsigned)g_mesh_resets);
    host_boot_log(msg);
}

static const char g_3d_gpu_vs[] =
    "void main(\n"
    "    float3 aPos, float3 aCn, float2 aUv,\n"
    "    uniform float4 uClip0, uniform float4 uClip1, uniform float4 uClip2, uniform float4 uClip3,\n"
    "    uniform float4 uBase,\n"
    "    uniform float4 uLDir0, uniform float4 uLDir1, uniform float4 uLDir2, uniform float4 uLDir3,\n"
    "    uniform float4 uLCol0, uniform float4 uLCol1, uniform float4 uLCol2, uniform float4 uLCol3,\n"
    "    uniform float4 uTexSB,\n"
    "    uniform float uGlit,\n"
    "    uniform float uWbuf,\n"
    "    uniform float uZBias,\n"
    "    uniform float4 uFogRange,\n"
    "    uniform float uFogPoly,\n"
    "    out float4 vPos : POSITION,\n"
    "    out float4 vCol : COLOR,\n"
    "    out float2 vUv  : TEXCOORD0,\n"
    "    out float  vFog : TEXCOORD1)\n"
    "{\n"
    "    float4 p = float4(aPos, 1.0);\n"
    "    float4 pos = float4(dot(uClip0, p), dot(uClip1, p), dot(uClip2, p), dot(uClip3, p));\n"
    "    if (uWbuf > 0.5) {\n"
    "        pos.z = 1.0078431 * pos.w - 1.0039216;\n"
    "    }\n"
    "    if (uZBias != 0.0) {\n"
    "        pos.z -= uZBias * pos.w;\n"
    "    }\n"
    "    vPos = pos;\n"
    "    if (uGlit > 0.5) {\n"
    "        float3 col = uBase.rgb;\n"
    "        col += uLCol0.rgb * max(0.0, dot(uLDir0.xyz, aCn));\n"
    "        col += uLCol1.rgb * max(0.0, dot(uLDir1.xyz, aCn));\n"
    "        col += uLCol2.rgb * max(0.0, dot(uLDir2.xyz, aCn));\n"
    "        col += uLCol3.rgb * max(0.0, dot(uLDir3.xyz, aCn));\n"
    "        vCol = float4(saturate(col), uBase.a);\n"
    "    } else {\n"
    "        vCol = float4(aCn, uBase.a);\n"
    "    }\n"
    "    vUv = aUv * uTexSB.xy + uTexSB.zw;\n"
    "    if (uFogPoly > 0.5) {\n"
    "        float z24 = (uWbuf > 0.5) ? (pos.w * 4096.0) : ((pos.z / max(pos.w, 1e-5)) * 0.5 + 0.5) * 16777215.0;\n"
    "        float t = saturate((z24 - uFogRange.x) * uFogRange.y);\n"
    "        vFog = lerp(uFogRange.z, uFogRange.w, t);\n"
    "    } else {\n"
    "        vFog = 0.0;\n"
    "    }\n"
    "}\n";

static const char g_3d_vs[] =
    "void main(\n"
    "    float4 aPos, float4 aCol, float2 aUv, float aFog,\n"
    "    out float4 vPos : POSITION,\n"
    "    out float4 vCol : COLOR,\n"
    "    out float2 vUv  : TEXCOORD0,\n"
    "    out float  vFog : TEXCOORD1)\n"
    "{\n"
    "    vPos = aPos;\n"
    "    vCol = aCol;\n"
    "    vUv  = aUv;\n"
    "    vFog = aFog;\n"
    "}\n";

static const char g_3d_fs[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    float  vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uMode,\n"
    "    uniform float uAref,\n"
    "    uniform float uSplit,\n"
    "    uniform float uFogMode,\n"
    "    uniform float4 uFogCol,\n"
    "    uniform float4 uClearCol) : COLOR\n"
    "{\n"
    "    float4 r = vCol;\n"
    "    if (uMode > 0.5) {\n"
    "        float4 t = tex2D(uTex, vUv);\n"
    "        if (uMode > 1.5) r = float4(lerp(vCol.rgb, t.rgb, t.a), vCol.a);\n"
    "        else r = vCol * t;\n"
    "    }\n"
    "    if (r.a <= uAref) discard;\n"
    "    if (uSplit > 1.5) {\n"
    "        if (r.a > 0.984) discard;\n"
    "    } else if (uSplit > 0.5) {\n"
    "        if (r.a <= 0.984) discard;\n"
    "    }\n"
    "    if (uFogMode > 2.5) {\n"
    "        r.a *= (1.0 - vFog * (1.0 - uFogCol.a));\n"
    "    } else if (uFogMode > 1.5) {\n"
    "        r.rgb = lerp(r.rgb, uClearCol.rgb, vFog * (1.0 - uFogCol.a));\n"
    "    } else if (uFogMode > 0.5) {\n"
    "        r.rgb = lerp(r.rgb, uFogCol.rgb, vFog);\n"
    "    }\n"
    "    return r;\n"
    "}\n";

static const char g_3d_fs_mirror[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    float  vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uMode,\n"
    "    uniform float4 uWrap,\n"
    "    uniform float uAref,\n"
    "    uniform float uSplit,\n"
    "    uniform float uFogMode,\n"
    "    uniform float4 uFogCol,\n"
    "    uniform float4 uClearCol) : COLOR\n"
    "{\n"
    "    float4 r = vCol;\n"
    "    if (uMode > 0.5) {\n"
    "        float2 uv = vUv;\n"
    "        if (uWrap.x > 0.5) uv.x = 1.0 - abs(frac(uv.x * 0.5) * 2.0 - 1.0) + 0.00075;\n"
    "        else if (uWrap.z > 0.5) uv.x = frac(uv.x);\n"
    "        else uv.x += 0.00075;\n"
    "        if (uWrap.y > 0.5) uv.y = 1.0 - abs(frac(uv.y * 0.5) * 2.0 - 1.0) + 0.00075;\n"
    "        else if (uWrap.w > 0.5) uv.y = frac(uv.y);\n"
    "        else uv.y += 0.00075;\n"
    "        float4 t = tex2D(uTex, uv);\n"
    "        if (uMode > 1.5) r = float4(lerp(vCol.rgb, t.rgb, t.a), vCol.a);\n"
    "        else r = vCol * t;\n"
    "    }\n"
    "    if (r.a <= uAref) discard;\n"
    "    if (uSplit > 1.5) {\n"
    "        if (r.a > 0.984) discard;\n"
    "    } else if (uSplit > 0.5) {\n"
    "        if (r.a <= 0.984) discard;\n"
    "    }\n"
    "    if (uFogMode > 2.5) {\n"
    "        r.a *= (1.0 - vFog * (1.0 - uFogCol.a));\n"
    "    } else if (uFogMode > 1.5) {\n"
    "        r.rgb = lerp(r.rgb, uClearCol.rgb, vFog * (1.0 - uFogCol.a));\n"
    "    } else if (uFogMode > 0.5) {\n"
    "        r.rgb = lerp(r.rgb, uFogCol.rgb, vFog);\n"
    "    }\n"
    "    return r;\n"
    "}\n";

static const char g_3d_fs_opaque[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    float  vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uMode,\n"
    "    uniform float uFogMode,\n"
    "    uniform float4 uFogCol,\n"
    "    uniform float4 uClearCol) : COLOR\n"
    "{\n"
    "    float4 r = vCol;\n"
    "    if (uMode > 0.5) {\n"
    "        float4 t = tex2D(uTex, vUv);\n"
    "        if (uMode > 1.5) r = float4(lerp(vCol.rgb, t.rgb, t.a), vCol.a);\n"
    "        else r = vCol * t;\n"
    "    }\n"
    "    if (uFogMode > 1.5) {\n"
    "        r.rgb = lerp(r.rgb, uClearCol.rgb, vFog * (1.0 - uFogCol.a));\n"
    "    } else if (uFogMode > 0.5) {\n"
    "        r.rgb = lerp(r.rgb, uFogCol.rgb, vFog);\n"
    "    }\n"
    "    return r;\n"
    "}\n";

static const char g_3d_fs_mod_op_nofog[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    uniform sampler2D uTex) : COLOR\n"
    "{\n"
    "    return vCol * tex2D(uTex, vUv);\n"
    "}\n";

static const char g_3d_fs_mod_op_fog[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    float  vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uFogMode,\n"
    "    uniform float4 uFogCol,\n"
    "    uniform float4 uClearCol) : COLOR\n"
    "{\n"
    "    float4 r = vCol * tex2D(uTex, vUv);\n"
    "    if (uFogMode > 1.5) r.rgb = lerp(r.rgb, uClearCol.rgb, vFog * (1.0 - uFogCol.a));\n"
    "    else r.rgb = lerp(r.rgb, uFogCol.rgb, vFog);\n"
    "    return r;\n"
    "}\n";

static const char g_3d_fs_mod_at_nofog[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uAref) : COLOR\n"
    "{\n"
    "    float4 r = vCol * tex2D(uTex, vUv);\n"
    "    if (r.a <= uAref) discard;\n"
    "    return r;\n"
    "}\n";

static const char g_3d_fs_mod_at_fog[] =
    "float4 main(\n"
    "    float4 vCol : COLOR,\n"
    "    float2 vUv  : TEXCOORD0,\n"
    "    float  vFog : TEXCOORD1,\n"
    "    uniform sampler2D uTex,\n"
    "    uniform float uAref,\n"
    "    uniform float uFogMode,\n"
    "    uniform float4 uFogCol,\n"
    "    uniform float4 uClearCol) : COLOR\n"
    "{\n"
    "    float4 r = vCol * tex2D(uTex, vUv);\n"
    "    if (r.a <= uAref) discard;\n"
    "    if (uFogMode > 2.5) r.a *= (1.0 - vFog * (1.0 - uFogCol.a));\n"
    "    else if (uFogMode > 1.5) r.rgb = lerp(r.rgb, uClearCol.rgb, vFog * (1.0 - uFogCol.a));\n"
    "    else r.rgb = lerp(r.rgb, uFogCol.rgb, vFog);\n"
    "    return r;\n"
    "}\n";

static int compile_3d_shader(Shader3D *out, const char *fs_src, const char *tag) {
    GLint ok = 0;
    GLuint vs = glCreateShader(GL_CG_VERTEX_SHADER_EXT);
    const char *vsrc = g_3d_vs;
    glShaderSource(vs, 1, &vsrc, NULL);
    glCompileShader(vs);
    glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log(tag); host_boot_log("VS compile failed"); glDeleteShader(vs); return 0; }

    GLuint fs = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
    glShaderSource(fs, 1, &fs_src, NULL);
    glCompileShader(fs);
    glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log(tag); host_boot_log("FS compile failed"); glDeleteShader(vs); glDeleteShader(fs); return 0; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aCol");
    glBindAttribLocation(prog, 2, "aUv");
    glBindAttribLocation(prog, 3, "aFog");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) { host_boot_log(tag); host_boot_log("link failed"); glDeleteProgram(prog); return 0; }

    out->prog = prog;
    out->u_mode = glGetUniformLocation(prog, "uMode");
    out->u_wrap = glGetUniformLocation(prog, "uWrap");
    out->u_aref = glGetUniformLocation(prog, "uAref");
    out->u_split = glGetUniformLocation(prog, "uSplit");
    out->u_fog_mode = glGetUniformLocation(prog, "uFogMode");
    out->u_fog_col = glGetUniformLocation(prog, "uFogCol");
    out->u_clear_col = glGetUniformLocation(prog, "uClearCol");
    glUseProgram(prog);
    GLint u_tex = glGetUniformLocation(prog, "uTex");
    if (u_tex >= 0) glUniform1i(u_tex, 0);
    glUseProgram(0);
    host_boot_log(tag);
    return 1;
}

static int compile_3d_gpu_shader(Shader3DGpu *out, const char *fs_src, const char *tag) {
    GLint ok = 0;
    GLuint vs = glCreateShader(GL_CG_VERTEX_SHADER_EXT);
    const char *vsrc = g_3d_gpu_vs;
    glShaderSource(vs, 1, &vsrc, NULL);
    glCompileShader(vs);
    glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log(tag); host_boot_log("VS compile failed"); glDeleteShader(vs); return 0; }

    GLuint fs = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
    glShaderSource(fs, 1, &fs_src, NULL);
    glCompileShader(fs);
    glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log(tag); host_boot_log("FS compile failed"); glDeleteShader(vs); glDeleteShader(fs); return 0; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aCn");
    glBindAttribLocation(prog, 2, "aUv");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) { host_boot_log(tag); host_boot_log("link failed"); glDeleteProgram(prog); return 0; }

    out->prog = prog;
    out->u_mode = glGetUniformLocation(prog, "uMode");
    out->u_wrap = glGetUniformLocation(prog, "uWrap");
    out->u_aref = glGetUniformLocation(prog, "uAref");
    out->u_split = glGetUniformLocation(prog, "uSplit");
    out->u_fog_mode = glGetUniformLocation(prog, "uFogMode");
    out->u_fog_col = glGetUniformLocation(prog, "uFogCol");
    out->u_clear_col = glGetUniformLocation(prog, "uClearCol");
    out->u_fog_range = glGetUniformLocation(prog, "uFogRange");
    out->u_fog_poly = glGetUniformLocation(prog, "uFogPoly");
    out->u_clip0 = glGetUniformLocation(prog, "uClip0");
    out->u_clip1 = glGetUniformLocation(prog, "uClip1");
    out->u_clip2 = glGetUniformLocation(prog, "uClip2");
    out->u_clip3 = glGetUniformLocation(prog, "uClip3");
    out->u_base = glGetUniformLocation(prog, "uBase");
    out->u_ldir0 = glGetUniformLocation(prog, "uLDir0");
    out->u_ldir1 = glGetUniformLocation(prog, "uLDir1");
    out->u_ldir2 = glGetUniformLocation(prog, "uLDir2");
    out->u_ldir3 = glGetUniformLocation(prog, "uLDir3");
    out->u_lcol0 = glGetUniformLocation(prog, "uLCol0");
    out->u_lcol1 = glGetUniformLocation(prog, "uLCol1");
    out->u_lcol2 = glGetUniformLocation(prog, "uLCol2");
    out->u_lcol3 = glGetUniformLocation(prog, "uLCol3");
    out->u_tex_sb = glGetUniformLocation(prog, "uTexSB");
    out->u_glit = glGetUniformLocation(prog, "uGlit");
    out->u_wbuf = glGetUniformLocation(prog, "uWbuf");
    out->u_zbias = glGetUniformLocation(prog, "uZBias");
    glUseProgram(prog);
    GLint u_tex = glGetUniformLocation(prog, "uTex");
    if (u_tex >= 0) glUniform1i(u_tex, 0);
    glUseProgram(0);
    host_boot_log(tag);
    return 1;
}

int gpu3d_vitagl_init(void) {
    if (g_vgl_ready) return 1;
    // vitaGL takes ALL free main RAM except `ram_threshold`; the game's host heaps/ROM need ~128 MB, so leave that
    // much free (the 16 MB used before starved the game: it hung in Gfx_Init). cdram/phycont/cdlg: leave defaults.
    // legacy pool = memory for client-side arrays/immediate mode (reset every swap): 0 = tiny default that the
    // overlay quad fits but hundreds of polygons overflow (crash at the first frame with polygons)
    extern int vita_config_get_boot_msaa(void);
    const int msaa_cfg = vita_config_get_boot_msaa();
    SceGxmMultisampleMode gxm_msaa = SCE_GXM_MULTISAMPLE_NONE;
    const char *msaa_log = "vgl_init: msaa=off";
    if (msaa_cfg == 1) {
        gxm_msaa = SCE_GXM_MULTISAMPLE_2X;
        msaa_log = "vgl_init: msaa=2x";
    } else if (msaa_cfg == 2) {
        gxm_msaa = SCE_GXM_MULTISAMPLE_4X;
        msaa_log = "vgl_init: msaa=4x";
    }
    vglInitWithCustomThreshold(8 * 1024 * 1024, VGL_W, VGL_H, 128 * 1024 * 1024, 0, 0, 0, gxm_msaa);
    host_boot_log(msaa_log);
    glViewport(0, 0, VGL_W, VGL_H);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    memset(s_tex_wrap, 0xff, sizeof(s_tex_wrap));
    g_vgl_ready = 1;

    compile_3d_shader(&g_sh_3d, g_3d_fs, "vgl_3d: ok");
    compile_3d_shader(&g_sh_3d_opaque, g_3d_fs_opaque, "vgl_3d_op: ok");
    compile_3d_shader(&g_sh_3d_mirror, g_3d_fs_mirror, "vgl_3d_mir: ok");
    compile_3d_shader(&g_sh_3d_mod_op_nofog, g_3d_fs_mod_op_nofog, "vgl_3d_mon: ok");
    compile_3d_shader(&g_sh_3d_mod_op_fog, g_3d_fs_mod_op_fog, "vgl_3d_mof: ok");
    compile_3d_shader(&g_sh_3d_mod_at_nofog, g_3d_fs_mod_at_nofog, "vgl_3d_man: ok");
    compile_3d_shader(&g_sh_3d_mod_at_fog, g_3d_fs_mod_at_fog, "vgl_3d_maf: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu, g_3d_fs, "vgl_3d_gpu: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_opaque, g_3d_fs_opaque, "vgl_3d_gpu_op: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_mirror, g_3d_fs_mirror, "vgl_3d_gpu_mir: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_mod_op_nofog, g_3d_fs_mod_op_nofog, "vgl_3d_gpu_mon: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_mod_op_fog, g_3d_fs_mod_op_fog, "vgl_3d_gpu_mof: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_mod_at_nofog, g_3d_fs_mod_at_nofog, "vgl_3d_gpu_man: ok");
    compile_3d_gpu_shader(&g_sh_3d_gpu_mod_at_fog, g_3d_fs_mod_at_fog, "vgl_3d_gpu_maf: ok");
    for (int i = 0; i < 3; i++) {
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        vglSwapBuffers(GL_FALSE);
    }
    return 1;
}

#define VGL_CACHE_MAX_VERTS   16384
#define VGL_CACHE_MAX_BATCHES 2048
#define VGL_VBO_RING          4

typedef struct {
    float pos[4];    // offset 0
    float uv[2];     // offset 16
    uint8_t col[4];  // offset 24
    float fog;       // offset 28
} VglVtx3D;          // 32 bytes

static int32_t fog_density(const G3RenderState *r, int32_t z) {
    int shift = (int)((r->dispcnt >> 8) & 15u);
    int32_t step = shift <= 10 ? (0x400 >> shift) : 0;
    int32_t b0 = (int32_t)r->fogOffset + step, d;
    z >>= 9;
    if (z < b0 || !step) d = z < b0 ? r->fogTable[0] : r->fogTable[31];
    else {
        int32_t n = (z - b0) >> (10 - shift);
        if (n >= 31) d = r->fogTable[31];
        else {
            int32_t frac = (z - b0) - n * step;
            int32_t v = (r->fogTable[n + 1] - r->fogTable[n]) * frac;
            d = r->fogTable[n] + (v >= 0 ? (v >> (10 - shift)) : -(-v >> (10 - shift)));
        }
    }
    return d >= 127 ? 128 : d;
}

static void compute_fog_range(const G3RenderState *r, float out[4]) {
    int shift = (int)((r->dispcnt >> 8) & 15u);
    int32_t step = shift <= 10 ? (0x400 >> shift) : 0;
    int32_t b0 = (int32_t)r->fogOffset + step;
    out[0] = (float)b0 * 512.0f;
    out[1] = step > 0 ? (1.0f / ((float)(31 * step) * 512.0f)) : 1.0f;
    out[2] = (float)(r->fogTable[0] >= 127 ? 128 : r->fogTable[0]) * (1.0f / 128.0f);
    out[3] = (float)(r->fogTable[31] >= 127 ? 128 : r->fogTable[31]) * (1.0f / 128.0f);
}

typedef struct {
    uint32_t first;
    uint32_t count;
    GLuint tex;
    uint8_t mode;
    uint8_t wrap;
    uint8_t depth_mask;
    uint8_t depth_equal;
    uint8_t trans;
    uint8_t tex_alpha;
    uint8_t poly_id;
    uint8_t cull;
    uint8_t opaque_tex;
    uint8_t sw_mirror;
} VglBatch;

static VglVtx3D g_vtx_buf[VGL_CACHE_MAX_VERTS];
static VglBatch g_batches[VGL_CACHE_MAX_BATCHES];
static GLuint g_vbo[VGL_VBO_RING];
static uint32_t g_vbo_cap[VGL_VBO_RING];
static int g_vbo_idx = 0;
static uint32_t s_cache_serial = 0;
static uint32_t s_cache_tex_gen = 0;
static uint32_t s_cache_dispcnt = 0;
static int s_cache_npoly = 0;
static int s_cache_nbatches = 0;
static int s_cache_opaque_batches = 0;
static int s_cache_nverts = 0;
static GLuint s_cache_vbo = 0;
uint32_t g_vita_3d_rebuilds = 0;
uint32_t g_vita_3d_replays = 0;

void gpu3d_vitagl_shutdown(void) {
    // this vitaGL version has no vglEnd(): nothing to tear down, the process exit releases it
    g_vgl_ready = 0;
    s_cache_valid = 0;
    memset(g_vbo, 0, sizeof g_vbo);
    memset(g_vbo_cap, 0, sizeof g_vbo_cap);
    s_cache_vbo = 0;
    g_mesh_vbo = 0;
    g_mesh_uploaded = 0;
}

// ---- acww-3ds-style 20 -> 60 FPS clip-matrix pairing & vertex replay (gpu3d_lists.h) ----
#define VITA_3D_INTERP 1
#if VITA_3D_INTERP
static G3Seg s_prev_segs[MAX_SEGS];
static int s_prev_nseg = 0;
static float s_prev_inv_view[12];
static u8 s_prev_has_inv_view = 0;
static uint32_t s_shown_serial = 0;
static int s_period = 0;
static int s_sub_frame = 0;
static int s_cache_interp = 0;
static int s_cache_has_paired_cpu = 0;
static int s_any_paired = 0;

static uint16_t s_pair_head[1024], s_pair_next[MAX_SEGS], s_pair_claim[MAX_SEGS];
static int16_t s_pair_found[MAX_SEGS];
static float s_pair_best[MAX_SEGS];

static inline void xform_obj(s32 out[4], const s32 m[16], const s32 obj[3]) {
    s64 x = obj[0], y = obj[1], z = obj[2];
    for (int c = 0; c < 4; c++)
        out[c] = (s32)((x * m[c] + y * m[4 + c] + z * m[8 + c] + 0x1000 * (s64)m[12 + c]) >> 12);
}

static int seg_screen_of(const s32 m[16], const s32 obj[3], float xyw[3]) {
    s64 x = obj[0], y = obj[1], z = obj[2], p[4];
    for (int c = 0; c < 4; c++)
        p[c] = x * m[c] + y * m[4 + c] + z * m[8 + c] + 0x1000 * (s64)m[12 + c];
    if (p[3] <= 0) return 0;
    float iw = 1.0f / (float)p[3];
    xyw[0] = (float)p[0] * iw;
    xyw[1] = (float)p[1] * iw;
    xyw[2] = (float)p[3];
    return 1;
}

static void pair_segs(G3Seg *cur, int ncur, const G3Seg *prev, int nprev) {
    static const s32 kZero[3] = {0, 0, 0};
    int paired = 0;
    memset(s_pair_head, 0xff, sizeof(s_pair_head));
    if (nprev > 0) memset(s_pair_claim, 0, (size_t)nprev * sizeof(s_pair_claim[0]));
    for (int i = 0; i < nprev; i++) {
        uint32_t h = prev[i].sig & 1023u;
        s_pair_next[i] = s_pair_head[h];
        s_pair_head[h] = (uint16_t)i;
    }
    for (int i = 0; i < ncur; i++) {
        G3Seg *sg = &cur[i];
        memcpy(sg->m0, sg->m, sizeof(sg->m0));
        sg->paired = 0;
        s_pair_found[i] = -1;
        if (!sg->n) continue;
        int found = -1, tries = 0;
        float best = INFINITY;
        if (sg->has_world) {
            for (uint16_t j = s_pair_head[sg->sig & 1023u]; j != 0xffffu && tries < 64; j = s_pair_next[j]) {
                const G3Seg *q = &prev[j];
                if (q->sig != sg->sig || q->n != sg->n || !q->has_world) continue;
                tries++;
                float dx = sg->world[0] - q->world[0];
                float dy = sg->world[1] - q->world[1];
                float dz = sg->world[2] - q->world[2];
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < 36.0f && d2 < best) {
                    best = d2;
                    found = (int)j;
                }
            }
        } else {
            float a[3], b[3];
            const s32 *anc = sg->anchor;
            int have_scr = seg_screen_of(sg->m, anc, a);
            if (!have_scr) {
                anc = kZero;
                have_scr = seg_screen_of(sg->m, anc, a);
            }
            if (have_scr) {
                float r = fmaxf(1.0f, fmaxf(fabsf(a[0]), fabsf(a[1])));
                float radius = 0.25f * 0.25f * r * r;
                for (uint16_t j = s_pair_head[sg->sig & 1023u]; j != 0xffffu && tries < 64; j = s_pair_next[j]) {
                    const G3Seg *q = &prev[j];
                    if (q->sig != sg->sig || q->n != sg->n) continue;
                    tries++;
                    if (!seg_screen_of(q->m, anc, b)) continue;
                    float dx = a[0] - b[0], dy = a[1] - b[1];
                    float d = dx * dx + dy * dy;
                    float e = (a[2] - b[2]) / a[2];
                    if (d < radius) {
                        float sc = d + e * e;
                        if (sc < best) {
                            best = sc;
                            found = (int)j;
                        }
                    }
                }
            } else {
                int match_j = -1, match_cnt = 0;
                for (uint16_t j = s_pair_head[sg->sig & 1023u]; j != 0xffffu && tries < 64; j = s_pair_next[j]) {
                    const G3Seg *q = &prev[j];
                    if (q->sig != sg->sig || q->n != sg->n) continue;
                    tries++;
                    match_j = (int)j;
                    if (++match_cnt > 1) break;
                }
                if (match_cnt == 1) {
                    found = match_j;
                    best = 0.0f;
                }
            }
        }
        s_pair_found[i] = (int16_t)found;
        s_pair_best[i] = best;
        if (found >= 0 && (!s_pair_claim[found] || best < s_pair_best[s_pair_claim[found] - 1]))
            s_pair_claim[found] = (uint16_t)(i + 1);
    }
    for (int i = 0; i < ncur; i++) {
        int j = s_pair_found[i];
        if (j >= 0 && s_pair_best[i] == s_pair_best[s_pair_claim[j] - 1]) {
            memcpy(cur[i].m0, prev[j].m, sizeof(cur[i].m0));
            cur[i].paired = (memcmp(cur[i].m0, cur[i].m, sizeof(cur[i].m0)) != 0) ? 1 : 0;
            paired++;
        }
    }
    // Camera cut detection: fewer than half paired -> snap all
    if (paired * 2 < ncur) {
        for (int i = 0; i < ncur; i++) {
            memcpy(cur[i].m0, cur[i].m, sizeof(cur[i].m0));
            cur[i].paired = 0;
        }
    }
}
#endif

// DO NOT REMOVE / DO NOT REFACTOR:
// Resets the display-list cache, GPU mesh store, and 60 FPS interpolation segment history on
// every scene/room transition (runs on the game thread in gpu3d_vitagl_snapshot() while the
// render thread is idle after vita_render_wait()). Without this, reused scene-heap addresses
// hit DL_CHANGING on 2nd house entry and permanently cause indoor floor wobble & outdoor seams
// until a full game restart. Clears both rs->ngpuDraws and gG3Render.ngpuDraws so sub-frames
// before the next 20 Hz swap never reference cleared g_mesh_vtx offsets.
static void scene_transition_reset(G3RenderState *rs) {
    static int s_last_scene_id = -1;
    VitaGameState gs;
    vita_port_get_game_state(&gs);
    const int sid = (int)gs.scene_id;
    if (s_last_scene_id < 0) {
        s_last_scene_id = sid;
        return;
    }
    if (sid == s_last_scene_id) return;
    s_last_scene_id = sid;
    g_mesh_full = 0;
    g_mesh_count = 0;
    g_mesh_uploaded = 0;
    gpu3d_vita_dl_reset_scene();
    rs->ngpuDraws = 0;
    gG3Render.ngpuDraws = 0;
    s_cache_valid = 0;
#if VITA_3D_INTERP
    s_prev_nseg = 0;
    s_prev_has_inv_view = 0;
    s_any_paired = 0;
    s_cache_interp = 0;
    s_cache_has_paired_cpu = 0;
#endif
}

static inline void tex_set_wrap_uniform(GLint u_wrap, uint8_t wrap) {
    if (u_wrap < 0) return;
    const float wv[4] = {
        ((wrap & 5u) == 5u) ? 1.0f : 0.0f,
        ((wrap & 10u) == 10u) ? 1.0f : 0.0f,
        ((wrap & 5u) == 1u) ? 1.0f : 0.0f,
        ((wrap & 10u) == 2u) ? 1.0f : 0.0f
    };
    glUniform4fv(u_wrap, 1, wv);
}

static void draw_cpu_batches(int b0, int b1, int split_phase, int use_opaque_fs, int blend_enable, float alpha_ref, float fog_mode, const float fog_col[4], const float clear_col[4]) {
    if (b0 >= b1 || s_cache_nverts <= 0 || !s_cache_vbo) return;
    if (split_phase == 1) {
        int any = 0;
        for (int b = b0; b < b1; b++) {
            if (g_batches[b].tex_alpha != 0) { any = 1; break; }
        }
        if (!any) return;
    } else if (split_phase == 2) {
        int any = 0;
        for (int b = b0; b < b1; b++) {
            if (g_batches[b].tex_alpha != 2) { any = 1; break; }
        }
        if (!any) return;
    }
    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const Shader3D *cur_sh = NULL;
    float cur_fog_mode = fog_mode;

    glBindBuffer(GL_ARRAY_BUFFER, s_cache_vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(VglVtx3D), (const void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)sizeof(VglVtx3D), (const void *)24);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(VglVtx3D), (const void *)16);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(VglVtx3D), (const void *)28);

    int cur_mode = -1;
    GLboolean cur_depth_mask = GL_TRUE;
    GLenum cur_depth_func = GL_LESS;
    GLuint cur_tex = 0;
    int cur_wrap = -1;
    int cur_trans = 0;
    int cur_poly_id = -1;
    int cur_split = 0;
    uint8_t cur_cull = 0xc0u;
    glDisable(GL_POLYGON_OFFSET_FILL);

    glDepthMask(cur_depth_mask);
    glDepthFunc(cur_depth_func);
    glDisable(GL_BLEND);

    for (int b = b0; b < b1; b++) {
        const VglBatch *bat = &g_batches[b];
        if (split_phase == 1 && bat->tex_alpha == 0) continue;
        if (split_phase == 2 && bat->tex_alpha == 2) continue;
        const int want_mirror = (bat->mode != 0 && bat->sw_mirror && g_sh_3d_mirror.prog);
        const int want_opaque = (!want_mirror && split_phase == 0 && !bat->trans &&
            (use_opaque_fs || (bat->opaque_tex && alpha_ref < 0.99f)) && g_sh_3d_opaque.prog);
        const int want_split_now = (split_phase == 1 && bat->tex_alpha == 1) ? 1 :
                                   ((split_phase == 2 && bat->tex_alpha == 1) ? 2 : 0);
        const Shader3D *want_sh;
        if (want_mirror) {
            want_sh = &g_sh_3d_mirror;
        } else if (bat->mode == 1 && want_split_now == 0) {
            if (want_opaque) {
                if (fog_mode < 0.5f && g_sh_3d_mod_op_nofog.prog) want_sh = &g_sh_3d_mod_op_nofog;
                else if (g_sh_3d_mod_op_fog.prog) want_sh = &g_sh_3d_mod_op_fog;
                else want_sh = &g_sh_3d_opaque;
            } else {
                if (fog_mode < 0.5f && g_sh_3d_mod_at_nofog.prog) want_sh = &g_sh_3d_mod_at_nofog;
                else if (g_sh_3d_mod_at_fog.prog) want_sh = &g_sh_3d_mod_at_fog;
                else want_sh = &g_sh_3d;
            }
        } else {
            want_sh = want_opaque ? &g_sh_3d_opaque : &g_sh_3d;
        }
        if (want_sh != cur_sh) {
            cur_sh = want_sh;
            glUseProgram(cur_sh->prog);
            if (cur_sh->u_aref >= 0) glUniform1f(cur_sh->u_aref, alpha_ref);
            if (cur_sh->u_split >= 0) glUniform1f(cur_sh->u_split, 0.0f);
            if (cur_sh->u_fog_mode >= 0) glUniform1f(cur_sh->u_fog_mode, fog_mode);
            if (cur_sh->u_fog_col >= 0) glUniform4fv(cur_sh->u_fog_col, 1, fog_col);
            if (cur_sh->u_clear_col >= 0) glUniform4fv(cur_sh->u_clear_col, 1, clear_col);
            cur_mode = -1;
            cur_wrap = -1;
            cur_split = 0;
            cur_fog_mode = fog_mode;
        }
        if ((int)bat->mode != cur_mode) {
            cur_mode = (int)bat->mode;
            if (cur_sh->u_mode >= 0) glUniform1f(cur_sh->u_mode, (float)cur_mode);
        }
        if (cur_mode != 0) {
            if (bat->tex != cur_tex) {
                glBindTexture(GL_TEXTURE_2D, bat->tex);
                cur_tex = bat->tex;
            }
            const uint8_t hw_wrap = want_mirror ? 0u : (bat->wrap & 3u);
            tex_apply_wrap_cached(bat->tex, hw_wrap);
            if (want_mirror && (int)bat->wrap != cur_wrap) {
                tex_set_wrap_uniform(cur_sh->u_wrap, bat->wrap);
                cur_wrap = (int)bat->wrap;
            }
        }
        const GLenum df = bat->depth_equal ? GL_LEQUAL : GL_LESS;
        if (df != cur_depth_func) {
            cur_depth_func = df;
            glDepthFunc(cur_depth_func);
        }
        if (bat->cull != cur_cull) {
            cur_cull = bat->cull;
            if (cur_cull == 0xc0u || cur_cull == 0u) {
                glDisable(GL_CULL_FACE);
            } else {
                glEnable(GL_CULL_FACE);
                glCullFace((cur_cull == 0x80u) ? GL_BACK : GL_FRONT);
            }
        }
        if (split_phase == 1) {
            const int want_split = (bat->tex_alpha == 1) ? 1 : 0;
            if (cur_split != want_split) {
                cur_split = want_split;
                if (cur_sh->u_split >= 0) glUniform1f(cur_sh->u_split, (float)cur_split);
            }
            glDrawArrays(GL_TRIANGLES, (GLint)bat->first, (GLsizei)bat->count);
            continue;
        }
        const int want_split = (split_phase == 2 && bat->tex_alpha == 1) ? 2 : 0;
        if (cur_split != want_split) {
            cur_split = want_split;
            if (cur_sh->u_split >= 0) glUniform1f(cur_sh->u_split, (float)cur_split);
        }
        const GLboolean dm = bat->depth_mask ? GL_TRUE : GL_FALSE;
        if (dm != cur_depth_mask) {
            cur_depth_mask = dm;
            glDepthMask(cur_depth_mask);
        }
        const float want_fog_mode = (bat->trans && fog_mode > 1.5f) ? 3.0f : fog_mode;
        if (want_fog_mode != cur_fog_mode) {
            cur_fog_mode = want_fog_mode;
            if (cur_sh->u_fog_mode >= 0) glUniform1f(cur_sh->u_fog_mode, cur_fog_mode);
        }
        if ((int)bat->trans != cur_trans || (bat->trans && (int)bat->poly_id != cur_poly_id)) {
            if ((int)bat->trans != cur_trans) {
                if (bat->trans) {
                    glEnable(GL_STENCIL_TEST);
                    if (blend_enable) glEnable(GL_BLEND);
                    else glDisable(GL_BLEND);
                } else {
                    glDisable(GL_STENCIL_TEST);
                    glDisable(GL_BLEND);
                }
            }
            if (bat->trans) {
                // DS translucent polygon-ID rule: never blend over a pixel with the same translucent polygon ID
                glStencilFunc(GL_NOTEQUAL, 0x40 | bat->poly_id, 0x7f);
                glStencilMask(0x7f);
            }
            cur_trans = (int)bat->trans;
            cur_poly_id = (int)bat->poly_id;
        }
        glDrawArrays(GL_TRIANGLES, (GLint)bat->first, (GLsizei)bat->count);
    }
    glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void draw_gpu_pass(const G3RenderState *rs, int want_trans, int split_phase, int use_opaque_fs, int tex_enable, int blend_enable, float alpha_ref, float fog_mode, const float fog_col[4], const float clear_col[4], const float fog_range[4], int interp_t) {
    const G3GpuDraw *draws = rs->gpuDraws;
    const int ndraws = rs->ngpuDraws;
    if (!draws || ndraws <= 0 || !g_mesh_vbo || !g_sh_3d_gpu.prog) return;
    int any = 0;
    for (int i = 0; i < ndraws; i++) {
        const G3GpuDraw *d = &draws[i];
        if ((int)d->translucent != want_trans || d->count == 0 || !(d->attr & 0xc0u)) continue;
        if (split_phase != 0) {
            const uint32_t pa = (d->attr >> 16) & 31u;
            const int pmode = (int)((d->attr >> 4) & 3u);
            const int fmt = tex_enable ? (int)((d->texparam >> 26) & 7u) : 0;
            const int ta = (want_trans && (pa == 0u || pa == 31u))
                ? (pmode == 1 ? 2 : ((fmt == 1 || fmt == 6) ? 1 : 0))
                : 0;
            if (split_phase == 1 && ta == 0) continue;
            if (split_phase == 2 && ta == 2) continue;
        }
        any = 1;
        break;
    }
    if (!any) return;

    const int fog_enable = (fog_mode > 0.5f);
    glEnable(GL_DEPTH_TEST);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (want_trans && split_phase != 1) {
        glEnable(GL_STENCIL_TEST);
        if (blend_enable) glEnable(GL_BLEND);
        else glDisable(GL_BLEND);
    } else {
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);
    }

    const Shader3DGpu *cur_sh = NULL;
    const float pass_fog_mode = (fog_mode > 1.5f && want_trans && split_phase != 1) ? 3.0f : fog_mode;

    glBindBuffer(GL_ARRAY_BUFFER, g_mesh_vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(G3GpuVertex), (const void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(G3GpuVertex), (const void *)12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(G3GpuVertex), (const void *)24);

    int cur_mode = -1;
    GLboolean cur_depth_mask = GL_TRUE;
    GLenum cur_depth_func = GL_LESS;
    GLuint cur_tex = 0;
    int cur_wrap = -1;
    int cur_poly_id = -1;
    int cur_split = 0;
    uint32_t cur_cull = 0xc0u;
    uint32_t last_tp = 0xffffffffu, last_pal = 0xffffffffu;
    GLuint last_tex = 0;
    int cur_glit = -1;
    int cur_wbuf = -1;
    int cur_fog_poly = -1;
    int have_base = 0;
    int have_tex_sb = 0;
    int have_zbias = 0;
    int have_lights = 0;
    float cur_base[4] = {0};
    float cur_tex_sb[4] = {0};
    float cur_zbias = 0.0f;
    float cur_ldir[4][4] = {{0}};
    float cur_lcol[4][4] = {{0}};
    int cur_interp_seg = -1;
    int have_static_clip = 0;
    float cur_clip_mat[16] = {0};
#if VITA_3D_INTERP
    const float ft = (float)interp_t * (1.0f / 65536.0f);
    const float wide_clip_sx = 128.0f / (128.0f + (float)GPU3D_WIDE_X);
    const float wide_clip_sy = 96.0f / (96.0f + (float)GPU3D_WIDE_Y);
#endif

    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(cur_depth_mask);
    glDepthFunc(cur_depth_func);

    for (int i = 0; i < ndraws; i++) {
        const G3GpuDraw *d = &draws[i];
        if ((int)d->translucent != want_trans || d->count == 0) continue;
        const uint32_t attr = d->attr;
        const uint32_t cull = attr & 0xc0u;
        if (!cull) continue;

        const int pmode = (int)((attr >> 4) & 3u);
        const int fmt = tex_enable ? (int)((d->texparam >> 26) & 7u) : 0;
        const uint8_t wrap = (uint8_t)((d->texparam >> 16) & 0xfu);
        const uint32_t pa = (attr >> 16) & 31u;
        const int tex_alpha = (want_trans && (pa == 0u || pa == 31u))
            ? (pmode == 1 ? 2 : ((fmt == 1 || fmt == 6) ? 1 : 0))
            : 0;
        if (split_phase == 1 && tex_alpha == 0) continue;
        if (split_phase == 2 && tex_alpha == 2) continue;
        const int ms = ((wrap & 5u) == 5u);
        const int mt = ((wrap & 10u) == 10u);
        const int unfolded = (fmt && (ms || mt) && wrap_can_unfold_mirror(d->texparam));
        GLuint tex = 0;
        if (fmt) {
            const uint32_t tp_key = tex_cache_key_tp(d->texparam);
            const uint32_t pal_key = (fmt == 7) ? 0u : (d->texpal & 0x1fffu);
            if (tp_key == last_tp && pal_key == last_pal) {
                tex = last_tex;
            } else {
                tex = tex_get(d->texparam, d->texpal, cur_tex);
                last_tp = tp_key;
                last_pal = pal_key;
                last_tex = tex;
            }
        }
        const int mode = !tex ? 0 : (pmode == 1 ? 2 : 1);
        const int want_mirror = (mode != 0 && (ms || mt) && !unfolded && g_sh_3d_gpu_mirror.prog);
        const int opaque_tex = (!want_trans && (mode == 0 || (fmt >= 2 && fmt <= 4 && !((d->texparam >> 29) & 1u))));
        const int want_opaque = (!want_mirror && !want_trans && split_phase == 0 &&
            (use_opaque_fs || (opaque_tex && alpha_ref < 0.99f)) && g_sh_3d_gpu_opaque.prog);
        const int want_split_now = (tex_alpha == 1) ? ((split_phase == 1) ? 1 : 2) : 0;
        const Shader3DGpu *want_sh;
        if (want_mirror) {
            want_sh = &g_sh_3d_gpu_mirror;
        } else if (mode == 1 && want_split_now == 0) {
            if (want_opaque) {
                if (pass_fog_mode < 0.5f && g_sh_3d_gpu_mod_op_nofog.prog) want_sh = &g_sh_3d_gpu_mod_op_nofog;
                else if (g_sh_3d_gpu_mod_op_fog.prog) want_sh = &g_sh_3d_gpu_mod_op_fog;
                else want_sh = &g_sh_3d_gpu_opaque;
            } else {
                if (pass_fog_mode < 0.5f && g_sh_3d_gpu_mod_at_nofog.prog) want_sh = &g_sh_3d_gpu_mod_at_nofog;
                else if (g_sh_3d_gpu_mod_at_fog.prog) want_sh = &g_sh_3d_gpu_mod_at_fog;
                else want_sh = &g_sh_3d_gpu;
            }
        } else {
            want_sh = want_opaque ? &g_sh_3d_gpu_opaque : &g_sh_3d_gpu;
        }
        if (want_sh != cur_sh) {
            cur_sh = want_sh;
            glUseProgram(cur_sh->prog);
            if (cur_sh->u_aref >= 0) glUniform1f(cur_sh->u_aref, alpha_ref);
            if (cur_sh->u_split >= 0) glUniform1f(cur_sh->u_split, 0.0f);
            if (cur_sh->u_fog_mode >= 0) glUniform1f(cur_sh->u_fog_mode, pass_fog_mode);
            if (cur_sh->u_fog_col >= 0) glUniform4fv(cur_sh->u_fog_col, 1, fog_col);
            if (cur_sh->u_clear_col >= 0) glUniform4fv(cur_sh->u_clear_col, 1, clear_col);
            if (cur_sh->u_fog_range >= 0) glUniform4fv(cur_sh->u_fog_range, 1, fog_range);
            cur_mode = -1;
            cur_wrap = -1;
            cur_split = 0;
            cur_glit = -1;
            cur_wbuf = -1;
            cur_fog_poly = -1;
            have_base = 0;
            have_tex_sb = 0;
            have_zbias = 0;
            have_lights = 0;
            have_static_clip = 0;
            cur_interp_seg = -1;
        }
        if (mode != cur_mode) {
            cur_mode = mode;
            if (cur_sh->u_mode >= 0) glUniform1f(cur_sh->u_mode, (float)cur_mode);
        }
        if (cur_mode != 0) {
            if (tex != cur_tex) {
                glBindTexture(GL_TEXTURE_2D, tex);
                cur_tex = tex;
            }
            const uint8_t hw_wrap = want_mirror ? 0u : (wrap & 3u);
            tex_apply_wrap_cached(tex, hw_wrap);
            if (want_mirror && (int)wrap != cur_wrap) {
                tex_set_wrap_uniform(cur_sh->u_wrap, wrap);
                cur_wrap = (int)wrap;
            }
        }
        if (cull != cur_cull) {
            cur_cull = cull;
            if (cur_cull == 0xc0u) {
                glDisable(GL_CULL_FACE);
            } else {
                glEnable(GL_CULL_FACE);
                glCullFace((cur_cull == 0x80u) ? GL_BACK : GL_FRONT);
            }
        }
        const GLboolean dm = (!want_trans || split_phase == 1 || (attr & (1u << 11))) ? GL_TRUE : GL_FALSE;
        if (dm != cur_depth_mask) {
            cur_depth_mask = dm;
            glDepthMask(cur_depth_mask);
        }
        const GLenum df = (attr & (1u << 14)) ? GL_LEQUAL : GL_LESS;
        if (df != cur_depth_func) {
            cur_depth_func = df;
            glDepthFunc(cur_depth_func);
        }
        if (want_trans && split_phase != 1) {
            const int poly_id = (int)((attr >> 24) & 0x3fu);
            if (poly_id != cur_poly_id) {
                glStencilFunc(GL_NOTEQUAL, 0x40 | poly_id, 0x7f);
                glStencilMask(0x7f);
                cur_poly_id = poly_id;
            }
        }

#if VITA_3D_INTERP
        if (interp_t < 0x10000 && d->seg != NO_SEG && d->seg < (uint16_t)rs->nseg && rs->segs && rs->segs[d->seg].paired) {
            if ((int)d->seg != cur_interp_seg) {
                const G3Seg *sg = &rs->segs[d->seg];
                float c[16];
                for (int j = 0; j < 3; j++) {
                    const int b = 4 * j;
                    float m0 = ((float)sg->m0[b + 0] + ((float)sg->m[b + 0] - (float)sg->m0[b + 0]) * ft) * (1.0f / 16777216.0f);
                    float m1 = ((float)sg->m0[b + 1] + ((float)sg->m[b + 1] - (float)sg->m0[b + 1]) * ft) * (1.0f / 16777216.0f);
                    float m2 = ((float)sg->m0[b + 2] + ((float)sg->m[b + 2] - (float)sg->m0[b + 2]) * ft) * (1.0f / 16777216.0f);
                    float m3 = ((float)sg->m0[b + 3] + ((float)sg->m[b + 3] - (float)sg->m0[b + 3]) * ft) * (1.0f / 16777216.0f);
                    c[0 + j]  = m0 * wide_clip_sx;
                    c[4 + j]  = m1 * wide_clip_sy;
                    c[8 + j]  = m2;
                    c[12 + j] = m3;
                }
                {
                    float m0 = ((float)sg->m0[12 + 0] + ((float)sg->m[12 + 0] - (float)sg->m0[12 + 0]) * ft) * (1.0f / 4096.0f);
                    float m1 = ((float)sg->m0[12 + 1] + ((float)sg->m[12 + 1] - (float)sg->m0[12 + 1]) * ft) * (1.0f / 4096.0f);
                    float m2 = ((float)sg->m0[12 + 2] + ((float)sg->m[12 + 2] - (float)sg->m0[12 + 2]) * ft) * (1.0f / 4096.0f);
                    float m3 = ((float)sg->m0[12 + 3] + ((float)sg->m[12 + 3] - (float)sg->m0[12 + 3]) * ft) * (1.0f / 4096.0f);
                    c[3]  = m0 * wide_clip_sx;
                    c[7]  = m1 * wide_clip_sy;
                    c[11] = m2;
                    c[15] = m3;
                }
                glUniform4fv(cur_sh->u_clip0, 1, c + 0);
                glUniform4fv(cur_sh->u_clip1, 1, c + 4);
                glUniform4fv(cur_sh->u_clip2, 1, c + 8);
                glUniform4fv(cur_sh->u_clip3, 1, c + 12);
                cur_interp_seg = (int)d->seg;
                have_static_clip = 0;
            }
        } else {
            if (!have_static_clip || memcmp(cur_clip_mat, d->clip, sizeof(cur_clip_mat)) != 0) {
                memcpy(cur_clip_mat, d->clip, sizeof(cur_clip_mat));
                glUniform4fv(cur_sh->u_clip0, 1, cur_clip_mat + 0);
                glUniform4fv(cur_sh->u_clip1, 1, cur_clip_mat + 4);
                glUniform4fv(cur_sh->u_clip2, 1, cur_clip_mat + 8);
                glUniform4fv(cur_sh->u_clip3, 1, cur_clip_mat + 12);
                have_static_clip = 1;
                cur_interp_seg = -1;
            }
        }
#else
        (void)interp_t;
        if (!have_static_clip || memcmp(cur_clip_mat, d->clip, sizeof(cur_clip_mat)) != 0) {
            memcpy(cur_clip_mat, d->clip, sizeof(cur_clip_mat));
            glUniform4fv(cur_sh->u_clip0, 1, cur_clip_mat + 0);
            glUniform4fv(cur_sh->u_clip1, 1, cur_clip_mat + 4);
            glUniform4fv(cur_sh->u_clip2, 1, cur_clip_mat + 8);
            glUniform4fv(cur_sh->u_clip3, 1, cur_clip_mat + 12);
            have_static_clip = 1;
        }
#endif
        if (!have_base || memcmp(cur_base, d->base, sizeof(cur_base)) != 0) {
            memcpy(cur_base, d->base, sizeof(cur_base));
            have_base = 1;
            glUniform4fv(cur_sh->u_base, 1, cur_base);
        }
        float eff_tex_sb[4] = { d->tex_sb[0], d->tex_sb[1], d->tex_sb[2], d->tex_sb[3] };
        if (cur_mode != 0 && !want_mirror) {
            if (unfolded && ms) {
                eff_tex_sb[0] *= 0.5f;
                eff_tex_sb[2] *= 0.5f;
            } else if (!(wrap & 1u)) {
                eff_tex_sb[2] += 0.00075f;
            }
            if (unfolded && mt) {
                eff_tex_sb[1] *= 0.5f;
                eff_tex_sb[3] *= 0.5f;
            } else if (!(wrap & 2u)) {
                eff_tex_sb[3] += 0.00075f;
            }
        }
        if (!have_tex_sb || memcmp(cur_tex_sb, eff_tex_sb, sizeof(cur_tex_sb)) != 0) {
            memcpy(cur_tex_sb, eff_tex_sb, sizeof(cur_tex_sb));
            have_tex_sb = 1;
            glUniform4fv(cur_sh->u_tex_sb, 1, cur_tex_sb);
        }
        const int d_glit = d->glit ? 1 : 0;
        if (d_glit != cur_glit) {
            cur_glit = d_glit;
            glUniform1f(cur_sh->u_glit, cur_glit ? 1.0f : 0.0f);
        }
        const int d_wbuf = d->wbuffer ? 1 : 0;
        if (cur_sh->u_wbuf >= 0 && d_wbuf != cur_wbuf) {
            cur_wbuf = d_wbuf;
            glUniform1f(cur_sh->u_wbuf, cur_wbuf ? 1.0f : 0.0f);
        }
        if (cur_sh->u_zbias >= 0) {
            const float zb = (attr & (1u << 14)) ? 0.000061f : 0.0f;
            if (!have_zbias || zb != cur_zbias) {
                cur_zbias = zb;
                have_zbias = 1;
                glUniform1f(cur_sh->u_zbias, cur_zbias);
            }
        }
        if (cur_sh->u_fog_poly >= 0) {
            const int fp = (fog_enable && (attr & 0x8000u)) ? 1 : 0;
            if (fp != cur_fog_poly) {
                cur_fog_poly = fp;
                glUniform1f(cur_sh->u_fog_poly, cur_fog_poly ? 1.0f : 0.0f);
            }
        }
        if (d_glit) {
            if (!have_lights || memcmp(cur_ldir, d->ldir, sizeof(cur_ldir)) != 0) {
                memcpy(cur_ldir, d->ldir, sizeof(cur_ldir));
                glUniform4fv(cur_sh->u_ldir0, 1, cur_ldir[0]);
                glUniform4fv(cur_sh->u_ldir1, 1, cur_ldir[1]);
                glUniform4fv(cur_sh->u_ldir2, 1, cur_ldir[2]);
                glUniform4fv(cur_sh->u_ldir3, 1, cur_ldir[3]);
            }
            if (!have_lights || memcmp(cur_lcol, d->lcol, sizeof(cur_lcol)) != 0) {
                memcpy(cur_lcol, d->lcol, sizeof(cur_lcol));
                glUniform4fv(cur_sh->u_lcol0, 1, cur_lcol[0]);
                glUniform4fv(cur_sh->u_lcol1, 1, cur_lcol[1]);
                glUniform4fv(cur_sh->u_lcol2, 1, cur_lcol[2]);
                glUniform4fv(cur_sh->u_lcol3, 1, cur_lcol[3]);
            }
            have_lights = 1;
        }
        const int want_split = (tex_alpha == 1) ? ((split_phase == 1) ? 1 : 2) : 0;
        if (cur_split != want_split) {
            cur_split = want_split;
            if (cur_sh->u_split >= 0) glUniform1f(cur_sh->u_split, (float)cur_split);
        }
        glDrawArrays(GL_TRIANGLES, (GLint)d->first, (GLsizei)d->count);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// Draws every polygon of the frame shown. The caller presents with gpu3d_vitagl_swap().
void gpu3d_vitagl_draw_ex(int skip_color_clear) {
    if (!g_vgl_ready || !g_sh_3d.prog) return;

    g_frame_num++;
    tex_flush_deferred();
    g_tex_setup_done = 0;

    const G3RenderState *rs = &g_render_snap;
    const int hwdiag = __atomic_load_n(&g_vita_hwdiag_mode, __ATOMIC_RELAXED);
    const int use_opaque_fs = (hwdiag == 1 || hwdiag == 3);
    const int use_rgba8 = (hwdiag == 2 || hwdiag == 3);
    if (use_rgba8 != s_tex_force_rgba8) {
        s_tex_force_rgba8 = use_rgba8;
        tex_cache_clear();
        s_cache_valid = 0;
    }

#if VITA_3D_INTERP
    // Track 20 Hz list swaps & pair clip matrices for 60 FPS replay (acww-3ds gpu3d_lists.h)
    if (rs->listSerial != s_shown_serial) {
        if (s_shown_serial != 0) {
            int measured = (s_sub_frame >= 2 && s_sub_frame <= 3) ? s_sub_frame : 3;
            s_period = measured;
        }
        s_shown_serial = rs->listSerial;
        s_sub_frame = 0;
        s_any_paired = 0;
        if (rs->segs && rs->nseg > 0) {
            int cut = 0;
            if (rs->hasInvView && s_prev_has_inv_view) {
                float dx = rs->invView[9] - s_prev_inv_view[9];
                float dy = rs->invView[10] - s_prev_inv_view[10];
                float dz = rs->invView[11] - s_prev_inv_view[11];
                float eye_d2 = dx * dx + dy * dy + dz * dz;
                float dot_fwd = rs->invView[6] * s_prev_inv_view[6] +
                                rs->invView[7] * s_prev_inv_view[7] +
                                rs->invView[8] * s_prev_inv_view[8];
                if (eye_d2 > 100.0f || dot_fwd < 0.75f) cut = 1;
            }
            if (cut) {
                for (int i = 0; i < rs->nseg; i++) {
                    memcpy(rs->segs[i].m0, rs->segs[i].m, sizeof(rs->segs[i].m0));
                    rs->segs[i].paired = 0;
                }
            } else if (s_prev_nseg > 0) {
                pair_segs(rs->segs, rs->nseg, s_prev_segs, s_prev_nseg);
                for (int i = 0; i < rs->nseg; i++) {
                    if (rs->segs[i].paired) { s_any_paired = 1; break; }
                }
            }
            memcpy(s_prev_segs, rs->segs, (size_t)rs->nseg * sizeof(G3Seg));
            s_prev_nseg = rs->nseg;
        } else {
            s_prev_nseg = 0;
        }
        if (rs->hasInvView) memcpy(s_prev_inv_view, rs->invView, sizeof(s_prev_inv_view));
        s_prev_has_inv_view = rs->hasInvView;
    }
    s_sub_frame++;
    extern int vita_config_get_interp(void);
    const int interp_on = vita_config_get_interp();
    const int interp_t = (s_any_paired && interp_on && s_period >= 2 && s_period <= 4 && s_sub_frame < s_period)
        ? ((s_sub_frame << 16) / s_period)
        : 0x10000;
    const int do_interp = (interp_t < 0x10000 && rs->segs != NULL && rs->nseg > 0);
#else
    const int interp_t = 0x10000;
#endif
    const int tex_enable = (rs->dispcnt & 1u) != 0;
    const int blend_enable = (rs->dispcnt & 8u) != 0;
    const int fog_enable = (rs->dispcnt & 0x80u) != 0;
    const int fog_alpha_only = (rs->dispcnt & 0x40u) != 0;
    const float fog_mode = fog_enable ? (fog_alpha_only ? 2.0f : 1.0f) : 0.0f;
    const uint32_t fc = rs->fogColor;
    const float fog_col[4] = {
        (float)(fc & 31u) * (1.0f / 31.0f),
        (float)((fc >> 5) & 31u) * (1.0f / 31.0f),
        (float)((fc >> 10) & 31u) * (1.0f / 31.0f),
        (float)((fc >> 16) & 31u) * (1.0f / 31.0f)
    };
    float fog_range[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (fog_enable) compute_fog_range(rs, fog_range);
    // Match KH-Vita & DS 5-bit alpha threshold: alpha 0 is always discarded (0.5 / 31.0); with bit 2, <= alphaRef
    const float alpha_ref = (rs->dispcnt & 4u)
        ? (((float)rs->alphaRef + 0.5f) * (1.0f / 31.0f))
        : (0.5f / 31.0f);

    const int need_rebuild = !s_cache_valid ||
        rs->listSerial != s_cache_serial ||
        rs->texVramGen != s_cache_tex_gen ||
        (rs->dispcnt & 0x81u) != (s_cache_dispcnt & 0x81u) ||
#if VITA_3D_INTERP
        (s_cache_has_paired_cpu && (do_interp || (s_cache_interp && !do_interp))) ||
#endif
        rs->npoly != s_cache_npoly;

    if (need_rebuild) {
        __atomic_fetch_add(&g_vita_3d_rebuilds, 1, __ATOMIC_RELAXED);

        // Wide 16:9 clip-space scale: maps [-(128+WIDE_X)/128*w, +(128+WIDE_X)/128*w] -> [-w, +w]
        const float wide_clip_sx = 128.0f / (128.0f + (float)GPU3D_WIDE_X);
        const float wide_clip_sy = 96.0f / (96.0f + (float)GPU3D_WIDE_Y);
        static const float kInvTexDim[8] = {
            1.0f / (16.0f * 8.0f),   1.0f / (16.0f * 16.0f),
            1.0f / (16.0f * 32.0f),  1.0f / (16.0f * 64.0f),
            1.0f / (16.0f * 128.0f), 1.0f / (16.0f * 256.0f),
            1.0f / (16.0f * 512.0f), 1.0f / (16.0f * 1024.0f),
        };

        uint32_t last_tp = 0xffffffffu, last_pal = 0xffffffffu;
        GLuint last_tex = 0;
        int total_verts = 0;
        int nbatches = 0;
#if VITA_3D_INTERP
        int any_paired_cpu = 0;
#endif
        const int n = rs->npoly;
        for (int i = 0; i < n; i++) {
            const G3Polygon *p = rs->poly[i];
            const int nv = p->nv;
            if (nv < 3 || nv > MAX_POLY_VERTS) continue;
            if (p->shadowMask || p->shadow) continue;

            const int tri_verts = (nv - 2) * 3;
            if (total_verts + tri_verts > VGL_CACHE_MAX_VERTS) break;

            const uint32_t attr = p->attr;
            const uint32_t texparam = p->texparam;
            const uint32_t texpal = p->texpal;
            const int pmode = (int)((attr >> 4) & 3u);
            const int alpha5 = (int)((attr >> 16) & 31u);
            const uint8_t a = k5to8[alpha5 ? alpha5 : 31];
            const int depth_equal = (attr & (1u << 14)) != 0;
            const uint8_t cull = (uint8_t)(attr & 0xc0u);
            const int trans = p->translucent ? 1 : 0;
            const int poly_id = trans ? (int)((attr >> 24) & 0x3fu) : 0;
            const uint8_t depth_mask = (!trans || (attr & (1u << 11))) ? 1 : 0;
            const int fmt = tex_enable ? (int)((texparam >> 26) & 7u) : 0;
            const uint8_t wrap = (uint8_t)((texparam >> 16) & 0xfu);
            const uint8_t tex_alpha = (trans && (alpha5 == 0 || alpha5 == 31))
                ? (uint8_t)(pmode == 1 ? 2 : ((fmt == 1 || fmt == 6) ? 1 : 0))
                : 0;
            const int ms = ((wrap & 5u) == 5u);
            const int mt = ((wrap & 10u) == 10u);
            const int unfolded = (fmt && (ms || mt) && wrap_can_unfold_mirror(texparam));
            GLuint tex = 0;
            if (fmt) {
                const uint32_t tp_key = tex_cache_key_tp(texparam);
                const uint32_t pal_key = (fmt == 7) ? 0u : (texpal & 0x1fffu);
                if (tp_key == last_tp && pal_key == last_pal) {
                    tex = last_tex;
                } else {
                    tex = tex_get(texparam, texpal, 0);
                    last_tp = tp_key;
                    last_pal = pal_key;
                    last_tex = tex;
                }
            }
            // mode: 0 = untextured, 1 = modulation, 2 = decal
            const uint8_t mode = (uint8_t)(!tex ? 0 : (pmode == 1 ? 2 : 1));
            const uint8_t sw_mirror = (uint8_t)((mode != 0 && (ms || mt) && !unfolded) ? 1 : 0);
            const uint8_t opaque_tex = (!trans && (mode == 0 || (fmt >= 2 && fmt <= 4 && !((texparam >> 29) & 1u)))) ? 1 : 0;

            VglBatch *bat = nbatches > 0 ? &g_batches[nbatches - 1] : NULL;
            if (!bat ||
                bat->mode != mode ||
                (mode != 0 && (bat->tex != tex || bat->wrap != wrap || bat->sw_mirror != sw_mirror)) ||
                bat->depth_mask != depth_mask ||
                bat->depth_equal != (uint8_t)depth_equal ||
                bat->cull != cull ||
                bat->trans != (uint8_t)trans ||
                bat->tex_alpha != tex_alpha ||
                bat->opaque_tex != opaque_tex ||
                (trans && bat->poly_id != (uint8_t)poly_id)) {
                if (nbatches >= VGL_CACHE_MAX_BATCHES) break;
                bat = &g_batches[nbatches++];
                bat->first = (uint32_t)total_verts;
                bat->count = 0;
                bat->tex = tex;
                bat->mode = mode;
                bat->wrap = wrap;
                bat->depth_mask = depth_mask;
                bat->depth_equal = (uint8_t)depth_equal;
                bat->trans = (uint8_t)trans;
                bat->tex_alpha = tex_alpha;
                bat->poly_id = (uint8_t)poly_id;
                bat->cull = cull;
                bat->opaque_tex = opaque_tex;
                bat->sw_mirror = sw_mirror;
            }

            VglVtx3D pv[MAX_POLY_VERTS];
            const float inv_tw = kInvTexDim[(texparam >> 20) & 7u];
            const float inv_th = kInvTexDim[(texparam >> 23) & 7u];
            const float scale_u = (unfolded && ms) ? (inv_tw * 0.5f) : inv_tw;
            const float scale_v = (unfolded && mt) ? (inv_th * 0.5f) : inv_th;
            const float uv_bias_s = (mode != 0 && !sw_mirror && !(wrap & 1u)) ? 0.00075f : 0.0f;
            const float uv_bias_t = (mode != 0 && !sw_mirror && !(wrap & 2u)) ? 0.00075f : 0.0f;

            // Homogeneous 4D clip-space replay (exact acww-3ds gpu3d_lists.h): because polygons are no longer
            // CPU-clipped, every vertex has its exact original obj[3] and hardware GPU clipping handles all edges
            // and the near plane with zero seams, zero streaks, and zero wobble.
#if VITA_3D_INTERP
            int poly_interp = do_interp;
            if (poly_interp) {
                for (int k = 0; k < nv; k++) {
                    const G3Vertex *vk = p->v[k];
                    if (vk->seg == NO_SEG || vk->seg >= (u16)rs->nseg || !rs->segs[vk->seg].paired) {
                        poly_interp = 0;
                        break;
                    }
                }
                if (poly_interp) any_paired_cpu = 1;
            }
#endif
            const int poly_fog = (fog_enable && (attr & 0x8000u)) ? 1 : 0;
            const int is_wbuf = p->wbuffer;
            for (int k = 0; k < nv; k++) {
                const G3Vertex *vk = p->v[k];
#if VITA_3D_INTERP
                s32 ipos[4];
                const s32 *cp;
                if (poly_interp) {
                    const G3Seg *sg = &rs->segs[vk->seg];
                    s32 p0[4], p1[4];
                    xform_obj(p0, sg->m0, vk->obj);
                    xform_obj(p1, sg->m, vk->obj);
                    for (int c = 0; c < 4; c++)
                        ipos[c] = p0[c] + (s32)(((s64)(p1[c] - p0[c]) * interp_t) >> 16);
                    cp = ipos;
                } else {
                    cp = vk->pos;
                }
#else
                const s32 *cp = vk->pos;
#endif
                float cx = (float)cp[0] * wide_clip_sx;
                float cy = (float)cp[1] * wide_clip_sy;
                float cw = (float)cp[3];
                float cz = is_wbuf ? (1.0078431f * cw - 4112.06287f) : (float)cp[2];
                if (depth_equal) {
                    cz -= 0.000061f * cw;
                }
                pv[k].pos[0] = cx;
                pv[k].pos[1] = cy;
                pv[k].pos[2] = cz;
                pv[k].pos[3] = cw;
                pv[k].uv[0] = (float)vk->tex[0] * scale_u + uv_bias_s;
                pv[k].uv[1] = (float)vk->tex[1] * scale_v + uv_bias_t;
                // vk->color is 9-bit (0..511); convert via 6-bit (>> 3) to 8-bit (0..255)
                int r6 = vk->color[0] >> 3; if (r6 < 0) r6 = 0; else if (r6 > 63) r6 = 63;
                int g6 = vk->color[1] >> 3; if (g6 < 0) g6 = 0; else if (g6 > 63) g6 = 63;
                int b6 = vk->color[2] >> 3; if (b6 < 0) b6 = 0; else if (b6 > 63) b6 = 63;
                pv[k].col[0] = (uint8_t)((r6 << 2) | (r6 >> 4));
                pv[k].col[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
                pv[k].col[2] = (uint8_t)((b6 << 2) | (b6 >> 4));
                pv[k].col[3] = a;
                if (poly_fog) {
                    int32_t z24;
                    if (is_wbuf) {
                        z24 = cp[3];
                    } else {
                        float ndc_z = (cw > 1e-5f) ? (cz / cw) : 1.0f;
                        z24 = (int32_t)((ndc_z * 0.5f + 0.5f) * 16777215.0f);
                    }
                    if (z24 < 0) z24 = 0; else if (z24 > 16777215) z24 = 16777215;
                    pv[k].fog = (float)fog_density(rs, z24) * (1.0f / 128.0f);
                } else {
                    pv[k].fog = 0.0f;
                }
            }
            for (int k = 1; k + 1 < nv; k++) {
                g_vtx_buf[total_verts++] = pv[0];
                g_vtx_buf[total_verts++] = pv[k];
                g_vtx_buf[total_verts++] = pv[k + 1];
            }
            bat->count += (uint32_t)tri_verts;
        }

        if (total_verts > 0) {
            if (!g_vbo[0]) glGenBuffers(VGL_VBO_RING, g_vbo);
            g_vbo_idx = (g_vbo_idx + 1) % VGL_VBO_RING;
            s_cache_vbo = g_vbo[g_vbo_idx];
            glBindBuffer(GL_ARRAY_BUFFER, s_cache_vbo);
            if ((uint32_t)total_verts > g_vbo_cap[g_vbo_idx]) {
                uint32_t new_cap = ((uint32_t)total_verts + 2047u) & ~2047u;
                if (new_cap > VGL_CACHE_MAX_VERTS) new_cap = VGL_CACHE_MAX_VERTS;
                glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)new_cap * sizeof(VglVtx3D)), NULL, GL_DYNAMIC_DRAW);
                g_vbo_cap[g_vbo_idx] = new_cap;
            }
            glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t)total_verts * sizeof(VglVtx3D)), g_vtx_buf);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }

        s_cache_valid = 1;
        s_cache_serial = rs->listSerial;
        s_cache_tex_gen = rs->texVramGen;
        s_cache_dispcnt = rs->dispcnt;
        s_cache_npoly = rs->npoly;
        s_cache_nbatches = nbatches;
        int ob = 0;
        while (ob < nbatches && !g_batches[ob].trans) ob++;
        s_cache_opaque_batches = ob;
        s_cache_nverts = total_verts;
#if VITA_3D_INTERP
        s_cache_interp = do_interp;
        s_cache_has_paired_cpu = do_interp ? any_paired_cpu : (s_any_paired && rs->npoly > 0);
#endif
    } else {
        __atomic_fetch_add(&g_vita_3d_replays, 1, __ATOMIC_RELAXED);
    }

    // Upload any newly cached display-list meshes to the static GPU VBO
    const uint32_t mesh_cur = g_mesh_count;
    if (mesh_cur > g_mesh_uploaded) {
        if (!g_mesh_vbo) {
            glGenBuffers(1, &g_mesh_vbo);
            glBindBuffer(GL_ARRAY_BUFFER, g_mesh_vbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(VGL_MESH_MAX_VERTS * sizeof(G3GpuVertex)), NULL, GL_STATIC_DRAW);
        } else {
            glBindBuffer(GL_ARRAY_BUFFER, g_mesh_vbo);
        }
        glBufferSubData(GL_ARRAY_BUFFER,
                        (GLintptr)((size_t)g_mesh_uploaded * sizeof(G3GpuVertex)),
                        (GLsizeiptr)((size_t)(mesh_cur - g_mesh_uploaded) * sizeof(G3GpuVertex)),
                        &g_mesh_vtx[g_mesh_uploaded]);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        g_mesh_uploaded = mesh_cur;
    }

    const uint32_t cc = rs->clearColor;
    const float clear_col[4] = {
        (float)(cc & 31u) * (1.0f / 31.0f),
        (float)((cc >> 5) & 31u) * (1.0f / 31.0f),
        (float)((cc >> 10) & 31u) * (1.0f / 31.0f),
        1.0f
    };
    const uint32_t cd = (uint32_t)(rs->clearDepth & 0x7fffu) * 0x200u + ((rs->clearDepth & 0x7fffu) == 0x7fffu ? 0x1ffu : 0u);
    glDepthMask(GL_TRUE);
    glStencilMask(0xff);
    glClearDepthf(rs->wbuffer ? 1.0f : ((float)cd * (1.0f / 16777215.0f)));
    glClearStencil(0);
    if (skip_color_clear) {
        glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    } else {
        glClearColor(clear_col[0], clear_col[1], clear_col[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }

    if ((s_cache_nverts <= 0 || s_cache_nbatches <= 0 || !s_cache_vbo) && rs->ngpuDraws <= 0) return;

    draw_cpu_batches(0, s_cache_opaque_batches, 0, use_opaque_fs, blend_enable, alpha_ref, fog_mode, fog_col, clear_col);
    draw_gpu_pass(rs, 0, 0, use_opaque_fs, tex_enable, blend_enable, alpha_ref, fog_mode, fog_col, clear_col, fog_range, interp_t);
    draw_cpu_batches(s_cache_opaque_batches, s_cache_nbatches, 1, 0, blend_enable, alpha_ref, fog_mode, fog_col, clear_col);
    draw_gpu_pass(rs, 1, 1, 0, tex_enable, blend_enable, alpha_ref, fog_mode, fog_col, clear_col, fog_range, interp_t);
    draw_cpu_batches(s_cache_opaque_batches, s_cache_nbatches, 2, 0, blend_enable, alpha_ref, fog_mode, fog_col, clear_col);
    draw_gpu_pass(rs, 1, 2, 0, tex_enable, blend_enable, alpha_ref, fog_mode, fog_col, clear_col, fog_range, interp_t);
#ifdef ACWW_VITA_PERF_LOG
    vita_perf_set_3d_counts((uint32_t)s_cache_nbatches, (uint32_t)rs->ngpuDraws, (uint32_t)gG3Render.npoly);
#endif

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(0);
    glUseProgram(0);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xff);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void gpu3d_vitagl_draw(void) {
    gpu3d_vitagl_draw_ex(0);
}

void gpu3d_vitagl_swap(void) {
    if (g_vgl_ready) vglSwapBuffers(GL_FALSE);
}

#endif
