// PS Vita frontend backend (frontend.h): sceCtrl input, sceTouch front touch, and sceAudioOut stub/output.
#ifdef __vita__

#include "frontend.h"
#include "plat.h"
#include "vita_port.h"
#include "vita_config.h"
#include "vita_menu.h"

#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void host_boot_log(const char *msg);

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
static GLuint g_2d_prog = 0;
static GLint g_2d_u_key = -1;
static GLint g_2d_u_alpha = -1;
uint32_t gpu2d_read32(uint32_t addr);
uint32_t gpu2d_screen_gen(int screen);
const uint32_t *gpu3d_lines(void);
extern uint32_t g_vita_2d_rendered[2];
extern uint32_t g_vita_2d_skipped[2];
extern uint32_t g_vita_3d_rebuilds;
extern uint32_t g_vita_3d_replays;

static const char g_2d_vs[] =
    "void main(float2 aPos, float2 aUv, out float4 vPos : POSITION, out float2 vUv : TEXCOORD0) {\n"
    "    vPos = float4(aPos, 0.0, 1.0);\n"
    "    vUv = aUv;\n"
    "}\n";

static const char g_2d_fs[] =
    "float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uTex, uniform float uKey, uniform float uAlpha) : COLOR {\n"
    "    float4 c = tex2D(uTex, vUv);\n"
    "    if (uKey > 0.5) {\n"
    "        if (c.a < 0.004) discard;\n"
    "        return float4(c.b, c.g, c.r, c.a * uAlpha);\n"
    "    }\n"
    "    return float4(c.b, c.g, c.r, uAlpha);\n"
    "}\n";

static void vgl_2d_init(void) {
    if (g_2d_prog) return;
    GLint ok = 0;
    GLuint vs = glCreateShader(GL_CG_VERTEX_SHADER_EXT);
    const char *vsrc = g_2d_vs;
    glShaderSource(vs, 1, &vsrc, NULL);
    glCompileShader(vs);
    glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log("vgl_2d_init: VS compile failed"); glDeleteShader(vs); return; }

    GLuint fs = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
    const char *fsrc = g_2d_fs;
    glShaderSource(fs, 1, &fsrc, NULL);
    glCompileShader(fs);
    glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) { host_boot_log("vgl_2d_init: FS compile failed"); glDeleteShader(vs); glDeleteShader(fs); return; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) { host_boot_log("vgl_2d_init: program link failed"); glDeleteProgram(prog); return; }
    g_2d_prog = prog;
    g_2d_u_key = glGetUniformLocation(g_2d_prog, "uKey");
    g_2d_u_alpha = glGetUniformLocation(g_2d_prog, "uAlpha");
    glUseProgram(g_2d_prog);
    GLint u_tex = glGetUniformLocation(g_2d_prog, "uTex");
    if (u_tex >= 0) glUniform1i(u_tex, 0);
    glUseProgram(0);
    host_boot_log("vgl_2d_init: ok");
}

uint64_t g_vita_perf_snd7_ns = 0;
uint64_t g_vita_perf_vram_ns = 0;
uint64_t g_vita_perf_gpu2d_ns = 0;
uint64_t g_vita_perf_wait2d_ns = 0;
uint64_t g_vita_perf_waitgl_ns = 0;
uint64_t g_vita_perf_geom3d_ns = 0;
uint64_t g_vita_perf_geom_blk_ns = 0;
uint64_t g_vita_perf_geom_reg_ns = 0;
uint64_t g_vita_perf_geom_frm_ns = 0;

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

