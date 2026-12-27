// PS Vita frontend backend (frontend.h): sceCtrl input, sceTouch front touch, and sceAudioOut stub/output.
#ifdef __vita__

#include "frontend.h"
#include "plat.h"
#include "vita_port.h"
#include "vita_config.h"
#include "vita_menu.h"
#include "vita_perf.h"

#include <psp2/appmgr.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void host_boot_log(const char *msg);
void frontend_backend_close(void);

#ifdef ACWW_VITAGL_RENDER
#include <vitaGL.h>
int gpu3d_vitagl_init(void);
void gpu3d_vitagl_snapshot(void);
void gpu3d_vitagl_draw(void);
void gpu3d_vitagl_draw_ex(int skip_color_clear);
void gpu3d_vitagl_swap(void);
static int g_vgl_active = 0;
#define VGL_TEX_RING 6
static GLuint g_overlay_tex[VGL_TEX_RING] = { 0 };
static GLuint g_top_tex[VGL_TEX_RING] = { 0 };
static int g_top_tex_idx = 0;
static int g_ovl_tex_idx = 0;
static uint32_t g_top_last_key = 0;
static uint32_t g_ovl_last_key = 0;
static uint32_t g_sub_vis_key = 0;
static int g_sub_vis_val = 0;
static GLuint g_2d_prog_opaque = 0;
static GLint g_2d_op_u_sa = -1;
static GLint g_2d_op_u_clamp = -1;
static GLuint g_2d_prog_key = 0;
static GLint g_2d_key_u_sa = -1;
static GLint g_2d_key_u_clamp = -1;
static GLint g_2d_key_u_h0 = -1;
static GLint g_2d_key_u_h1 = -1;
static GLuint g_2d_prog_key_nohole = 0;
static GLint g_2d_knh_u_sa = -1;
static GLint g_2d_knh_u_clamp = -1;
static GLuint g_2d_prog_fast = 0;
static GLint g_2d_fast_u_alpha = -1;
static GLuint g_iris_prog = 0;
static GLint g_iris_u_rsq = -1;
uint32_t gpu2d_read32(uint32_t addr);
uint32_t gpu2d_screen_gen(int screen);
void gpu2d_screen_hud_rects(int screen, VitaHudRect *clock_r, VitaHudRect *wallet_r);
const uint32_t *gpu3d_lines(void);
extern uint32_t g_vita_2d_rendered[2];
extern uint32_t g_vita_2d_skipped[2];
extern uint32_t g_vita_3d_rebuilds;
extern uint32_t g_vita_3d_replays;

static const char g_2d_vs[] =
    "void main(float2 aPos, float2 aUv, out float4 vPos : POSITION, out float2 vTexel : TEXCOORD0) {\n"
    "    vPos = float4(aPos, 0.0, 1.0);\n"
    "    vTexel = aUv * float2(256.0, 192.0);\n"
    "}\n";

static const char g_2d_fs_opaque[] =
    "float4 main(float2 vTexel : TEXCOORD0, uniform sampler2D uTex, uniform float4 uScaleAlpha, uniform float4 uClampRect) : COLOR {\n"
    "    float2 t = vTexel - 0.5;\n"
    "    float2 f = frac(t);\n"
    "    float2 uv = (floor(t) + 0.5 + clamp((f - 0.5) * uScaleAlpha.xy + 0.5, 0.0, 1.0)) * float2(1.0 / 256.0, 1.0 / 192.0);\n"
    "    uv = clamp(uv, uClampRect.xy, uClampRect.zw);\n"
    "    float4 c = tex2D(uTex, uv);\n"
    "    return float4(c.b, c.g, c.r, uScaleAlpha.z);\n"
    "}\n";

static const char g_2d_fs_key[] =
    "float4 main(float2 vTexel : TEXCOORD0, uniform sampler2D uTex, uniform float4 uScaleAlpha, uniform float4 uClampRect, uniform float4 uHole0, uniform float4 uHole1) : COLOR {\n"
    "    if (vTexel.x >= uHole0.x && vTexel.x <= uHole0.z && vTexel.y >= uHole0.y && vTexel.y <= uHole0.w) discard;\n"
    "    if (vTexel.x >= uHole1.x && vTexel.x <= uHole1.z && vTexel.y >= uHole1.y && vTexel.y <= uHole1.w) discard;\n"
    "    float2 t = vTexel - 0.5;\n"
    "    float2 f = frac(t);\n"
    "    float2 uv = (floor(t) + 0.5 + clamp((f - 0.5) * uScaleAlpha.xy + 0.5, 0.0, 1.0)) * float2(1.0 / 256.0, 1.0 / 192.0);\n"
    "    uv = clamp(uv, uClampRect.xy, uClampRect.zw);\n"
    "    float4 c = tex2D(uTex, uv);\n"
    "    if (c.a < 0.004) discard;\n"
    "    return float4(c.b, c.g, c.r, c.a) * uScaleAlpha.z;\n"
    "}\n";

static const char g_2d_fs_key_nohole[] =
    "float4 main(float2 vTexel : TEXCOORD0, uniform sampler2D uTex, uniform float4 uScaleAlpha, uniform float4 uClampRect) : COLOR {\n"
    "    float2 t = vTexel - 0.5;\n"
    "    float2 f = frac(t);\n"
    "    float2 uv = (floor(t) + 0.5 + clamp((f - 0.5) * uScaleAlpha.xy + 0.5, 0.0, 1.0)) * float2(1.0 / 256.0, 1.0 / 192.0);\n"
    "    uv = clamp(uv, uClampRect.xy, uClampRect.zw);\n"
    "    float4 c = tex2D(uTex, uv);\n"
    "    if (c.a < 0.004) discard;\n"
    "    return float4(c.b, c.g, c.r, c.a) * uScaleAlpha.z;\n"
    "}\n";

static const char g_2d_vs_fast[] =
    "void main(float2 aPos, float2 aUv, out float4 vPos : POSITION, out float2 vUv : TEXCOORD0) {\n"
    "    vPos = float4(aPos, 0.0, 1.0);\n"
    "    vUv = aUv;\n"
    "}\n";

static const char g_2d_fs_fast[] =
    "float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uTex, uniform float uAlpha) : COLOR {\n"
    "    float4 c = tex2D(uTex, vUv);\n"
    "    return float4(c.b, c.g, c.r, uAlpha);\n"
    "}\n";

static const char g_iris_vs[] =
    "void main(float2 aPos, float2 aUv, out float4 vPos : POSITION, out float2 vPx : TEXCOORD0) {\n"
    "    vPos = float4(aPos, 0.0, 1.0);\n"
    "    vPx = aUv * float2(960.0, 544.0);\n"
    "}\n";

static const char g_iris_fs[] =
    "float4 main(float2 vPx : TEXCOORD0, uniform float uRadiusSq) : COLOR {\n"
    "    float2 d = vPx - float2(480.0, 272.0);\n"
    "    if (dot(d, d) < uRadiusSq) discard;\n"
    "    return float4(0.0, 0.0, 0.0, 1.0);\n"
    "}\n";

static GLuint vgl_2d_build_prog(const char *vsrc, const char *fsrc, const char *tag) {
    GLint ok = 0;
    GLuint vs = glCreateShader(GL_CG_VERTEX_SHADER_EXT);
    glShaderSource(vs, 1, &vsrc, NULL);
    glCompileShader(vs);
    glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[96];
        snprintf(msg, sizeof(msg), "vgl_2d_init(%s): VS compile failed", tag);
        host_boot_log(msg);
        glDeleteShader(vs);
        return 0;
    }

    GLuint fs = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
    glShaderSource(fs, 1, &fsrc, NULL);
    glCompileShader(fs);
    glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[96];
        snprintf(msg, sizeof(msg), "vgl_2d_init(%s): FS compile failed", tag);
        host_boot_log(msg);
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char msg[96];
        snprintf(msg, sizeof(msg), "vgl_2d_init(%s): program link failed", tag);
        host_boot_log(msg);
        glDeleteProgram(prog);
        return 0;
    }
    glUseProgram(prog);
    GLint u_tex = glGetUniformLocation(prog, "uTex");
    if (u_tex >= 0) glUniform1i(u_tex, 0);
    glUseProgram(0);
    return prog;
}

static void vgl_2d_init(void) {
    if (!g_2d_prog_opaque) {
        g_2d_prog_opaque = vgl_2d_build_prog(g_2d_vs, g_2d_fs_opaque, "opaque");
        if (g_2d_prog_opaque) {
            g_2d_op_u_sa = glGetUniformLocation(g_2d_prog_opaque, "uScaleAlpha");
            g_2d_op_u_clamp = glGetUniformLocation(g_2d_prog_opaque, "uClampRect");
        }
    }
    if (!g_2d_prog_key) {
        g_2d_prog_key = vgl_2d_build_prog(g_2d_vs, g_2d_fs_key, "key");
        if (g_2d_prog_key) {
            g_2d_key_u_sa = glGetUniformLocation(g_2d_prog_key, "uScaleAlpha");
            g_2d_key_u_clamp = glGetUniformLocation(g_2d_prog_key, "uClampRect");
            g_2d_key_u_h0 = glGetUniformLocation(g_2d_prog_key, "uHole0");
            g_2d_key_u_h1 = glGetUniformLocation(g_2d_prog_key, "uHole1");
        }
    }
    if (!g_2d_prog_key_nohole) {
        g_2d_prog_key_nohole = vgl_2d_build_prog(g_2d_vs, g_2d_fs_key_nohole, "key_nohole");
        if (g_2d_prog_key_nohole) {
            g_2d_knh_u_sa = glGetUniformLocation(g_2d_prog_key_nohole, "uScaleAlpha");
            g_2d_knh_u_clamp = glGetUniformLocation(g_2d_prog_key_nohole, "uClampRect");
        }
    }
    if (!g_2d_prog_fast) {
        g_2d_prog_fast = vgl_2d_build_prog(g_2d_vs_fast, g_2d_fs_fast, "fast");
        if (g_2d_prog_fast) {
            g_2d_fast_u_alpha = glGetUniformLocation(g_2d_prog_fast, "uAlpha");
        }
    }
    if (!g_iris_prog) {
        g_iris_prog = vgl_2d_build_prog(g_iris_vs, g_iris_fs, "iris");
        if (g_iris_prog) {
            g_iris_u_rsq = glGetUniformLocation(g_iris_prog, "uRadiusSq");
        }
    }
    if (g_2d_prog_opaque && g_2d_prog_key && g_2d_prog_key_nohole && g_2d_prog_fast && g_iris_prog) {
        host_boot_log("vgl_2d_init: sharp-bilinear+fast+iris ok");
    }
}

#ifdef ACWW_VITA_PERF_LOG
uint64_t g_vita_perf_snd7_ns = 0;
uint64_t g_vita_perf_vram_ns = 0;
uint64_t g_vita_perf_gpu2d_ns = 0;
uint64_t g_vita_perf_wait2d_ns = 0;
uint64_t g_vita_perf_waitgl_ns = 0;
uint64_t g_vita_perf_geom3d_ns = 0;
uint64_t g_vita_perf_geom_blk_ns = 0;
uint64_t g_vita_perf_geom_reg_ns = 0;
uint64_t g_vita_perf_geom_frm_ns = 0;
#endif

// 4:3 centered 2D HUD rect over the 16:9 960x544 3D picture (256/340 * 960 = 722.8 -> 724 px centered)
#define VITA_HUD_X 118
#define VITA_HUD_W 724

