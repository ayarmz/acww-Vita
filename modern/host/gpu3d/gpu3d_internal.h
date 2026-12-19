// The own 3D engine's shared state (gpu3d.h): the geometry engine (gpu3d_geom.c) fills polygon lists, the
// rasteriser (gpu3d_raster.c) draws them.
#ifndef GPU3D_INTERNAL_H
#define GPU3D_INTERNAL_H

#include "gpu3d.h"

typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

enum { MAX_VERTICES = 6144, MAX_POLYGONS = 2048 };
#ifdef ACWW_VITAGL_RENDER
enum { MAX_SEGS = 2048, NO_SEG = 0xffff, MAX_GPU_DRAWS = 2048 };
typedef struct {
    float pos[3];
    float cn[3];
    float tc[2];
} G3GpuVertex;

typedef struct {
    uint32_t first;
    uint32_t count;
    uint32_t attr;
    uint32_t texparam;
    uint32_t texpal;
    uint8_t glit;
    uint8_t translucent;
    uint8_t wbuffer;
    uint8_t pad;
    uint16_t seg;
    float clip[16];
    float base[4];
    float ldir[4][4];
    float lcol[4][4];
    float tex_sb[4];
} G3GpuDraw;

int gpu3d_vita_mesh_store(const G3GpuVertex *v, uint32_t count, uint32_t *first_out);

typedef struct G3Seg {
    s32 m[16];       // clip matrix (20.12)
    s32 m0[16];      // paired clip matrix from previous list (filled by gpu3d_vitagl)
    s32 anchor[3];   // object coordinates of the first vertex under this matrix
    float world[3];  // 3D world-space position of anchor (camera-independent)
    u32 sig;         // FNV-1a hash of the first up to 4 vertices' object coordinates
    int n;           // vertices hashed into sig (0..4)
    u8 paired;       // 1 if m0 differs from m (paired with previous list)
    u8 has_world;    // 1 if world[] is valid (computed via sPos * invViewMtx)
} G3Seg;
#endif

typedef struct G3Vertex {
    s32 pos[4];       // clip coordinates x, y, z, w
#ifdef ACWW_VITAGL_RENDER
    s32 obj[3];       // object coordinates (for 20->60 FPS clip-matrix replay, acww-3ds style)
    u16 seg;          // index into G3RenderState::segs (NO_SEG if none)
#endif
    s32 color[3];     // 5-bit colour << 4 | 0xf when non-zero (9 bits: clipping interpolates in that precision)
    s16 tex[2];       // texture coordinates (1.11.4)
#ifndef ACWW_VITAGL_RENDER
    u8 clipped;       // made by clipping (or of a clipped polygon): not shared with the next polygon of a strip
    u8 screenDone;
    s32 x, y;         // screen position (9 and 8 bits)
    s32 hx, hy;       // the same with 4 fractional bits
    int dbgLight;     // (diagnostics: the lighting record of its colour, -1 none)
    u8 farAxis;       // made by clipping against a plane of this axis + 1 (0 none), from outside vertex far:
    s32 farPos[4], farColor[3];  // (an edge crossing both planes of an axis: the second crossing from there)
    u8 dbgClips;      // (diagnostics: the interpolations behind it; for the last one the inside and outside
    s32 dbgClip[8];   // colours, din, dout)
#endif
} G3Vertex;

typedef struct G3Polygon {
    G3Vertex *v[10];
    int nv;
#ifndef ACWW_VITAGL_RENDER
    s32 z[10];        // depth value per vertex (24-bit Z, or W)
    s32 w[10];        // W per vertex
#endif
    u32 attr, texparam, texpal;
    u8 wbuffer, facing, translucent, shadowMask, shadow, line, degenerate;
#ifndef ACWW_VITAGL_RENDER
    int vtop, vbottom;  // vertex indices of the top and bottom
    s32 ytop, ybottom, xtop, xbottom;
#endif
    u32 sortKey;
    int index;          // submission order
#ifndef ACWW_VITAGL_RENDER
    G3Vertex orig[4];   // (diagnostics: the vertices before clipping)
    int norig;
#endif
} G3Polygon;