// draws a 256x192 raw 0xAARRGGBB texture (px) as a quad; RB-swap & optional alpha compositing over 3D run on the GPU
static void vgl_blit_ex(GLuint *tex, const uint32_t *px, int upload, float x0, float y0, float w, float h, int use_alpha, int linear, float alpha) {
    if (!g_2d_prog) return;
    const GLint filt = linear ? GL_LINEAR : GL_NEAREST;
    if (!*tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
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
    static const float uv[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    vtx[0] = nx0; vtx[1] = ny0;
    vtx[2] = nx1; vtx[3] = ny0;
    vtx[4] = nx0; vtx[5] = ny1;
    vtx[6] = nx1; vtx[7] = ny1;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    if (use_alpha || alpha < 0.999f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    glUseProgram(g_2d_prog);
    if (g_2d_u_key >= 0) glUniform1f(g_2d_u_key, use_alpha ? 1.0f : 0.0f);
    if (g_2d_u_alpha >= 0) glUniform1f(g_2d_u_alpha, alpha);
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

static void vgl_blit(GLuint *tex, const uint32_t *px, int upload, float x0, float y0, float w, float h, int use_alpha) {
    vgl_blit_ex(tex, px, upload, x0, y0, w, h, use_alpha, 0, 1.0f);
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

typedef struct {
    int has_3d;
    int main_screen;
    int sub_screen;
    VitaDisplayMode layout_mode;
    VitaLayout layout;
    uint32_t mb;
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
static uint64_t g_render_acc_3d_ns = 0;
static uint64_t g_render_acc_blit_ns = 0;
static uint64_t g_render_acc_swap_ns = 0;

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

        uint64_t t0 = host_plat_time_ns();
        const uint32_t mb_mode = (job.mb >> 14) & 3u;
        uint32_t mb_f = job.mb & 0x1fu;
        if (mb_f > 16u) mb_f = 16u;
        if (!s_boot_has_frame) {
            s_boot_frames++;
            if (s_boot_frames > 180) {
                s_boot_has_frame = 1;
            } else {
                int boot_blank = 0;
                if (mb_mode == 1u && mb_f == 16u) {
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
                    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
                    uint64_t t1 = host_plat_time_ns();
                    vita_menu_render();
                    uint64_t t2 = host_plat_time_ns();
                    gpu3d_vitagl_swap();
                    uint64_t t3 = host_plat_time_ns();
                    __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
                    __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
                    __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
                    sceKernelSignalSema(g_render_sem_done, 1);
                    continue;
                }
                s_boot_has_frame = 1;
            }
        }
        if (!lay->side_by_side && !lay->inv_overlay && (mb_mode == 1u || mb_mode == 2u) && mb_f == 16u) {
            const float c = mb_mode == 1u ? 1.0f : 0.0f;
            glClearColor(c, c, c, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            uint64_t t1 = host_plat_time_ns();
            vita_menu_render();
            uint64_t t2 = host_plat_time_ns();
            gpu3d_vitagl_swap();
            uint64_t t3 = host_plat_time_ns();
            __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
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
            vgl_blit(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                     lay->sub_r.x, lay->sub_r.y, lay->sub_r.w, lay->sub_r.h, 0);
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
        uint64_t t1 = host_plat_time_ns();

        // 2D layers: Engine A (main_screen) + optional dim + Engine B (sub_screen)
        const uint32_t main_key = (job.main_gen << 1) | (uint32_t)(job.main_screen & 1);
        int main_upload = 0;
        if (!g_top_tex[g_top_tex_idx] || main_key != g_top_last_key) {
            if (g_top_tex[g_top_tex_idx]) g_top_tex_idx = (g_top_tex_idx + 1) % VGL_TEX_RING;
            g_top_last_key = main_key;
            main_upload = 1;
        }
        vgl_blit(&g_top_tex[g_top_tex_idx], job.main_px, main_upload,
                 lay->main_r.x, lay->main_r.y, lay->main_r.w, lay->main_r.h, job.has_3d ? 1 : 0);

        if (!lay->side_by_side) {
            const uint32_t c0 = job.main_px[0];
            const uint32_t c1 = job.main_px[255];
            const uint32_t c2 = job.main_px[191 * 256];
            const uint32_t c3 = job.main_px[191 * 256 + 255];
            const int full_2d_cover = !job.has_3d || (((c0 & c1 & c2 & c3) >> 24) == 0xffu);
            if (full_2d_cover && !lay->sub_behind_3d) {
                const float r = (float)((c0 >> 16) & 0xffu) * (1.0f / 255.0f);
                const float g = (float)((c0 >> 8) & 0xffu) * (1.0f / 255.0f);
                const float b = (float)(c0 & 0xffu) * (1.0f / 255.0f);
                vgl_fill_rect(0.0f, 0.0f, (float)VITA_HUD_X, (float)VITA_SCREEN_H, r, g, b, 1.0f);
                vgl_fill_rect((float)(VITA_HUD_X + VITA_HUD_W), 0.0f,
                              (float)(VITA_SCREEN_W - VITA_HUD_X - VITA_HUD_W), (float)VITA_SCREEN_H, r, g, b, 1.0f);
            } else {
                if ((mb_mode == 1u || mb_mode == 2u) && mb_f > 0u) {
                    const float c = mb_mode == 1u ? 1.0f : 0.0f;
                    const float a = (float)mb_f * (1.0f / 16.0f);
                    vgl_fill_rect(0.0f, 0.0f, (float)VITA_HUD_X, (float)VITA_SCREEN_H, c, c, c, a);
                    vgl_fill_rect((float)(VITA_HUD_X + VITA_HUD_W), 0.0f,
                                  (float)(VITA_SCREEN_W - VITA_HUD_X - VITA_HUD_W), (float)VITA_SCREEN_H, c, c, c, a);
                }
            }
        }

        int draw_sub = 1;
        uint32_t sub_key = 0;
        if (lay->show_sub && !lay->sub_behind_3d && job.sub_px) {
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

        if (lay->inv_overlay && draw_sub) {
            if (s_inv_fade_frames < 5) s_inv_fade_frames++;
        } else {
            s_inv_fade_frames = 0;
        }
        const float inv_fade = (lay->inv_overlay && draw_sub) ? ((float)s_inv_fade_frames / 5.0f) : 1.0f;

        if (lay->dim_bg && draw_sub) {
            vgl_fill_rect(0.0f, 0.0f, (float)VITA_SCREEN_W, (float)VITA_SCREEN_H, 0.0f, 0.0f, 0.0f, 0.58f * inv_fade);
        }

        if (lay->show_sub && !lay->sub_behind_3d && job.sub_px && draw_sub) {
            if (lay->inv_overlay && lay->sub_r.w < (float)VITA_HUD_W) {
                vgl_fill_rect(lay->sub_r.x - 6.0f, lay->sub_r.y - 6.0f, lay->sub_r.w + 12.0f, lay->sub_r.h + 12.0f,
                              0.0f, 0.0f, 0.0f, 0.35f * inv_fade);
                vgl_fill_rect(lay->sub_r.x - 2.0f, lay->sub_r.y - 2.0f, lay->sub_r.w + 4.0f, lay->sub_r.h + 4.0f,
                              0.88f, 0.86f, 0.80f, 0.80f * inv_fade);
            }
            int sub_upload = 0;
            if (!g_overlay_tex[g_ovl_tex_idx] || sub_key != g_ovl_last_key) {
                if (g_overlay_tex[g_ovl_tex_idx]) g_ovl_tex_idx = (g_ovl_tex_idx + 1) % VGL_TEX_RING;
                g_ovl_last_key = sub_key;
                sub_upload = 1;
            }
            const int use_linear = lay->sub_nearest ? 0 : ((lay->sub_r.w != 256.0f && !lay->side_by_side) ? 1 : 0);
            vgl_blit_ex(&g_overlay_tex[g_ovl_tex_idx], job.sub_px, sub_upload,
                        lay->sub_r.x, lay->sub_r.y, lay->sub_r.w, lay->sub_r.h, 0,
                        use_linear, inv_fade);
        }
        vita_menu_render();
        uint64_t t2 = host_plat_time_ns();

        gpu3d_vitagl_swap();
        uint64_t t3 = host_plat_time_ns();

        __atomic_fetch_add(&g_render_acc_3d_ns, t1 - t0, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_render_acc_blit_ns, t2 - t1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_render_acc_swap_ns, t3 - t2, __ATOMIC_RELAXED);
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

    uint32_t keys = 0;
    const int menu_open_now = vita_menu_is_open();
    if (menu_open_now) {
        vita_menu_input(pad.buttons, newly_pressed, lx, ly);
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
        vita_port_set_stick(rx, ry);
        shm->keys = keys;
    }

    // Engine A (3D world) is on screen 0 (top) if POWCNT1 bit 15 is set, else screen 1 (bottom, default in ACWW)
#ifdef ACWW_VITAGL_RENDER
    const int main_screen = (gpu2d_read32(0x04000304u) & 0x8000u) ? 0 : 1;
    const int sub_screen = 1 - main_screen;
    const uint32_t dispcnt_a = gpu2d_read32(0x04000000u);
    const int has_3d = ((dispcnt_a & 0x108u) == 0x108u) && (((dispcnt_a >> 16) & 3u) == 1u) && !(dispcnt_a & 0x80u);
    const uint32_t mb_now = gpu2d_read32(0x0400006Cu);
    VitaLayout layout;
    vita_compute_layout(layout_mode, main_screen, sub_screen, has_3d, &gs, g_manual_peek, &layout);
    static int s_prev_main_screen = -1;
    static int s_prev_has_3d = -1;
    static uint32_t s_prev_mb = ~0u;
    static int s_prev_skip_top = 1;
    const int top_just_enabled = (s_prev_skip_top && !layout.skip_top2d);
    const int transition = (main_screen != s_prev_main_screen) || (has_3d != s_prev_has_3d) ||
                           (mb_now != s_prev_mb) || top_just_enabled;
    s_prev_main_screen = main_screen;
    s_prev_has_3d = has_3d;
    s_prev_mb = mb_now;
    s_prev_skip_top = layout.skip_top2d ? 1 : 0;
    {
        extern volatile int g_vita_skip_top2d;
        g_vita_skip_top2d = layout.skip_top2d ? 1 : 0;
    }
    if (top_just_enabled) {
        layout.show_sub = 0;
        layout.sub_behind_3d = 0;
    }
#endif

    // 2. Poll front capacitive touch (1920x1088 -> 960x544 -> active DS bottom screen rect -> 256x192)
    // With 1-tick edge-latching on release so double-taps always register cleanly in 30 Hz game logic.
    static int s_prev_raw_down = 0;
    static int s_release_latched = 0;
    static uint32_t s_release_tick = 0;
    static int s_release_frames = 0;
    int raw_down = 0, raw_x = 0, raw_y = 0;
    if (!menu_open_now) {
        SceTouchData touch;
        memset(&touch, 0, sizeof(touch));
        int touch_ret = sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
        if (touch_ret >= 0 && touch.reportNum > 0) {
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
#endif
#ifdef ACWW_VITAGL_RENDER
            const int full_screen_touch = (g_vgl_active && !layout.side_by_side && !layout.inv_overlay &&
                                           !(layout_mode == VITA_DISP_SINGLE_PIP && sub_screen == 1));
#else
            const int full_screen_touch = 0;
#endif
            if (full_screen_touch ||
                (x960 >= box_x && x960 < box_x + box_w && y544 >= box_y && y544 < box_y + box_h)) {
                raw_x = clamp_int((x960 - box_x) * 256 / box_w, 0, 255);
                raw_y = clamp_int((y544 - box_y) * 192 / box_h, 0, 191);
                raw_down = 1;
            }
        }
    }

    if (s_prev_raw_down && !raw_down) {
        s_release_latched = 1;
        s_release_tick = vita_port_get_touch_tick();
        s_release_frames = 0;
    }
    s_prev_raw_down = raw_down;

    int out_down = raw_down;
    int out_x = raw_x;
    int out_y = raw_y;
    if (s_release_latched) {
        if (vita_port_get_touch_tick() != s_release_tick || ++s_release_frames >= 4) {
            s_release_latched = 0;
        } else {
            out_down = 0;
            out_x = 0;
            out_y = 0;
        }
    }
    shm->touch_down = out_down;
    shm->touch_x = out_x;
    shm->touch_y = out_y;
    {
        static int s_prev_td = 0;
        static int s_tlog_cnt = 0;
        if (out_down && !s_prev_td && s_tlog_cnt < 20) {
            char tbuf[96];
            snprintf(tbuf, sizeof(tbuf), "[touch] ds=(%d,%d)", out_x, out_y);
            host_boot_log(tbuf);
            s_tlog_cnt++;
        }
        s_prev_td = out_down;
    }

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
#ifdef ACWW_VITA_PERF_LOG
        static uint64_t s_prev_frame_ns = 0;
        static uint64_t s_acc_tot_ns = 0;
        static uint64_t s_max_frame_ns = 0;
        static uint32_t s_prof_frames = 0;

        uint64_t t0 = host_plat_time_ns();
        if (s_prev_frame_ns) {
            uint64_t dt = t0 - s_prev_frame_ns;
            s_acc_tot_ns += dt;
            if (dt > s_max_frame_ns) s_max_frame_ns = dt;
        }
        s_prev_frame_ns = t0;
#endif

        if (g_render_in_flight) {
            uint64_t tw0 = host_plat_time_ns();
            vita_render_wait();
            g_vita_perf_waitgl_ns += (host_plat_time_ns() - tw0);
        }

        if (transition) {
            extern void gpu2d_vita_wait_sync(void);
            gpu2d_vita_wait_sync();
        }
        if (has_3d) gpu3d_vitagl_snapshot();
        extern const uint32_t *render_screen(int screen);
        g_render_job.has_3d = has_3d;
        g_render_job.main_screen = main_screen;
        g_render_job.sub_screen = sub_screen;
        g_render_job.layout_mode = layout_mode;
        g_render_job.layout = layout;
        g_render_job.mb = mb_now;
        g_render_job.main_px = render_screen(main_screen);
        g_render_job.main_gen = gpu2d_screen_gen(main_screen);
        g_render_job.sub_px = layout.show_sub ? render_screen(sub_screen) : NULL;
        g_render_job.sub_gen = layout.show_sub ? gpu2d_screen_gen(sub_screen) : 0;
        g_render_in_flight = 1;
        sceKernelSignalSema(g_render_sem_start, 1);

#ifdef ACWW_VITA_PERF_LOG
        if (++s_prof_frames >= 120) {
            double inv = 1.0 / (120.0 * 1e6);
            double tot = (double)s_acc_tot_ns * inv;
            double w2d_ms = (double)g_vita_perf_wait2d_ns * inv;
            double wgl_ms = (double)g_vita_perf_waitgl_ns * inv;
            double snd_ms = (double)g_vita_perf_snd7_ns * inv;
            double vr_ms = (double)g_vita_perf_vram_ns * inv;
            double pre2d_ms = (double)g_vita_perf_gpu2d_ns * inv;
            double g3d_ms = (double)g_vita_perf_geom3d_ns * inv;
            double r3d_ms = (double)__atomic_exchange_n(&g_render_acc_3d_ns, 0, __ATOMIC_RELAXED) * inv;
            double rblit_ms = (double)__atomic_exchange_n(&g_render_acc_blit_ns, 0, __ATOMIC_RELAXED) * inv;
            double rsw_ms = (double)__atomic_exchange_n(&g_render_acc_swap_ns, 0, __ATOMIC_RELAXED) * inv;
            double game_only = tot - (snd_ms + vr_ms + pre2d_ms + w2d_ms + wgl_ms + g3d_ms);
            double max_ms = (double)s_max_frame_ns / 1e6;
            char buf[320];
            snprintf(buf, sizeof(buf),
                     "[perf] fps=%.1f tot=%.2fms max=%.1fms (game=%.2f vram=%.2f pre2d=%.2f w2d=%.2f wgl=%.2f geom=%.2f snd=%.2f | r3d=%.2f rblit=%.2f rsw=%.2f)",
                     tot > 0.0 ? 1000.0 / tot : 0.0, tot, max_ms, game_only, vr_ms, pre2d_ms, w2d_ms, wgl_ms, g3d_ms, snd_ms, r3d_ms, rblit_ms, rsw_ms);
            host_boot_log(buf);
            fprintf(stderr, "%s\n", buf);
            { extern void gpu3d_vita_log_dl_stats(void); gpu3d_vita_log_dl_stats(); }
            uint32_t r2a = g_vita_2d_rendered[0], s2a = g_vita_2d_skipped[0];
            uint32_t r2b = g_vita_2d_rendered[1], s2b = g_vita_2d_skipped[1];
            g_vita_2d_rendered[0] = g_vita_2d_skipped[0] = 0;
            g_vita_2d_rendered[1] = g_vita_2d_skipped[1] = 0;
            uint32_t reb = __atomic_exchange_n(&g_vita_3d_rebuilds, 0, __ATOMIC_RELAXED);
            uint32_t rep = __atomic_exchange_n(&g_vita_3d_replays, 0, __ATOMIC_RELAXED);
            uint32_t aund = __atomic_exchange_n(&g_vita_audio_underruns, 0, __ATOMIC_RELAXED);
            uint32_t aout = __atomic_exchange_n(&g_vita_audio_out_frames, 0, __ATOMIC_RELAXED);
            uint32_t pfb = __atomic_exchange_n(&g_vita_audio_pump_fb, 0, __ATOMIC_RELAXED);
            extern uint64_t g_vita_snd7_mix_ns;
            extern uint32_t g_vita_snd7_frames;
            extern uint32_t g_vita_snd7_ticks;
            extern uint32_t g_vita_snd7_alarms;
            uint64_t smix_ns = __atomic_exchange_n(&g_vita_snd7_mix_ns, 0, __ATOMIC_RELAXED);
            uint32_t sfrm = __atomic_exchange_n(&g_vita_snd7_frames, 0, __ATOMIC_RELAXED);
            uint32_t stks = __atomic_exchange_n(&g_vita_snd7_ticks, 0, __ATOMIC_RELAXED);
            uint32_t salm = __atomic_exchange_n(&g_vita_snd7_alarms, 0, __ATOMIC_RELAXED);
            uint32_t snd_q = __atomic_load_n(&shm->audio_write, __ATOMIC_ACQUIRE) - __atomic_load_n(&shm->audio_read, __ATOMIC_ACQUIRE);
            double smix_ms_per_s = sfrm ? ((double)smix_ns / 1e6) * ((double)ACWW_AUDIO_RATE / (double)sfrm) : 0.0;
            double win_s = (double)s_acc_tot_ns / 1e9;
            double out_hz = win_s > 0.0 ? (double)aout / win_s : 0.0;
            double mix_hz = win_s > 0.0 ? (double)sfrm / win_s : 0.0;
            double seq_hz = win_s > 0.0 ? (double)stks / win_s : 0.0;
            double g3b_ms = (double)g_vita_perf_geom_blk_ns * inv;
            double g3r_ms = (double)g_vita_perf_geom_reg_ns * inv;
            double g3f_ms = (double)g_vita_perf_geom_frm_ns * inv;
            extern uint32_t g_vita_spu_clips;
            extern uint32_t g_vita_cap_clips;
            extern volatile uint32_t g_vita_tex_uploads;
            uint32_t sclip = __atomic_exchange_n(&g_vita_spu_clips, 0, __ATOMIC_RELAXED);
            uint32_t cclip = __atomic_exchange_n(&g_vita_cap_clips, 0, __ATOMIC_RELAXED);
            uint32_t tup = __atomic_exchange_n(&g_vita_tex_uploads, 0, __ATOMIC_RELAXED);
            char s1buf[320];
            snprintf(s1buf, sizeof(s1buf),
                     "[s1] 2d=A:%u/%u B:%u/%u 3d=reb:%u/rep:%u aud_und=%u snd_q=%u snd_mix=%.1fms/s out=%.0f mix=%.0f seq=%.0f alm=%u fb=%u aclip=%u/%u g3=b:%.2f/r:%.2f/f:%.2f tex_up=%u",
                     r2a, s2a, r2b, s2b, reb, rep, aund, snd_q, smix_ms_per_s, out_hz, mix_hz, seq_hz, salm, pfb, sclip, cclip, g3b_ms, g3r_ms, g3f_ms, tup);
            host_boot_log(s1buf);
            fprintf(stderr, "%s\n", s1buf);
            s_acc_tot_ns = 0;
            s_max_frame_ns = 0;
            g_vita_perf_snd7_ns = g_vita_perf_vram_ns = g_vita_perf_gpu2d_ns = g_vita_perf_wait2d_ns = g_vita_perf_waitgl_ns = g_vita_perf_geom3d_ns = 0;
            g_vita_perf_geom_blk_ns = g_vita_perf_geom_reg_ns = g_vita_perf_geom_frm_ns = 0;
            s_prof_frames = 0;
        }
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