static void vgl_fill_rect(float x0, float y0, float w, float h, float r, float g, float b, float a) {
    const float nx0 = (x0 / 960.0f) * 2.0f - 1.0f;
    const float nx1 = ((x0 + w) / 960.0f) * 2.0f - 1.0f;
    const float ny0 = 1.0f - (y0 / 544.0f) * 2.0f;
    const float ny1 = 1.0f - ((y0 + h) / 544.0f) * 2.0f;
    const float vtx[8] = { nx0, ny0, nx1, ny0, nx0, ny1, nx1, ny1 };
    const uint8_t cr = (uint8_t)(r * 255.0f), cg = (uint8_t)(g * 255.0f), cb = (uint8_t)(b * 255.0f), ca = (uint8_t)(a * 255.0f);
    const uint8_t col[16] = { cr, cg, cb, ca, cr, cg, cb, ca, cr, cg, cb, ca, cr, cg, cb, ca };
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, 0, vtx);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glEnable(GL_DEPTH_TEST);
}

static void vgl_blit_fast(GLuint *tex, const uint32_t *px, int upload,
                          float x0, float y0, float w, float h, int linear, float alpha) {
    if (!g_2d_prog_fast) return;
    const GLint filt = linear ? GL_LINEAR : GL_NEAREST;
    if (!*tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 192, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    } else {
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        if (upload) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    const float nx0 = (x0 / 960.0f) * 2.0f - 1.0f;
    const float nx1 = ((x0 + w) / 960.0f) * 2.0f - 1.0f;
    const float ny0 = 1.0f - (y0 / 544.0f) * 2.0f;
    const float ny1 = 1.0f - ((y0 + h) / 544.0f) * 2.0f;
    static float vtx[8];
    static const float uv[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f };
    vtx[0] = nx0; vtx[1] = ny0;
    vtx[2] = nx1; vtx[3] = ny0;
    vtx[4] = nx0; vtx[5] = ny1;
    vtx[6] = nx1; vtx[7] = ny1;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    if (alpha < 0.999f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    glUseProgram(g_2d_prog_fast);
    if (g_2d_fast_u_alpha >= 0) glUniform1f(g_2d_fast_u_alpha, alpha);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vtx);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(0);
    glUseProgram(0);
    glEnable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

static void vgl_draw_iris(float radius) {
    if (!g_iris_prog) return;
    static const float vtx[8] = { -1.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f };
    static const float uv[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f };
    const float rsq = (radius <= 0.1f) ? -1.0f : (radius * radius);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glUseProgram(g_iris_prog);
    if (g_iris_u_rsq >= 0) glUniform1f(g_iris_u_rsq, rsq);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vtx);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(0);
    glUseProgram(0);
    glEnable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

// draws a 256x192 raw 0xAARRGGBB texture (px) or sub-rect as a quad; RB-swap, sharp-bilinear filtering & optional alpha/holes run on the GPU
static void vgl_blit_sub(GLuint *tex, const uint32_t *px, int upload,
                         float x0, float y0, float w, float h,
                         float u0, float v0, float u1, float v1,
                         int use_alpha, int use_sharp, float alpha,
                         const float *hole0, const float *hole1) {
    const int has_holes = use_alpha && ((hole0 && hole0[0] < hole0[2]) || (hole1 && hole1[0] < hole1[2]));
    GLuint prog = use_alpha ? (has_holes ? g_2d_prog_key : g_2d_prog_key_nohole) : g_2d_prog_opaque;
    if (!prog) return;
    const GLint filt = use_sharp ? GL_LINEAR : GL_NEAREST;
    if (!*tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 192, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    } else {
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
        if (upload) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    const float nx0 = (x0 / 960.0f) * 2.0f - 1.0f;
    const float nx1 = ((x0 + w) / 960.0f) * 2.0f - 1.0f;
    const float ny0 = 1.0f - (y0 / 544.0f) * 2.0f;
    const float ny1 = 1.0f - ((y0 + h) / 544.0f) * 2.0f;
    static float vtx[8];
    static float uv[8];
    vtx[0] = nx0; vtx[1] = ny0;  uv[0] = u0; uv[1] = v0;
    vtx[2] = nx1; vtx[3] = ny0;  uv[2] = u1; uv[3] = v0;
    vtx[4] = nx0; vtx[5] = ny1;  uv[4] = u0; uv[5] = v1;
    vtx[6] = nx1; vtx[7] = ny1;  uv[6] = u1; uv[7] = v1;

    float sx = 1.0f, sy = 1.0f;
    if (use_sharp) {
        const float src_w = (u1 - u0) * 256.0f;
        const float src_h = (v1 - v0) * 192.0f;
        const float raw_sx = src_w > 0.0f ? (w / src_w) : 1.0f;
        const float raw_sy = src_h > 0.0f ? (h / src_h) : 1.0f;
        sx = raw_sx > 1.0f ? (raw_sx * 2.2f) : 1.0f;
        sy = raw_sy > 1.0f ? (raw_sy * 2.2f) : 1.0f;
    }
    float cmin_u = u0 + 0.5f / 256.0f;
    float cmax_u = u1 - 0.5f / 256.0f;
    float cmin_v = v0 + 0.5f / 192.0f;
    float cmax_v = v1 - 0.5f / 192.0f;
    if (cmin_u > cmax_u) { float m = 0.5f * (cmin_u + cmax_u); cmin_u = cmax_u = m; }
    if (cmin_v > cmax_v) { float m = 0.5f * (cmin_v + cmax_v); cmin_v = cmax_v = m; }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog);
    if (use_alpha) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        if (has_holes) {
            static const float kNoHole[4] = { 0.0f, 0.0f, -1.0f, -1.0f };
            if (g_2d_key_u_sa >= 0) glUniform4f(g_2d_key_u_sa, sx, sy, alpha, 0.0f);
            if (g_2d_key_u_clamp >= 0) glUniform4f(g_2d_key_u_clamp, cmin_u, cmin_v, cmax_u, cmax_v);
            const float *h0 = hole0 ? hole0 : kNoHole;
            const float *h1 = hole1 ? hole1 : kNoHole;
            if (g_2d_key_u_h0 >= 0) glUniform4f(g_2d_key_u_h0, h0[0], h0[1], h0[2], h0[3]);
            if (g_2d_key_u_h1 >= 0) glUniform4f(g_2d_key_u_h1, h1[0], h1[1], h1[2], h1[3]);
        } else {
            if (g_2d_knh_u_sa >= 0) glUniform4f(g_2d_knh_u_sa, sx, sy, alpha, 0.0f);
            if (g_2d_knh_u_clamp >= 0) glUniform4f(g_2d_knh_u_clamp, cmin_u, cmin_v, cmax_u, cmax_v);
        }
    } else {
        if (alpha < 0.999f) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        } else {
            glDisable(GL_BLEND);
        }
        if (g_2d_op_u_sa >= 0) glUniform4f(g_2d_op_u_sa, sx, sy, alpha, 0.0f);
        if (g_2d_op_u_clamp >= 0) glUniform4f(g_2d_op_u_clamp, cmin_u, cmin_v, cmax_u, cmax_v);
    }
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vtx);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(0);
    glUseProgram(0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

static void vgl_blit_ex(GLuint *tex, const uint32_t *px, int upload, float x0, float y0, float w, float h, int use_alpha, int use_sharp, float alpha) {
    vgl_blit_sub(tex, px, upload, x0, y0, w, h, 0.0f, 0.0f, 1.0f, 1.0f, use_alpha, use_sharp, alpha, NULL, NULL);
}

static void vgl_blit(GLuint *tex, const uint32_t *px, int upload, float x0, float y0, float w, float h, int use_alpha) {
    vgl_blit_sub(tex, px, upload, x0, y0, w, h, 0.0f, 0.0f, 1.0f, 1.0f, use_alpha, 1, 1.0f, NULL, NULL);
}

#define VITA_SCREEN_W      960
#define VITA_SCREEN_H      544

typedef struct {
    float x, y, w, h;
} VitaRect;

typedef struct {
    VitaRect main_r;
    VitaRect sub_r;
    VitaRect touch_r;
    int show_sub;
    int sub_behind_3d;
    int dim_bg;
    int inv_overlay;
    int sub_nearest;
    int side_by_side;
    int skip_top2d;
} VitaLayout;

static int vita_is_dual_scene(uint8_t scene_id) {
    (void)scene_id;
    return 0;
}

static void vita_compute_layout(VitaDisplayMode mode, int main_screen, int sub_screen, int has_3d,
                                const VitaGameState *gs, int manual_peek, VitaLayout *out) {
    memset(out, 0, sizeof(*out));
    const VitaRect full_43 = { (float)VITA_HUD_X, 0.0f, (float)VITA_HUD_W, (float)VITA_SCREEN_H };
    out->main_r = full_43;
    out->touch_r = full_43;

    if (mode == VITA_DISP_SIDE_BY_SIDE) {
        const VitaRect left_r = { 0.0f, 92.0f, 480.0f, 360.0f };
        const VitaRect right_r = { 480.0f, 92.0f, 480.0f, 360.0f };
        out->main_r = (main_screen == 0) ? left_r : right_r;
        out->sub_r = (sub_screen == 0) ? left_r : right_r;
        out->touch_r = right_r;
        out->show_sub = 1;
        out->side_by_side = 1;
        out->skip_top2d = 0;
        return;
    }

    if (mode == VITA_DISP_SINGLE_PIP) {
        if (sub_screen == 1) {
            out->sub_r = (VitaRect){ (float)(VITA_SCREEN_W - 256), (float)(VITA_SCREEN_H - 192), 256.0f, 192.0f };
            out->touch_r = out->sub_r;
            out->show_sub = 1;
            out->sub_nearest = 1;
            out->skip_top2d = 0;
        } else {
            if (gs && gs->scene_id == 0x2c) {
                out->sub_r = (VitaRect){ 12.0f, 12.0f, 224.0f, 168.0f };
                out->show_sub = 1;
                out->sub_nearest = 0;
                out->skip_top2d = 0;
            } else {
                out->sub_r = (VitaRect){ (float)(VITA_SCREEN_W - 208), 8.0f, 200.0f, 150.0f };
                out->show_sub = manual_peek ? 1 : 0;
                out->skip_top2d = manual_peek ? 0 : 1;
            }
        }
        return;
    }

    // VITA_DISP_SINGLE_512 / VITA_DISP_SINGLE_724
    if (sub_screen == 1) {
        if (vita_port_get_sub_peek_hide()) {
            out->show_sub = 0;
            out->dim_bg = 0;
            out->inv_overlay = 0;
            out->skip_top2d = 0;
            out->touch_r = full_43;
            return;
        }
        if (mode == VITA_DISP_SINGLE_512) {
            // Centered 4:3 overlay (600x450, ~17% larger than 512x384)
            out->sub_r = (VitaRect){ 180.0f, 47.0f, 600.0f, 450.0f };
            out->sub_nearest = 0;
        } else {
            out->sub_r = full_43;
            out->sub_nearest = 0;
        }
        out->touch_r = out->sub_r;
        out->show_sub = 1;
        out->dim_bg = 1;
        out->inv_overlay = 1;
        out->skip_top2d = 0;
        return;
    }

    if (gs && gs->scene_id == 0x2c) {
        // Title screen: full-size main screen with small subtle sky/logo screen in top-left corner
        out->sub_r = (VitaRect){ 12.0f, 12.0f, 224.0f, 168.0f };
        out->show_sub = 1;
        out->sub_nearest = 0;
        out->skip_top2d = 0;
        return;
    }

    if (gs && vita_is_dual_scene(gs->scene_id)) {
        out->sub_r = (VitaRect){ (float)(VITA_SCREEN_W - 256), 8.0f, 248.0f, 186.0f };
        out->show_sub = 1;
        out->skip_top2d = 0;
        return;
    }

    // Gameplay (outdoors / indoors): 100% single-screen by default; reveal sky behind 3D on outdoor look-up or sky lock
    const int sky_look = (gs && gs->is_outdoor && gs->cam_pitch_offset < -0x0180);
    if (gs && gs->is_outdoor && (sky_look || manual_peek)) {
        out->show_sub = 1;
        out->skip_top2d = 0;
        if (has_3d) {
            float t = 0.0f;
            if (gs->cam_pitch_offset < 0) {
                t = (float)(-gs->cam_pitch_offset) / 5120.0f;
                if (t > 1.0f) t = 1.0f;
            } else if (manual_peek) {
                t = 0.65f;
            }
            const float shift = 120.0f * (1.0f - t);
            out->sub_behind_3d = 1;
            out->sub_r = (VitaRect){ 0.0f, -shift, (float)VITA_SCREEN_W, 330.0f + shift };
        } else {
            out->sub_r = (VitaRect){ (float)(VITA_SCREEN_W - 256), 8.0f, 248.0f, 186.0f };
        }
    } else {
        out->show_sub = 0;
        out->skip_top2d = 1;
    }
}

static void vita_calc_fade(uint32_t mb, uint32_t bldcnt, uint32_t bldy,
                           int require_all_planes, uint32_t *out_mode, uint32_t *out_f) {
    uint32_t mm = (mb >> 14) & 3u;
    uint32_t mf = mb & 0x1fu;
    if (mf > 16u) mf = 16u;
    if (mm != 1u && mm != 2u) { mm = 0u; mf = 0u; }

    uint32_t bm = (bldcnt >> 6) & 3u;
    uint32_t bf = bldy & 0x1fu;
    if (bf > 16u) bf = 16u;
    const int planes_ok = require_all_planes ? ((bldcnt & 0x3fu) == 0x3fu) : ((bldcnt & 0x01u) != 0u);
    if (planes_ok && (bm == 2u || bm == 3u) && bf > 0u) {
        uint32_t mapped = (bm == 2u) ? 1u : 2u;
        if (mm == 0u || bf > mf) {
            mm = mapped;
            mf = bf;
        }
    }
    *out_mode = mm;
    *out_f = mf;
}

typedef struct {
    int has_3d;
    int main_screen;
    int sub_screen;
    VitaDisplayMode layout_mode;
    VitaLayout layout;
    uint32_t mb;
    uint32_t dispcnt_a;
    uint32_t bldcnt_a;
    uint32_t bldy_a;
    uint32_t dispcnt_b;
    uint32_t mb_b;
    uint32_t bldcnt_b;
    uint32_t bldy_b;
    uint8_t scene_id;
    uint8_t camera_mode;
    int iris_progress;
    VitaHudRect hud_clock;
    VitaHudRect hud_wallet;
    float sub_u0, sub_v0, sub_u1, sub_v1;
    uint32_t main_gen;
    uint32_t sub_gen;
    const uint32_t *main_px;
    const uint32_t *sub_px;
} VitaRenderJob;

static SceUID g_render_thread = -1;
static SceUID g_render_sem_start = -1;
static SceUID g_render_sem_done = -1;
static volatile int g_render_running = 0;
static volatile int g_render_in_flight = 0;
static VitaRenderJob g_render_job;
#ifdef ACWW_VITA_PERF_LOG
static uint64_t g_render_acc_3d_ns = 0;
static uint64_t g_render_acc_blit_ns = 0;
static uint64_t g_render_acc_swap_ns = 0;
#endif

void vita_render_wait(void) {
    if (!g_render_in_flight) return;
    sceKernelWaitSema(g_render_sem_done, 1, NULL);
    g_render_in_flight = 0;
}

static int vita_render_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    g_vgl_active = gpu3d_vitagl_init();
    if (g_vgl_active) vgl_2d_init();
    sceKernelSignalSema(g_render_sem_done, 1);

    static int s_prev_skip_top2d = 0;
    static int s_inv_fade_frames = 0;
    static int s_boot_has_frame = 0;
    static int s_boot_frames = 0;
    static int s_in_black_fade = 0;
    static int s_iris_active = 0;
    static float s_iris_cur = 0.0f;
    static int s_prev_inv_overlay = 0;
    static int s_inv_close_frames = 0;
    static VitaRect s_inv_last_rect = { 180.0f, 47.0f, 600.0f, 450.0f };
    static int s_inv_has_tex = 0;
    while (sceKernelWaitSema(g_render_sem_start, 1, NULL) >= 0) {
        if (!__atomic_load_n(&g_render_running, __ATOMIC_ACQUIRE)) break;
        const VitaRenderJob job = g_render_job;
        const VitaLayout *lay = &job.layout;

        {
            extern volatile int g_vita_skip_top2d;
            g_vita_skip_top2d = lay->skip_top2d ? 1 : 0;
            if (s_prev_skip_top2d && !lay->skip_top2d) {
                g_ovl_last_key = ~0u;
            }
            s_prev_skip_top2d = lay->skip_top2d ? 1 : 0;
        }

#ifdef ACWW_VITA_PERF_LOG
        uint64_t t0 = host_plat_time_ns();
#endif
        uint32_t eff_mode = 0u, eff_f = 0u;
        uint32_t brd_mode = 0u, brd_f = 0u;
        uint32_t sub_mode = 0u, sub_f = 0u;
        vita_calc_fade(job.mb, job.bldcnt_a, job.bldy_a, 1, &eff_mode, &eff_f);
        vita_calc_fade(job.mb, job.bldcnt_a, job.bldy_a, 0, &brd_mode, &brd_f);
        vita_calc_fade(job.mb_b, job.bldcnt_b, job.bldy_b, 1, &sub_mode, &sub_f);
        const int disp_off = (((job.dispcnt_a >> 16) & 3u) == 0u) || ((job.dispcnt_a & 0x80u) != 0u);
        const int disp_off_b = (((job.dispcnt_b >> 16) & 1u) == 0u) || ((job.dispcnt_b & 0x80u) != 0u);
        const int sub_black = disp_off_b || (sub_mode == 2u && sub_f == 16u);
        const int sub_white = disp_off_b || (sub_mode == 1u && sub_f == 16u);
        if (!s_boot_has_frame) {
            s_boot_frames++;
            if (s_boot_frames > 180) {
                s_boot_has_frame = 1;
            } else {
                int boot_blank = 0;
                if (eff_mode == 1u && eff_f == 16u) {
                    boot_blank = 1;
                } else if (!job.has_3d && job.main_px) {
                    boot_blank = 1;
                    for (int i = 0; i < 256 * 192; i += 61) {
                        uint32_t rgb = job.main_px[i] & 0x00ffffffu;
                        if (rgb != 0x00ffffffu && rgb != 0x000000u) {
                            boot_blank = 0;
                            break;
                        }
                    }
                }
                if (boot_blank) {
                    s_inv_close_frames = 0;
                    s_prev_inv_overlay = 0;
                    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
#ifdef ACWW_VITA_PERF_LOG
                    uint64_t t1 = host_plat_time_ns();
#endif
                    vita_menu_render();
#ifdef ACWW_VITA_PERF_LOG
                    uint64_t t2 = host_plat_time_ns();
#endif
                    gpu3d_vitagl_swap();
#ifdef ACWW_VITA_PERF_LOG
                    uint64_t t3 = host_plat_time_ns();
                    __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
                    __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
                    __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
#endif
                    sceKernelSignalSema(g_render_sem_done, 1);
                    continue;
                }
                s_boot_has_frame = 1;
            }
        }
        if (!lay->side_by_side && (!lay->inv_overlay || sub_black) &&
            ((eff_mode == 2u && eff_f == 16u) || job.iris_progress >= 4096)) {
            s_in_black_fade = 1;
        }
        if (!lay->side_by_side && (!lay->inv_overlay || sub_black) && s_in_black_fade && disp_off) {
            s_inv_close_frames = 0;
            s_prev_inv_overlay = 0;
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t1 = host_plat_time_ns();
#endif
            vita_menu_render();
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t2 = host_plat_time_ns();
#endif
            gpu3d_vitagl_swap();
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t3 = host_plat_time_ns();
            __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
#endif
            sceKernelSignalSema(g_render_sem_done, 1);
            continue;
        }
        if (!disp_off && !(eff_mode == 2u && eff_f == 16u) && !(job.iris_progress >= 4096)) {
            s_in_black_fade = 0;
        }
        if (!lay->side_by_side &&
            ((eff_mode == 2u && eff_f == 16u && (!lay->inv_overlay || sub_black)) ||
             (eff_mode == 1u && eff_f == 16u && (!lay->inv_overlay || sub_white)))) {
            s_inv_close_frames = 0;
            s_prev_inv_overlay = 0;
            const float c = eff_mode == 1u ? 1.0f : 0.0f;
            glClearColor(c, c, c, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t1 = host_plat_time_ns();
#endif
            vita_menu_render();
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t2 = host_plat_time_ns();
#endif
            gpu3d_vitagl_swap();
#ifdef ACWW_VITA_PERF_LOG
            uint64_t t3 = host_plat_time_ns();
            __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
#endif
            sceKernelSignalSema(g_render_sem_done, 1);
            continue;
        }
        if (lay->sub_behind_3d && job.sub_px) {
            static const int kSampleX[5] = { 16, 64, 128, 192, 240 };
            uint32_t spx[5];
            uint32_t slum[5];
            for (int si = 0; si < 5; si++) {
                uint32_t px = job.sub_px[191 * 256 + kSampleX[si]];
                spx[si] = px;
                slum[si] = ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu) + (px & 0xffu);
            }
            for (int si = 1; si < 5; si++) {
                uint32_t kp = spx[si], kl = slum[si];
                int sj = si - 1;
                while (sj >= 0 && slum[sj] > kl) {
                    spx[sj + 1] = spx[sj];
                    slum[sj + 1] = slum[sj];
                    sj--;
                }
                spx[sj + 1] = kp;
                slum[sj + 1] = kl;
            }
            const uint32_t hpx = spx[2];
            glClearColor((float)((hpx >> 16) & 0xffu) * (1.0f / 255.0f),
                         (float)((hpx >> 8) & 0xffu) * (1.0f / 255.0f),
                         (float)(hpx & 0xffu) * (1.0f / 255.0f), 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            const uint32_t sub_key = (job.sub_gen << 1) | 0u;
            int sub_upload = 0;
            if (!g_overlay_tex[g_ovl_tex_idx] || sub_key != g_ovl_last_key) {
                if (g_overlay_tex[g_ovl_tex_idx]) g_ovl_tex_idx = (g_ovl_tex_idx + 1) % VGL_TEX_RING;
                g_ovl_last_key = sub_key;
                sub_upload = 1;
            }
            vgl_blit_fast(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                          lay->sub_r.x, lay->sub_r.y, lay->sub_r.w, lay->sub_r.h, 1, 1.0f);
            if (job.has_3d) {
                gpu3d_vitagl_draw_ex(1);
            }
        } else if (lay->side_by_side) {
            glClearColor(0.f, 0.f, 0.f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            if (job.has_3d) {
                const GLint sx = (GLint)lay->main_r.x;
                const GLint sy = (GLint)(VITA_SCREEN_H - (lay->main_r.y + lay->main_r.h));
                const GLsizei sw = (GLsizei)lay->main_r.w;
                const GLsizei sh = (GLsizei)lay->main_r.h;
                glViewport(sx, sy, sw, sh);
                glEnable(GL_SCISSOR_TEST);
                glScissor(sx, sy, sw, sh);
                gpu3d_vitagl_draw_ex(0);
                glDisable(GL_SCISSOR_TEST);
                glViewport(0, 0, VITA_SCREEN_W, VITA_SCREEN_H);
            }
        } else {
            if (job.has_3d) {
                gpu3d_vitagl_draw();  // clears + draws the 16:9 3D polygon list at 960x544
            } else {
                glClearColor(0.f, 0.f, 0.f, 1.f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            }
        }
#ifdef ACWW_VITA_PERF_LOG
        uint64_t t1 = host_plat_time_ns();
#endif

        // 2D layers: Engine A (main_screen) + optional dim + Engine B (sub_screen)
        const uint32_t c0 = job.main_px[0];
        const uint32_t c1 = job.main_px[255];
        const uint32_t c2 = job.main_px[191 * 256];
        const uint32_t c3 = job.main_px[191 * 256 + 255];
        const int full_2d_cover = !job.has_3d || (((c0 & c1 & c2 & c3) >> 24) == 0xffu);
        const int is_title_or_demo = (job.scene_id >= 0x2au) ||
                                     (job.camera_mode == 7u || job.camera_mode == 8u || job.camera_mode == 9u);
        const int use_hud_anchor = !lay->side_by_side && !lay->inv_overlay && job.has_3d &&
                                   !full_2d_cover && job.main_screen == 1 &&
                                   job.iris_progress < 0 &&
                                   !((eff_mode == 1u || eff_mode == 2u) && eff_f > 0u) &&
                                   !is_title_or_demo;
        typedef struct {
            uint32_t key;
            uint8_t valid;
            uint8_t use_holes;
            uint8_t has_px;
            uint16_t h0[4];
            uint16_t h1[4];
            int16_t x0, y0, x1, y1;
        } Main2dBboxCache;
        static Main2dBboxCache s_main_bbox = { 0 };
        const uint32_t main_key = (job.main_gen << 1) | (uint32_t)(job.main_screen & 1);
        int main_upload = (!g_top_tex[g_top_tex_idx] || main_key != g_top_last_key);
        VitaHudRect u_rect[2] = { { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 } };
        if (use_hud_anchor) {
            const VitaHudRect src_rect[2] = { job.hud_clock, job.hud_wallet };
            for (int hi = 0; hi < 2; hi++) {
                const VitaHudRect *hr = &src_rect[hi];
                if (!hr->active || hr->x1 <= hr->x0 || hr->y1 <= hr->y0 || (hr->x1 - hr->x0) > 160) continue;
                int minX = (int)hr->x0 - 2;
                int minY = (int)hr->y0 - 2;
                int maxX = (int)hr->x1 + 2;
                int maxY = (int)hr->y1 + 2;
                if (minX < 0) minX = 0;
                if (minY < 0) minY = 0;
                if (maxX > 256) maxX = 256;
                if (maxY > 192) maxY = 192;
                if (minX < maxX && minY < maxY) {
                    u_rect[hi].active = 1;
                    u_rect[hi].x0 = (uint16_t)minX;
                    u_rect[hi].y0 = (uint16_t)minY;
                    u_rect[hi].x1 = (uint16_t)maxX;
                    u_rect[hi].y1 = (uint16_t)maxY;
                }
            }
            const uint16_t hb0[4] = { u_rect[0].active ? u_rect[0].x0 : 0, u_rect[0].active ? u_rect[0].y0 : 0,
                                      u_rect[0].active ? u_rect[0].x1 : 0, u_rect[0].active ? u_rect[0].y1 : 0 };
            const uint16_t hb1[4] = { u_rect[1].active ? u_rect[1].x0 : 0, u_rect[1].active ? u_rect[1].y0 : 0,
                                      u_rect[1].active ? u_rect[1].x1 : 0, u_rect[1].active ? u_rect[1].y1 : 0 };
            if (!s_main_bbox.valid || s_main_bbox.key != main_key || s_main_bbox.use_holes != 1 ||
                memcmp(s_main_bbox.h0, hb0, sizeof(hb0)) != 0 || memcmp(s_main_bbox.h1, hb1, sizeof(hb1)) != 0) {
                int bx0 = 256, by0 = 192, bx1 = -1, by1 = -1;
                for (int y = 0; y < 192; y++) {
                    const uint32_t *row = job.main_px + y * 256;
                    uint32_t row_or = 0;
                    for (int x = 0; x < 256; x += 4) {
                        row_or |= (row[x] | row[x + 1] | row[x + 2] | row[x + 3]);
                    }
                    if ((row_or & 0xff000000u) == 0u) continue;
                    const int in_h0y = (u_rect[0].active && y >= (int)u_rect[0].y0 && y < (int)u_rect[0].y1);
                    const int in_h1y = (u_rect[1].active && y >= (int)u_rect[1].y0 && y < (int)u_rect[1].y1);
                    for (int x = 0; x < 256; x++) {
                        if ((row[x] & 0xff000000u) == 0u) continue;
                        if (in_h0y && x >= (int)u_rect[0].x0 && x < (int)u_rect[0].x1) continue;
                        if (in_h1y && x >= (int)u_rect[1].x0 && x < (int)u_rect[1].x1) continue;
                        if (x < bx0) bx0 = x;
                        if (x + 1 > bx1) bx1 = x + 1;
                        if (y < by0) by0 = y;
                        if (y + 1 > by1) by1 = y + 1;
                    }
                }
                s_main_bbox.key = main_key;
                s_main_bbox.valid = 1;
                s_main_bbox.use_holes = 1;
                memcpy(s_main_bbox.h0, hb0, sizeof(hb0));
                memcpy(s_main_bbox.h1, hb1, sizeof(hb1));
                if (bx1 > bx0 && by1 > by0) {
                    if (bx0 > 0) bx0--;
                    if (by0 > 0) by0--;
                    if (bx1 < 256) bx1++;
                    if (by1 < 192) by1++;
                    s_main_bbox.has_px = 1;
                    s_main_bbox.x0 = (int16_t)bx0;
                    s_main_bbox.y0 = (int16_t)by0;
                    s_main_bbox.x1 = (int16_t)bx1;
                    s_main_bbox.y1 = (int16_t)by1;
                } else {
                    s_main_bbox.has_px = 0;
                }
            }
            const int has_any_draw = s_main_bbox.has_px || u_rect[0].active || u_rect[1].active;
            int pending_upload = 0;
            if (has_any_draw) {
                if (main_upload) {
                    if (g_top_tex[g_top_tex_idx]) g_top_tex_idx = (g_top_tex_idx + 1) % VGL_TEX_RING;
                    g_top_last_key = main_key;
                    pending_upload = 1;
                }
                const float h0[4] = {
                    u_rect[0].active ? (float)u_rect[0].x0 : 0.0f,
                    u_rect[0].active ? (float)u_rect[0].y0 : 0.0f,
                    u_rect[0].active ? (float)u_rect[0].x1 : -1.0f,
                    u_rect[0].active ? (float)u_rect[0].y1 : -1.0f
                };
                const float h1[4] = {
                    u_rect[1].active ? (float)u_rect[1].x0 : 0.0f,
                    u_rect[1].active ? (float)u_rect[1].y0 : 0.0f,
                    u_rect[1].active ? (float)u_rect[1].x1 : -1.0f,
                    u_rect[1].active ? (float)u_rect[1].y1 : -1.0f
                };
                const float sx = lay->main_r.w / 256.0f;
                const float sy = lay->main_r.h / 192.0f;
                if (s_main_bbox.has_px) {
                    vgl_blit_sub(&g_top_tex[g_top_tex_idx], job.main_px, pending_upload,
                                 lay->main_r.x + (float)s_main_bbox.x0 * sx,
                                 lay->main_r.y + (float)s_main_bbox.y0 * sy,
                                 (float)(s_main_bbox.x1 - s_main_bbox.x0) * sx,
                                 (float)(s_main_bbox.y1 - s_main_bbox.y0) * sy,
                                 (float)s_main_bbox.x0 / 256.0f, (float)s_main_bbox.y0 / 192.0f,
                                 (float)s_main_bbox.x1 / 256.0f, (float)s_main_bbox.y1 / 192.0f,
                                 1, 1, 1.0f, h0, h1);
                    pending_upload = 0;
                }
                for (int hi = 0; hi < 2; hi++) {
                    const VitaHudRect *r = &u_rect[hi];
                    if (!r->active || r->x1 <= r->x0 || r->y1 <= r->y0) continue;
                    const float anchor_dx = ((int)r->x0 + (int)r->x1 < 256) ? -108.0f : 108.0f;
                    vgl_blit_sub(&g_top_tex[g_top_tex_idx], job.main_px, pending_upload,
                                 lay->main_r.x + anchor_dx + (float)r->x0 * sx,
                                 lay->main_r.y + (float)r->y0 * sy,
                                 (float)(r->x1 - r->x0) * sx,
                                 (float)(r->y1 - r->y0) * sy,
                                 (float)r->x0 / 256.0f, (float)r->y0 / 192.0f,
                                 (float)r->x1 / 256.0f, (float)r->y1 / 192.0f,
                                 1, 1, 1.0f, NULL, NULL);
                    pending_upload = 0;
                }
            }
        } else if (job.has_3d && !full_2d_cover && !is_title_or_demo) {
            if (!s_main_bbox.valid || s_main_bbox.key != main_key || s_main_bbox.use_holes != 0) {
                int bx0 = 256, by0 = 192, bx1 = -1, by1 = -1;
                for (int y = 0; y < 192; y++) {
                    const uint32_t *row = job.main_px + y * 256;
                    uint32_t row_or = 0;
                    for (int x = 0; x < 256; x += 4) {
                        row_or |= (row[x] | row[x + 1] | row[x + 2] | row[x + 3]);
                    }
                    if ((row_or & 0xff000000u) == 0u) continue;
                    for (int x = 0; x < 256; x++) {
                        if ((row[x] & 0xff000000u) == 0u) continue;
                        if (x < bx0) bx0 = x;
                        if (x + 1 > bx1) bx1 = x + 1;
                        if (y < by0) by0 = y;
                        if (y + 1 > by1) by1 = y + 1;
                    }
                }
                s_main_bbox.key = main_key;
                s_main_bbox.valid = 1;
                s_main_bbox.use_holes = 0;
                memset(s_main_bbox.h0, 0, sizeof(s_main_bbox.h0));
                memset(s_main_bbox.h1, 0, sizeof(s_main_bbox.h1));
                if (bx1 > bx0 && by1 > by0) {
                    if (bx0 > 0) bx0--;
                    if (by0 > 0) by0--;
                    if (bx1 < 256) bx1++;
                    if (by1 < 192) by1++;
                    s_main_bbox.has_px = 1;
                    s_main_bbox.x0 = (int16_t)bx0;
                    s_main_bbox.y0 = (int16_t)by0;
                    s_main_bbox.x1 = (int16_t)bx1;
                    s_main_bbox.y1 = (int16_t)by1;
                } else {
                    s_main_bbox.has_px = 0;
                }
            }
            if (s_main_bbox.has_px) {
                if (main_upload) {
                    if (g_top_tex[g_top_tex_idx]) g_top_tex_idx = (g_top_tex_idx + 1) % VGL_TEX_RING;
                    g_top_last_key = main_key;
                }
                const float sx = lay->main_r.w / 256.0f;
                const float sy = lay->main_r.h / 192.0f;
                vgl_blit_sub(&g_top_tex[g_top_tex_idx], job.main_px, main_upload,
                             lay->main_r.x + (float)s_main_bbox.x0 * sx,
                             lay->main_r.y + (float)s_main_bbox.y0 * sy,
                             (float)(s_main_bbox.x1 - s_main_bbox.x0) * sx,
                             (float)(s_main_bbox.y1 - s_main_bbox.y0) * sy,
                             (float)s_main_bbox.x0 / 256.0f, (float)s_main_bbox.y0 / 192.0f,
                             (float)s_main_bbox.x1 / 256.0f, (float)s_main_bbox.y1 / 192.0f,
                             1, 1, 1.0f, NULL, NULL);
            }
        } else {
            s_main_bbox.valid = 0;
            if (main_upload) {
                if (g_top_tex[g_top_tex_idx]) g_top_tex_idx = (g_top_tex_idx + 1) % VGL_TEX_RING;
                g_top_last_key = main_key;
            }
            vgl_blit(&g_top_tex[g_top_tex_idx], job.main_px, main_upload,
                     lay->main_r.x, lay->main_r.y, lay->main_r.w, lay->main_r.h, job.has_3d ? 1 : 0);
        }

        const int can_inv_close = !lay->side_by_side && !lay->inv_overlay && !lay->show_sub &&
                                  s_inv_has_tex && g_overlay_tex[g_ovl_tex_idx] &&
                                  !disp_off && !disp_off_b && !s_in_black_fade &&
                                  job.iris_progress < 0 &&
                                  !(eff_mode == 2u && eff_f >= 8u) &&
                                  !(sub_mode == 2u && sub_f >= 8u) &&
                                  !((eff_mode == 1u || eff_mode == 2u) && eff_f == 16u);
        if (lay->inv_overlay) {
            s_inv_close_frames = 0;
        } else if (s_prev_inv_overlay && can_inv_close) {
            s_inv_close_frames = 6;
        } else if (!can_inv_close) {
            s_inv_close_frames = 0;
        }

        if (!lay->side_by_side && !lay->inv_overlay && s_inv_close_frames == 0) {
            if (full_2d_cover && !lay->sub_behind_3d) {
                const float r = (float)((c0 >> 16) & 0xffu) * (1.0f / 255.0f);
                const float g = (float)((c0 >> 8) & 0xffu) * (1.0f / 255.0f);
                const float b = (float)(c0 & 0xffu) * (1.0f / 255.0f);
                vgl_fill_rect(0.0f, 0.0f, (float)VITA_HUD_X, (float)VITA_SCREEN_H, r, g, b, 1.0f);
                vgl_fill_rect((float)(VITA_HUD_X + VITA_HUD_W), 0.0f,
                              (float)(VITA_SCREEN_W - VITA_HUD_X - VITA_HUD_W), (float)VITA_SCREEN_H, r, g, b, 1.0f);
            } else {
                if ((brd_mode == 1u || brd_mode == 2u) && brd_f > 0u) {
                    const float c = brd_mode == 1u ? 1.0f : 0.0f;
                    const float a = (float)brd_f * (1.0f / 16.0f);
                    vgl_fill_rect(0.0f, 0.0f, (float)VITA_HUD_X, (float)VITA_SCREEN_H, c, c, c, a);
                    vgl_fill_rect((float)(VITA_HUD_X + VITA_HUD_W), 0.0f,
                                  (float)(VITA_SCREEN_W - VITA_HUD_X - VITA_HUD_W), (float)VITA_SCREEN_H, c, c, c, a);
                }
            }
        }

        int draw_sub = 1;
        uint32_t sub_key = 0;
        const int inv_hidden_fade = lay->inv_overlay && (disp_off_b || (sub_mode == 2u && sub_f >= 14u));
        if (lay->show_sub && !lay->sub_behind_3d && job.sub_px && !inv_hidden_fade) {
            sub_key = (job.sub_gen << 1) | (uint32_t)(job.sub_screen & 1);
            if ((job.sub_screen == 0 && job.layout_mode == VITA_DISP_SINGLE_PIP) || lay->inv_overlay) {
                if (sub_key != g_sub_vis_key) {
                    int vis = 0;
                    for (int i = 0; i < 256 * 192; i += 17) {
                        if ((job.sub_px[i] & 0x00ffffffu) != 0u) { vis = 1; break; }
                    }
                    g_sub_vis_val = vis;
                    g_sub_vis_key = sub_key;
                }
                draw_sub = g_sub_vis_val;
            }
        } else {
            draw_sub = 0;
        }

        if (lay->inv_overlay && !inv_hidden_fade) {
            if (s_inv_fade_frames < 8) s_inv_fade_frames++;
        } else {
            s_inv_fade_frames = 0;
        }
        float inv_e = 1.0f;
        float inv_yoff = 0.0f;
        if (lay->inv_overlay && !inv_hidden_fade) {
            const float t = (float)s_inv_fade_frames * (1.0f / 8.0f);
            const float inv = 1.0f - t;
            inv_e = 1.0f - inv * inv * inv;
            inv_yoff = 36.0f * (1.0f - inv_e);
        }

        if (lay->dim_bg && !inv_hidden_fade) {
            vgl_fill_rect(0.0f, 0.0f, (float)VITA_SCREEN_W, (float)VITA_SCREEN_H, 0.0f, 0.0f, 0.0f, 0.58f * inv_e);
        }

        if (lay->show_sub && !lay->sub_behind_3d && job.sub_px && draw_sub) {
            const float sy_off = lay->inv_overlay ? inv_yoff : 0.0f;
            if (lay->inv_overlay && lay->sub_r.w < (float)VITA_HUD_W) {
                vgl_fill_rect(lay->sub_r.x - 6.0f, lay->sub_r.y + sy_off - 6.0f, lay->sub_r.w + 12.0f, lay->sub_r.h + 12.0f,
                              0.0f, 0.0f, 0.0f, 0.35f * inv_e);
                vgl_fill_rect(lay->sub_r.x - 2.0f, lay->sub_r.y + sy_off - 2.0f, lay->sub_r.w + 4.0f, lay->sub_r.h + 4.0f,
                              0.88f, 0.86f, 0.80f, 0.80f * inv_e);
            }
            int sub_upload = 0;
            if (!g_overlay_tex[g_ovl_tex_idx] || sub_key != g_ovl_last_key) {
                if (g_overlay_tex[g_ovl_tex_idx]) g_ovl_tex_idx = (g_ovl_tex_idx + 1) % VGL_TEX_RING;
                g_ovl_last_key = sub_key;
                sub_upload = 1;
            }
            if (lay->inv_overlay) {
                s_inv_last_rect = lay->sub_r;
                s_inv_has_tex = 1;
            }
            const int sub_zoomed = (job.sub_u0 > 0.0001f || job.sub_v0 > 0.0001f ||
                                    job.sub_u1 < 0.9999f || job.sub_v1 < 0.9999f);
            if (sub_zoomed) {
                vgl_blit_sub(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                             lay->sub_r.x, lay->sub_r.y + sy_off, lay->sub_r.w, lay->sub_r.h,
                             job.sub_u0, job.sub_v0, job.sub_u1, job.sub_v1,
                             0, lay->sub_nearest ? 0 : 1, inv_e, NULL, NULL);
            } else if (lay->sub_nearest) {
                vgl_blit_fast(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                              lay->sub_r.x, lay->sub_r.y + sy_off, lay->sub_r.w, lay->sub_r.h, 0, inv_e);
            } else if (job.sub_screen == 0 && job.scene_id == 0x2c) {
                const float title_a = (eff_mode == 2u && eff_f > 0u) ? (1.0f - (float)eff_f * (1.0f / 16.0f)) : 1.0f;
                vgl_blit_fast(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                              lay->sub_r.x, lay->sub_r.y + sy_off, lay->sub_r.w, lay->sub_r.h, 1, inv_e * title_a);
            } else {
                vgl_blit_ex(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                            lay->sub_r.x, lay->sub_r.y + sy_off, lay->sub_r.w, lay->sub_r.h, 0,
                            1, inv_e);
            }
        } else if (s_inv_close_frames > 0) {
            const float t = (float)s_inv_close_frames * (1.0f / 6.0f);
            const float ce = t * t;
            const float cy_off = 36.0f * (1.0f - ce);
            vgl_fill_rect(0.0f, 0.0f, (float)VITA_SCREEN_W, (float)VITA_SCREEN_H, 0.0f, 0.0f, 0.0f, 0.58f * ce);
            if (s_inv_last_rect.w < (float)VITA_HUD_W) {
                vgl_fill_rect(s_inv_last_rect.x - 6.0f, s_inv_last_rect.y + cy_off - 6.0f,
                              s_inv_last_rect.w + 12.0f, s_inv_last_rect.h + 12.0f,
                              0.0f, 0.0f, 0.0f, 0.35f * ce);
                vgl_fill_rect(s_inv_last_rect.x - 2.0f, s_inv_last_rect.y + cy_off - 2.0f,
                              s_inv_last_rect.w + 4.0f, s_inv_last_rect.h + 4.0f,
                              0.88f, 0.86f, 0.80f, 0.80f * ce);
            }
            vgl_blit_ex(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, 0,
                        s_inv_last_rect.x, s_inv_last_rect.y + cy_off,
                        s_inv_last_rect.w, s_inv_last_rect.h, 0, 1, ce);
            s_inv_close_frames--;
        }
        s_prev_inv_overlay = (lay->inv_overlay && !inv_hidden_fade) ? 1 : 0;
        if (!lay->side_by_side && job.iris_progress >= 0) {
            if (!s_iris_active) {
                s_iris_cur = (float)job.iris_progress;
                s_iris_active = 1;
            } else if (job.iris_progress >= 4096) {
                s_iris_cur = 4096.0f;
            } else if (job.iris_progress == 0 && s_iris_cur < 32.0f) {
                s_iris_cur = 0.0f;
            } else {
                s_iris_cur += ((float)job.iris_progress - s_iris_cur) * 0.42f;
            }
            const float radius = (1.0f - s_iris_cur * (1.0f / 4096.0f)) * 560.0f;
            if (radius < 559.0f) {
                vgl_draw_iris(radius);
            }
        } else {
            s_iris_active = 0;
        }
        vita_menu_render();
#ifdef ACWW_VITA_PERF_LOG
        uint64_t t2 = host_plat_time_ns();
#endif

        gpu3d_vitagl_swap();
#ifdef ACWW_VITA_PERF_LOG
        uint64_t t3 = host_plat_time_ns();

        __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
        vita_perf_add_render((uint32_t)((t1 - t0) / 1000ULL),
                             (uint32_t)((t2 - t1) / 1000ULL),
                             (uint32_t)((t3 - t2) / 1000ULL));
#endif
        sceKernelSignalSema(g_render_sem_done, 1);
    }
    return 0;
}
#endif

// frontend.c copies both DS screens (393 KB) into the shared block every frame for the CPU blit path only;
// with the vitaGL render thread running nobody reads them
int vita_wants_shm_pixels(void) {
#ifdef ACWW_VITAGL_RENDER
    return !(g_vgl_active && g_render_thread >= 0);
#else
    return 1;
#endif
}

static AcwwShm *g_shm = NULL;
static int g_audio_port = -1;
static SceUID g_audio_thread = -1;
static int g_audio_running = 0;

#define VITA_FB_SIZE       (VITA_SCREEN_W * VITA_SCREEN_H * 4)
#define VITA_FB_ALIGNED    ((VITA_FB_SIZE + 0x3FFFFu) & ~0x3FFFFu)

static SceUID g_fb_uid = -1;
static uint32_t *g_fb_buf[2] = { NULL, NULL };
static int g_fb_idx = 0;

#define VITA_AUDIO_FRAMES    512
#define VITA_AUDIO_RATE      48000
#define VITA_AUDIO_PRIME     2048
#define VITA_AUDIO_REPRIME   1024
#define VITA_AUDIO_FADE      128

#define VITA_SCREEN_W      960
#define VITA_SCREEN_H      544

static volatile uint32_t g_vita_audio_underruns = 0;
static volatile uint32_t g_vita_audio_out_frames = 0;
static volatile uint32_t g_vita_audio_pump_fb = 0;
static int16_t g_audio_buf[3][VITA_AUDIO_FRAMES * 2] __attribute__((aligned(64)));

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int frontend_audio_pump(void) {
    AcwwShm *shm = g_shm;
    if (!shm) return 0;
    uint32_t w = __atomic_load_n(&shm->audio_write, __ATOMIC_ACQUIRE);
    uint32_t r = __atomic_load_n(&shm->audio_read, __ATOMIC_ACQUIRE);
    static uint64_t last_ns = 0;
    if (g_audio_port < 0 || g_audio_thread < 0) {
        uint64_t now = host_plat_time_ns();
        __atomic_fetch_add(&g_vita_audio_pump_fb, 1, __ATOMIC_RELAXED);
        uint64_t played = last_ns ? (now - last_ns) * (uint64_t)ACWW_AUDIO_RATE / 1000000000ULL : 0;
        if (played || !last_ns) last_ns = now;
        uint32_t avail = w - r;
        r = played >= avail ? w : r + (uint32_t)played;
        __atomic_store_n(&shm->audio_read, r, __ATOMIC_RELEASE);
    } else {
        last_ns = 0;
    }
    return (int)(w - r);
}

static int vita_audio_thread(SceSize args, void *argp) {
    (void)args;
    AcwwShm *shm = *(AcwwShm **)argp;
    int16_t last_l = 0, last_r = 0;
    int playing = 0, has_played = 0;
    int attack = 0, release = 0;

    int buf_idx = 0;
    while (__atomic_load_n(&g_audio_running, __ATOMIC_ACQUIRE)) {
        int16_t *out_buf = g_audio_buf[buf_idx];
        buf_idx = (buf_idx + 1) % 3;

        uint32_t write_idx = __atomic_load_n(&shm->audio_write, __ATOMIC_ACQUIRE);
        uint32_t read_idx = __atomic_load_n(&shm->audio_read, __ATOMIC_ACQUIRE);
        uint32_t avail = write_idx - read_idx;
        if (avail > ACWW_AUDIO_FRAMES / 2) {
            read_idx = write_idx - 4096u;
            __atomic_store_n(&shm->audio_read, read_idx, __ATOMIC_RELEASE);
            avail = 4096u;
        }

        const uint32_t start_thresh = has_played ? VITA_AUDIO_REPRIME : VITA_AUDIO_PRIME;
        if (!playing && !release && avail >= start_thresh) {
            playing = 1;
            has_played = 1;
            attack = VITA_AUDIO_FADE;
        }

        int out_frames = 0;
        if (playing) {
            uint32_t n = avail < VITA_AUDIO_FRAMES ? avail : VITA_AUDIO_FRAMES;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t idx = (read_idx + i) & (ACWW_AUDIO_FRAMES - 1);
                int16_t s_l = shm->audio[idx * 2 + 0];
                int16_t s_r = shm->audio[idx * 2 + 1];
                if (attack > 0) {
                    int gain = VITA_AUDIO_FADE - --attack;
                    s_l = (int16_t)((int32_t)s_l * gain / VITA_AUDIO_FADE);
                    s_r = (int16_t)((int32_t)s_r * gain / VITA_AUDIO_FADE);
                }
                out_buf[i * 2 + 0] = s_l;
                out_buf[i * 2 + 1] = s_r;
            }
            out_frames = (int)n;
            if (n > 0) {
                __atomic_store_n(&shm->audio_read, read_idx + n, __ATOMIC_RELEASE);
                last_l = out_buf[n * 2 - 2];
                last_r = out_buf[n * 2 - 1];
            }
        }

        if (out_frames < VITA_AUDIO_FRAMES) {
            if (playing) {
                __atomic_fetch_add(&g_vita_audio_underruns, 1, __ATOMIC_RELAXED);
                playing = 0;
                release = VITA_AUDIO_FADE;
            }
            int i = out_frames;
            for (; release && i < VITA_AUDIO_FRAMES; ++i) {
                --release;
                out_buf[i * 2 + 0] = (int16_t)((int32_t)last_l * release / VITA_AUDIO_FADE);
                out_buf[i * 2 + 1] = (int16_t)((int32_t)last_r * release / VITA_AUDIO_FADE);
            }
            if (release == 0) {
                last_l = 0;
                last_r = 0;
            }
            if (i < VITA_AUDIO_FRAMES) {
                memset(out_buf + i * 2, 0, (size_t)(VITA_AUDIO_FRAMES - i) * 4);
            }
        }

        sceAudioOutOutput(g_audio_port, out_buf);
        __atomic_fetch_add(&g_vita_audio_out_frames, VITA_AUDIO_FRAMES, __ATOMIC_RELAXED);
    }
    return 0;
}

AcwwShm *frontend_backend_open(const char *argv0) {
    (void)argv0;
    if (g_shm) {
        return g_shm;
    }

    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    g_shm = (AcwwShm *)calloc(1, sizeof(AcwwShm));
    if (!g_shm) {
        return NULL;
    }
    g_shm->magic = ACWW_SHM_MAGIC;
    vita_config_load();
#ifdef ACWW_VITA_PERF_LOG
    vita_perf_init();
#endif

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
    sceTouchEnableTouchForce(SCE_TOUCH_PORT_FRONT);

    g_audio_port = sceAudioOutOpenPort(
        SCE_AUDIO_OUT_PORT_TYPE_MAIN,
        VITA_AUDIO_FRAMES,
        VITA_AUDIO_RATE,
        SCE_AUDIO_OUT_MODE_STEREO
    );
    if (g_audio_port >= 0) {
        int vols[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
        sceAudioOutSetVolume(g_audio_port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vols);
        static const int kAudioMasks[3] = { 0x80000, SCE_KERNEL_CPU_MASK_USER_2, 0 };
        int chosen_mask = 0;
        SceUID err = -1;
        for (int i = 0; i < 3; i++) {
            err = sceKernelCreateThread("acww_audio", vita_audio_thread, 64, 0x8000, 0, kAudioMasks[i], NULL);
            if (err >= 0) {
                g_audio_thread = err;
                chosen_mask = kAudioMasks[i];
                break;
            }
        }
        if (g_audio_thread >= 0) {
            __atomic_store_n(&g_audio_running, 1, __ATOMIC_RELEASE);
            SceUID st = sceKernelStartThread(g_audio_thread, sizeof(g_shm), &g_shm);
            if (st >= 0) {
                char msg[96];
                snprintf(msg, sizeof(msg), "audio_mt: acww_audio started (mask=0x%x)", chosen_mask);
                host_boot_log(msg);
            } else {
                char msg[96];
                snprintf(msg, sizeof(msg), "audio_mt: start failed err=0x%08x", (unsigned)st);
                host_boot_log(msg);
                __atomic_store_n(&g_audio_running, 0, __ATOMIC_RELEASE);
                sceKernelDeleteThread(g_audio_thread);
                g_audio_thread = -1;
            }
        } else {
            char msg[96];
            snprintf(msg, sizeof(msg), "audio_mt: create failed err=0x%08x", (unsigned)err);
            host_boot_log(msg);
        }
    }

#ifdef ACWW_VITAGL_RENDER
    // vitaGL owns the display on Core 2 (acww_render): 2 MB stack for SceShaccCg shader compiler
    g_render_sem_start = sceKernelCreateSema("acww_rstart", 0, 0, 1, NULL);
    g_render_sem_done = sceKernelCreateSema("acww_rdone", 0, 0, 1, NULL);
    if (g_render_sem_start >= 0 && g_render_sem_done >= 0) {
        static const int kRenderMasks[2] = { SCE_KERNEL_CPU_MASK_USER_2, 0 };
        int chosen_mask = 0;
        SceUID err = -1;
        for (int i = 0; i < 2; i++) {
            err = sceKernelCreateThread("acww_render", vita_render_thread, 92, 0x200000, 0, kRenderMasks[i], NULL);
            if (err >= 0) {
                g_render_thread = err;
                chosen_mask = kRenderMasks[i];
                break;
            }
        }
        if (g_render_thread >= 0) {
            __atomic_store_n(&g_render_running, 1, __ATOMIC_RELEASE);
            SceUID st = sceKernelStartThread(g_render_thread, 0, NULL);
            if (st >= 0) {
                char msg[96];
                snprintf(msg, sizeof(msg), "render_mt: acww_render started (mask=0x%x)", chosen_mask);
                host_boot_log(msg);
                sceKernelWaitSema(g_render_sem_done, 1, NULL);
            } else {
                char msg[96];
                snprintf(msg, sizeof(msg), "render_mt: start failed err=0x%08x", (unsigned)st);
                host_boot_log(msg);
                __atomic_store_n(&g_render_running, 0, __ATOMIC_RELEASE);
                sceKernelDeleteThread(g_render_thread);
                g_render_thread = -1;
            }
        } else {
            char msg[96];
            snprintf(msg, sizeof(msg), "render_mt: create failed err=0x%08x", (unsigned)err);
            host_boot_log(msg);
        }
    }
#endif
    g_fb_uid = -1;
#ifdef ACWW_VITAGL_RENDER
    if (!g_vgl_active)
#endif
    g_fb_uid = sceKernelAllocMemBlock(
        "acww_fb",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
        VITA_FB_ALIGNED * 2,
        NULL
    );
    if (g_fb_uid >= 0) {
        void *base = NULL;
        if (sceKernelGetMemBlockBase(g_fb_uid, &base) >= 0 && base) {
            memset(base, 0, VITA_FB_ALIGNED * 2);
            g_fb_buf[0] = (uint32_t *)base;
            g_fb_buf[1] = (uint32_t *)((uint8_t *)base + VITA_FB_ALIGNED);
        }
    }

    return g_shm;
}

void frontend_backend_frame(AcwwShm *shm) {
    if (!shm) {
        return;
    }

    // 1. Poll digital buttons + analog sticks + options menu
    VitaConfig cfg;
    vita_config_get(&cfg);
    VitaGameState gs;
    vita_port_get_game_state(&gs);

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    int ctrl_ok = (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0);
    if (!ctrl_ok) {
        memset(&pad, 0, sizeof(pad));
    }

    static uint32_t g_prev_buttons = 0;
    const uint32_t newly_pressed = pad.buttons & ~g_prev_buttons;
    g_prev_buttons = pad.buttons;

    static int g_manual_peek = 0;
    g_manual_peek = vita_port_get_sky_peek();
    const VitaDisplayMode layout_mode = (VitaDisplayMode)cfg.layout_mode;

    const int menu_combo = ((pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) == (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) &&
                           (newly_pressed & SCE_CTRL_START);
    if ((newly_pressed & SCE_CTRL_SELECT) || menu_combo) {
        vita_menu_toggle();
    }

    int lx = 0, ly = 0;
    int rx = 0, ry = 0;
    if (ctrl_ok) {
        const int raw_lx = (int)pad.lx - 128;
        const int raw_ly = (int)pad.ly - 128;
        const int ldz = 22;
        if (raw_lx * raw_lx + raw_ly * raw_ly >= ldz * ldz) {
            lx = clamp_int(raw_lx, -127, 127);
            ly = clamp_int(raw_ly, -127, 127);
        }
        int rrx = (int)pad.rx - 128;
        int rry = (int)pad.ry - 128;
        const int rdz = 28;
        rrx = (rrx > -rdz && rrx < rdz) ? 0 : (rrx > 0 ? (rrx - rdz) * 127 / (127 - rdz) : (rrx + rdz) * 127 / (128 - rdz));
        rry = (rry > -rdz && rry < rdz) ? 0 : (rry > 0 ? (rry - rdz) * 127 / (127 - rdz) : (rry + rdz) * 127 / (128 - rdz));
        rx = clamp_int(rrx, -127, 127);
        ry = clamp_int(rry, -127, 127);
    }

    VitaDesignState ds;
    vita_port_get_design_state(&ds);
    VitaLookState look;
    vita_port_get_look_state(&look);

    int phone_shortcut_opened = 0;
    if (!vita_menu_is_open() && cfg.phone_look_changer && look.valid && look.on_call &&
        (newly_pressed & SCE_CTRL_SQUARE)) {
        vita_menu_open_look_changer();
        phone_shortcut_opened = 1;
    }

    uint32_t keys = 0;
    const int menu_open_now = vita_menu_is_open();
    if (menu_open_now) {
        if (!phone_shortcut_opened) {
            vita_menu_input(pad.buttons, newly_pressed, lx, ly);
        }
        if (vita_menu_take_restart_request()) {
            vita_config_save();
            frontend_backend_close();
            sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
            sceKernelExitProcess(0);
        }
        vita_port_set_stick(0, 0);
        vita_port_set_lstick(0, 0);
        vita_port_set_run_held(0);
        shm->keys = 0;
    } else {
        const int in_gameplay = (gs.camera_mode == 0 && !gs.menu_open && !gs.talk_active && !gs.main_on_top &&
                                 gs.scene_id != 0x2c && gs.scene_id != 0x2d && gs.scene_id != 0x3f);

        vita_port_set_new_leaf_mode(cfg.control_scheme == VITA_CTRL_NEW_LEAF);
        if (cfg.control_scheme == VITA_CTRL_NEW_LEAF) {
            if (pad.buttons & SCE_CTRL_CROSS)    keys |= (1u << 0);   // DS A (Interact / Confirm)
            if (pad.buttons & SCE_CTRL_CIRCLE)   keys |= (1u << 1);   // DS B (Run / Cancel / Fast text)
            if (pad.buttons & SCE_CTRL_START)    keys |= (1u << 3);   // DS Start (Pause / Save)
            if (pad.buttons & SCE_CTRL_TRIANGLE) keys |= (1u << 11);  // DS Y (Pockets)

            if (in_gameplay) {
                vita_port_set_run_held((pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_CIRCLE)) != 0);
                if (newly_pressed & SCE_CTRL_SQUARE) {
                    vita_port_push_actions(VITA_ACT_PICKUP);
                }
                if (pad.buttons & SCE_CTRL_RTRIGGER) {
                    keys |= (1u << 10);  // DS X (Map)
                }
                if (newly_pressed & SCE_CTRL_UP) {
                    g_manual_peek ^= 1;
                    vita_port_set_sky_peek(g_manual_peek);
                }
                if (newly_pressed & SCE_CTRL_LEFT)  vita_port_push_actions(VITA_ACT_TOOL_PREV);
                if (newly_pressed & SCE_CTRL_RIGHT) vita_port_push_actions(VITA_ACT_TOOL_NEXT);
                if (newly_pressed & SCE_CTRL_DOWN)  vita_port_push_actions(VITA_ACT_TOOL_UNEQUIP);
            } else {
                vita_port_set_run_held((pad.buttons & SCE_CTRL_CIRCLE) != 0);
                if (pad.buttons & SCE_CTRL_RTRIGGER) keys |= (1u << 8);   // DS R
                if (pad.buttons & SCE_CTRL_LTRIGGER) keys |= (1u << 9);   // DS L
                if (pad.buttons & SCE_CTRL_SQUARE)   keys |= (1u << 10);  // DS X (Tool cycle / Grid / Menu X)
                if (pad.buttons & SCE_CTRL_RIGHT)    keys |= (1u << 4);   // DS Right
                if (pad.buttons & SCE_CTRL_LEFT)     keys |= (1u << 5);   // DS Left
                if (pad.buttons & SCE_CTRL_UP)       keys |= (1u << 6);   // DS Up
                if (pad.buttons & SCE_CTRL_DOWN)     keys |= (1u << 7);   // DS Down
                if (lx > 40)  keys |= (1u << 4);
                if (lx < -40) keys |= (1u << 5);
                if (ly < -40) keys |= (1u << 6);
                if (ly > 40)  keys |= (1u << 7);
            }
            vita_port_set_lstick(lx, ly);
        } else {
            // Classic DS mapping
            if (pad.buttons & SCE_CTRL_CIRCLE)   keys |= (1u << 0);   // DS A
            if (pad.buttons & SCE_CTRL_CROSS)    keys |= (1u << 1);   // DS B
            if (pad.buttons & SCE_CTRL_START)    keys |= (1u << 3);   // DS Start
            if (pad.buttons & SCE_CTRL_RIGHT)    keys |= (1u << 4);   // DS Right
            if (pad.buttons & SCE_CTRL_LEFT)     keys |= (1u << 5);   // DS Left
            if (pad.buttons & SCE_CTRL_UP)       keys |= (1u << 6);   // DS Up
            if (pad.buttons & SCE_CTRL_DOWN)     keys |= (1u << 7);   // DS Down
            if (pad.buttons & SCE_CTRL_RTRIGGER) keys |= (1u << 8);   // DS R
            if (pad.buttons & SCE_CTRL_LTRIGGER) keys |= (1u << 9);   // DS L
            if (pad.buttons & SCE_CTRL_TRIANGLE) keys |= (1u << 10);  // DS X
            if (pad.buttons & SCE_CTRL_SQUARE)   keys |= (1u << 11);  // DS Y
            if (lx > 40)  keys |= (1u << 4);
            if (lx < -40) keys |= (1u << 5);
            if (ly < -40) keys |= (1u << 6);
            if (ly > 40)  keys |= (1u << 7);
            vita_port_set_lstick(0, 0);
            vita_port_set_run_held(0);
        }
        if (ds.active && !ds.confirming && cfg.design_enhancements) {
            vita_port_set_stick(0, 0);
        } else {
            vita_port_set_stick(rx, ry);
        }
        shm->keys = keys;
    }

    // Engine A (3D world) is on screen 0 (top) if POWCNT1 bit 15 is set, else screen 1 (bottom, default in ACWW)
#ifdef ACWW_VITAGL_RENDER
    const int main_screen = (gpu2d_read32(0x04000304u) & 0x8000u) ? 0 : 1;
    const int sub_screen = 1 - main_screen;
    const uint32_t dispcnt_a = gpu2d_read32(0x04000000u);
    const int has_3d = ((dispcnt_a & 0x108u) == 0x108u) && (((dispcnt_a >> 16) & 3u) == 1u) && !(dispcnt_a & 0x80u);
    const uint32_t mb_now = gpu2d_read32(0x0400006Cu);
    const uint32_t bldcnt_a = gpu2d_read32(0x04000050u);
    const uint32_t bldy_a = gpu2d_read32(0x04000054u);
    const uint32_t dispcnt_b = gpu2d_read32(0x04001000u);
    const uint32_t mb_b = gpu2d_read32(0x0400106Cu);
    const uint32_t bldcnt_b = gpu2d_read32(0x04001050u);
    const uint32_t bldy_b = gpu2d_read32(0x04001054u);
    const int iris_now = vita_port_get_iris_progress();
    uint32_t eff_mode_now = 0u, eff_f_now = 0u;
    uint32_t sub_mode_now = 0u, sub_f_now = 0u;
    vita_calc_fade(mb_now, bldcnt_a, bldy_a, 1, &eff_mode_now, &eff_f_now);
    vita_calc_fade(mb_b, bldcnt_b, bldy_b, 1, &sub_mode_now, &sub_f_now);
    const int disp_off_now = (((dispcnt_a >> 16) & 3u) == 0u) || ((dispcnt_a & 0x80u) != 0u);
    const int disp_off_b_now = (((dispcnt_b >> 16) & 1u) == 0u) || ((dispcnt_b & 0x80u) != 0u);
    const uint32_t eff_fade_key = (eff_mode_now << 5) | eff_f_now;
    const uint32_t sub_fade_key = (sub_mode_now << 5) | sub_f_now;

    VitaLayout layout;
    int peek_eff = g_manual_peek ? 1 : 0;
    {
        // Slingshot sky view: on while the shot animation runs (safety expiry after ~6 s)
        static int s_sling_frames = 0;
        if (cfg.qol_sling_sky && vita_port_get_sling_sky() && s_sling_frames < 360) {
            s_sling_frames++;
            peek_eff = 1;
        } else {
            if (!vita_port_get_sling_sky()) s_sling_frames = 0;
            else vita_port_set_sling_sky(0);
        }
    }
    vita_compute_layout(layout_mode, main_screen, sub_screen, has_3d, &gs, peek_eff, &layout);
    static int s_prev_main_screen = -1;
    static int s_prev_has_3d = -1;
    static int s_prev_disp_off_a = -1;
    static int s_prev_disp_off_b = -1;
    static uint32_t s_prev_eff_fade_key = ~0u;
    static uint32_t s_prev_sub_fade_key = ~0u;
    static int s_prev_skip_top = 1;
    static int s_top_stale = 1;
    static uint32_t s_top_stale_gen = 0;
    const int top_just_enabled = (s_prev_skip_top && !layout.skip_top2d);
    if (layout.skip_top2d) {
        s_top_stale = 1;
        s_top_stale_gen = gpu2d_screen_gen(0);
    } else if (s_top_stale && gpu2d_screen_gen(0) != s_top_stale_gen) {
        s_top_stale = 0;
    }
    const int transition = (main_screen != s_prev_main_screen) || (has_3d != s_prev_has_3d) ||
                           (disp_off_now != s_prev_disp_off_a) || (disp_off_b_now != s_prev_disp_off_b) ||
                           (eff_fade_key != s_prev_eff_fade_key) || (sub_fade_key != s_prev_sub_fade_key) ||
                           top_just_enabled || (s_top_stale && !layout.skip_top2d);
    s_prev_main_screen = main_screen;
    s_prev_has_3d = has_3d;
    s_prev_disp_off_a = disp_off_now;
    s_prev_disp_off_b = disp_off_b_now;
    s_prev_eff_fade_key = eff_fade_key;
    s_prev_sub_fade_key = sub_fade_key;
    s_prev_skip_top = layout.skip_top2d ? 1 : 0;
    {
        extern volatile int g_vita_skip_top2d;
        g_vita_skip_top2d = layout.skip_top2d ? 1 : 0;
    }
    if (sub_screen == 0 && (top_just_enabled || (s_top_stale && gpu2d_screen_gen(0) == s_top_stale_gen) ||
                            disp_off_now || disp_off_b_now ||
                            (eff_mode_now == 2u && eff_f_now >= 12u) ||
                            (sub_mode_now == 2u && sub_f_now >= 12u) ||
                            iris_now >= 4096)) {
        layout.show_sub = 0;
        layout.sub_behind_3d = 0;
    }
    if (sub_screen == 1 && !layout.side_by_side &&
        (disp_off_b_now || (sub_mode_now == 2u && sub_f_now >= 14u) ||
         ((eff_mode_now == 2u && eff_f_now == 16u) && (disp_off_b_now || (sub_mode_now == 2u && sub_f_now >= 12u))))) {
        layout.show_sub = 0;
        layout.dim_bg = 0;
        layout.inv_overlay = 0;
    }
#endif

    // 2. Poll front capacitive touch (1920x1088 -> 960x544 -> active DS bottom screen rect -> 256x192)
    static int s_prev_menu_open = 0;
    static int s_prev_touch_main = -1;
    static int s_prev_inv_overlay = -1;
    static int s_prev_layout_mode = -1;
    static int s_touch_wait_lift = 0;

    SceTouchData touch;
    memset(&touch, 0, sizeof(touch));
    int touch_ret = sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
    const int hw_down = (touch_ret > 0 && touch.reportNum > 0);

    if (!hw_down) {
        s_touch_wait_lift = 0;
    }

#ifdef ACWW_VITAGL_RENDER
    const int cur_touch_main = main_screen;
    const int cur_inv_overlay = layout.inv_overlay;
#else
    const int cur_touch_main = 0;
    const int cur_inv_overlay = 0;
#endif
    const int touch_transition = (menu_open_now != s_prev_menu_open) ||
                                 (cur_touch_main != s_prev_touch_main) ||
                                 (cur_inv_overlay != s_prev_inv_overlay) ||
                                 ((int)layout_mode != s_prev_layout_mode);
    s_prev_menu_open = menu_open_now;
    s_prev_touch_main = cur_touch_main;
    s_prev_inv_overlay = cur_inv_overlay;
    s_prev_layout_mode = (int)layout_mode;

    if (touch_transition || menu_open_now) {
        vita_port_reset_touch();
        if (hw_down) {
            s_touch_wait_lift = 1;
        }
    }

    // Design Editor Right-Stick Zoom (UV crop shared by renderer & touch mapping)
    static float s_design_zoom = 1.0f;
    static float s_design_cx = 128.0f;
    static float s_design_cy = 72.0f;
    static int s_prev_design_active = 0;
    float sub_u0 = 0.0f, sub_v0 = 0.0f, sub_u1 = 1.0f, sub_v1 = 1.0f;
    const int design_zoom_on = (ds.active && !ds.confirming && cfg.design_enhancements);
    if (!design_zoom_on) {
        s_design_zoom = 1.0f;
        s_design_cx = 128.0f;
        s_design_cy = 72.0f;
        vita_port_set_design_zoom(1.0f);
    } else {
        if (!s_prev_design_active) {
            s_design_zoom = 1.0f;
            s_design_cx = 128.0f;
            s_design_cy = 72.0f;
        }
        if (!menu_open_now) {
            if (ry != 0) {
                s_design_zoom += (-(float)ry / 127.0f) * 0.05f;
                if (s_design_zoom < 1.0f) s_design_zoom = 1.0f;
                if (s_design_zoom > 3.0f) s_design_zoom = 3.0f;
            }
            if (ds.cursor_mode == 2) {
                float tcx = 64.0f + (float)ds.cursor_x * 4.0f + 2.0f;
                float tcy = 8.0f + (float)ds.cursor_y * 4.0f + 2.0f;
                s_design_cx += (tcx - s_design_cx) * 0.28f;
                s_design_cy += (tcy - s_design_cy) * 0.28f;
            } else if (!hw_down && s_design_zoom > 1.02f) {
                s_design_cx += ((float)rx / 127.0f) * (2.5f / s_design_zoom);
                if (s_design_cx < 0.0f) s_design_cx = 0.0f;
                if (s_design_cx > 256.0f) s_design_cx = 256.0f;
                s_design_cy += (72.0f - s_design_cy) * 0.15f;
            }
        }
        float vw = 1.0f / s_design_zoom;
        float vh = 1.0f / s_design_zoom;
        float u0 = (s_design_cx / 256.0f) - vw * 0.5f;
        float v0 = (s_design_cy / 192.0f) - vh * 0.5f;
        if (u0 < 0.0f) u0 = 0.0f;
        if (v0 < 0.0f) v0 = 0.0f;
        if (u0 + vw > 1.0f) u0 = 1.0f - vw;
        if (v0 + vh > 1.0f) v0 = 1.0f - vh;
        sub_u0 = u0;
        sub_v0 = v0;
        sub_u1 = u0 + vw;
        sub_v1 = v0 + vh;
        vita_port_set_design_zoom(s_design_zoom);
    }
    s_prev_design_active = design_zoom_on;

    int raw_down = 0, raw_x = 0, raw_y = 0;
    if (!menu_open_now && !s_touch_wait_lift && hw_down) {
        int x960 = clamp_int(touch.report[0].x / 2, 0, VITA_SCREEN_W - 1);
        int y544 = clamp_int(touch.report[0].y / 2, 0, VITA_SCREEN_H - 1);
        int box_x = (VITA_SCREEN_W - 256) / 2;
        int box_y = (VITA_SCREEN_H - 384) / 2 + 192;
        int box_w = 256;
        int box_h = 192;
#ifdef ACWW_VITAGL_RENDER
        if (g_vgl_active) {
            box_x = (int)layout.touch_r.x;
            box_y = (int)layout.touch_r.y;
            box_w = (int)layout.touch_r.w;
            box_h = (int)layout.touch_r.h;
        }
        const int full_screen_touch = (g_vgl_active && !layout.side_by_side && !layout.inv_overlay &&
                                       !(layout_mode == VITA_DISP_SINGLE_PIP && sub_screen == 1));
#else
        const int full_screen_touch = 0;
#endif
        if (box_w > 0 && box_h > 0 &&
            (full_screen_touch ||
             (x960 >= box_x && x960 < box_x + box_w && y544 >= box_y && y544 < box_y + box_h))) {
            float fx = (float)(x960 - box_x) / (float)box_w;
            float fy = (float)(y544 - box_y) / (float)box_h;
            raw_x = clamp_int((int)((sub_u0 + fx * (sub_u1 - sub_u0)) * 256.0f), 0, 255);
            raw_y = clamp_int((int)((sub_v0 + fy * (sub_v1 - sub_v0)) * 192.0f), 0, 191);
            raw_down = 1;
        }
    }

    vita_port_update_touch(raw_down, raw_x, raw_y);
    shm->touch_down = raw_down;
    shm->touch_x = raw_x;
    shm->touch_y = raw_y;

    // Rolling FPS telemetry for the optional native FPS overlay
    {
        static uint64_t s_fps_t0 = 0;
        static uint32_t s_fps_frames = 0;
        uint64_t now_ns = host_plat_time_ns();
        if (!s_fps_t0) {
            s_fps_t0 = now_ns;
        } else if (++s_fps_frames >= 30) {
            uint64_t dt_ns = now_ns - s_fps_t0;
            if (dt_ns > 0) {
                vita_port_set_fps((float)((double)s_fps_frames * 1e9 / (double)dt_ns));
            }
            s_fps_t0 = now_ns;
            s_fps_frames = 0;
        }
    }

    // 3. Audio is drained asynchronously on vita_audio_thread

    // 4. Present
#ifdef ACWW_VITAGL_RENDER
    if (g_vgl_active && g_render_thread >= 0) {
        if (g_render_in_flight) {
#ifdef ACWW_VITA_PERF_LOG
            uint64_t tw0 = host_plat_time_ns();
            vita_render_wait();
            g_vita_perf_waitgl_ns += (host_plat_time_ns() - tw0);
#else
            vita_render_wait();
#endif
        }

        if (transition) {
            extern void gpu2d_vita_wait_sync(void);
            gpu2d_vita_wait_sync();
            if (!layout.skip_top2d && s_top_stale && gpu2d_screen_gen(0) != s_top_stale_gen) {
                s_top_stale = 0;
            }
        }
        if (has_3d) gpu3d_vitagl_snapshot();
        extern const uint32_t *render_screen(int screen);
        g_render_job.has_3d = has_3d;
        g_render_job.main_screen = main_screen;
        g_render_job.sub_screen = sub_screen;
        g_render_job.layout_mode = layout_mode;
        g_render_job.layout = layout;
        g_render_job.mb = mb_now;
        g_render_job.dispcnt_a = dispcnt_a;
        g_render_job.bldcnt_a = bldcnt_a;
        g_render_job.bldy_a = bldy_a;
        g_render_job.dispcnt_b = dispcnt_b;
        g_render_job.mb_b = mb_b;
        g_render_job.bldcnt_b = bldcnt_b;
        g_render_job.bldy_b = bldy_b;
        g_render_job.scene_id = gs.scene_id;
        g_render_job.camera_mode = gs.camera_mode;
        g_render_job.iris_progress = iris_now;
        g_render_job.sub_u0 = sub_u0;
        g_render_job.sub_v0 = sub_v0;
        g_render_job.sub_u1 = sub_u1;
        g_render_job.sub_v1 = sub_v1;
        gpu2d_screen_hud_rects(main_screen, &g_render_job.hud_clock, &g_render_job.hud_wallet);
        g_render_job.main_px = render_screen(main_screen);
        g_render_job.main_gen = gpu2d_screen_gen(main_screen);
        g_render_job.sub_px = layout.show_sub ? render_screen(sub_screen) : NULL;
        g_render_job.sub_gen = layout.show_sub ? gpu2d_screen_gen(sub_screen) : 0;
        g_render_in_flight = 1;
        sceKernelSignalSema(g_render_sem_start, 1);

#ifdef ACWW_VITA_PERF_LOG
        vita_perf_on_frame(gs.scene_id, gs.is_outdoor);
#endif
        return;
    }
#endif
    // CPU path: blit 256x384 DS framebuffer (0x00RRGGBB) centered onto 960x544 Vita CDRAM
    uint32_t *dst_base = g_fb_buf[g_fb_idx];
    if (dst_base) {
        const int dst_x = (VITA_SCREEN_W - 256) / 2;
        const int dst_y = (VITA_SCREEN_H - 384) / 2;
        for (int y = 0; y < 384; y++) {
            const uint32_t *src = &shm->pixels[y * 256];
            uint32_t *dst = &dst_base[(dst_y + y) * VITA_SCREEN_W + dst_x];
            for (int x = 0; x < 256; x++) {
                uint32_t p = src[x];
                dst[x] = 0xFF000000u | ((p & 0xFFu) << 16) | (p & 0xFF00u) | ((p >> 16) & 0xFFu);
            }
        }

        SceDisplayFrameBuf fb;
        memset(&fb, 0, sizeof(fb));
        fb.size = sizeof(fb);
        fb.base = dst_base;
        fb.pitch = VITA_SCREEN_W;
        fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
        fb.width = VITA_SCREEN_W;
        fb.height = VITA_SCREEN_H;
        sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
        g_fb_idx ^= 1;
    }
}

void frontend_backend_close(void) {
#ifdef ACWW_VITA_PERF_LOG
    vita_perf_shutdown();
#endif
    extern void pxi7_save_flush_sync(int shutdown);
    pxi7_save_flush_sync(1);
    extern void snd7_vita_shutdown(void);
    snd7_vita_shutdown();
#ifdef ACWW_VITAGL_RENDER
    if (g_render_thread >= 0) {
        vita_render_wait();
        __atomic_store_n(&g_render_running, 0, __ATOMIC_RELEASE);
        if (g_render_sem_start >= 0) sceKernelSignalSema(g_render_sem_start, 1);
        sceKernelWaitThreadEnd(g_render_thread, NULL, NULL);
        sceKernelDeleteThread(g_render_thread);
        g_render_thread = -1;
    }
    if (g_render_sem_start >= 0) { sceKernelDeleteSema(g_render_sem_start); g_render_sem_start = -1; }
    if (g_render_sem_done >= 0) { sceKernelDeleteSema(g_render_sem_done); g_render_sem_done = -1; }
#endif
    if (g_audio_thread >= 0) {
        __atomic_store_n(&g_audio_running, 0, __ATOMIC_RELEASE);
        sceKernelWaitThreadEnd(g_audio_thread, NULL, NULL);
        sceKernelDeleteThread(g_audio_thread);
        g_audio_thread = -1;
    }
    if (g_fb_uid >= 0) {
        sceKernelFreeMemBlock(g_fb_uid);
        g_fb_uid = -1;
        g_fb_buf[0] = NULL;
        g_fb_buf[1] = NULL;
    }
    if (g_audio_port >= 0) {
        sceAudioOutReleasePort(g_audio_port);
        g_audio_port = -1;
    }
    if (g_shm) {
        free(g_shm);
        g_shm = NULL;
    }
}

#endif