// the polygon list the rasteriser draws (handed over at the swap) and the rendering registers latched with it
typedef struct G3RenderState {
    G3Polygon *poly[MAX_POLYGONS];
    int npoly;
    int wbuffer, manualSort;
    u32 dispcnt;
    u16 clearColor, clearAttrHi;   // CLEAR_COLOR low half (colour, fog bit 15), high half (alpha, polygon id)
    u16 clearDepth, clearOffset;
    u8 alphaRef;
    u16 toon[32];
    u16 edge[8];
    u32 fogColor;
    u16 fogOffset;
    u8 fogTable[32];
#ifdef ACWW_VITAGL_RENDER
    G3Seg *segs;
    int nseg;
    G3GpuDraw *gpuDraws;
    int ngpuDraws;
    u32 listSerial;
    u8 vramCnt[9];
    u32 texVramGen;
    float invView[12]; // 4x3 inverse view matrix (world units) for camera-cut detection
    u8 hasInvView;
#endif
} G3RenderState;

extern G3RenderState gG3Render;
extern const uint8_t *const *gG3Banks;  // VRAM banks A-I (gpu3d_frame)
extern u8 gG3VramCnt[9];

// gpu3d_raster.c
void g3_render(void);                    // gG3Render into the frame buffer
const u32 *g3_frame_lines(void);
int g3_raster_pixel_polygon(int x, int y);  // index into gG3Render.poly, -1 none
void g3_raster_diagnostics(int on);

// gpu3d_wgpu.c (HOST_WGPU builds; elsewhere g3w_init fails)
int g3w_init(void *device, void *queue, int scale);
void g3w_render(const G3RenderState *r, const u8 *img, const u8 *pal, u32 *out);
void *g3w_picture(void);

// feature census (gpu3d_geom.c)
void g3_feature(int id);
enum {
    F_CMD = 0,          // + command 0..0x7f
    F_POLYMODE = 0x80,  // + 0..3
    F_TEXFMT = 0x84,    // + 0..7
    F_TEXGEN = 0x8c,    // + 0..3
    F_LIGHT = 0x90,
    F_SHININESS_TABLE,
    F_CLIP,
    F_FARCLIP_HIDE,
    F_CULLED,
    F_ONEDOT_HIDE,
    F_TRANSLUCENT,
    F_WIREFRAME,
    F_DEPTH_EQUAL,
    F_FOG_POLY,
    F_WBUFFER,
    F_ZBUFFER_POLYS,
    F_MANUAL_SORT,
    F_STACK_ERROR,
    F_RAM_OVERFLOW,
    F_FIFO_QUEUED,
    F_SWAP_QUEUED,
    F_FIFO_FULL,
    F_TEX_REPEAT,
    F_TEX_FLIP,
    F_TEX_CLAMP,
    F_COLOR0_TRANSPARENT,
    F_TRANS_DEPTH_UPDATE,
    F_LINE_POLY,
    F_TEXTURE_OFF,      // DISP3DCNT texture mapping off
    F_TOON_HIGHLIGHT,   // DISP3DCNT bit 1
    F_ALPHA_TEST,
    F_ALPHA_BLEND,
    F_ANTIALIAS,
    F_EDGE_MARK,
    F_FOG_ALPHA_ONLY,
    F_FOG,
    F_REAR_BITMAP,
    F_BOX_TEST, F_POS_TEST, F_VEC_TEST,
    F_READ_CLIPMTX, F_READ_VECMTX, F_READ_RAMCOUNT, F_READ_POSRESULT, F_READ_VECRESULT, F_READ_RDLINES,
    F_GEOM_OFF_WRITE,
    F_SHADOW_MASK, F_SHADOW,
    F_COUNT
};

#endif
