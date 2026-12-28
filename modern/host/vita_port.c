#ifdef __vita__

#include "vita_port.h"
#include <string.h>

static volatile int g_stick_rx = 0;
static volatile int g_stick_ry = 0;
static volatile int g_stick_lx = 0;
static volatile int g_stick_ly = 0;
static volatile int g_run_held = 0;
static volatile uint32_t g_player_actions = 0;
static volatile uint32_t g_emote_action = 0;
static volatile uint32_t g_pickup_action = 0;
static volatile int g_new_leaf_mode = 0;
static int g_touch_hw_down = 0;
static int g_touch_hw_x = 0xff;
static int g_touch_hw_y = 0xff;
static int g_touch_saw_press = 0;
static int g_touch_press_x = 0xff;
static int g_touch_press_y = 0xff;
static int g_touch_saw_release = 0;
static int g_touch_reported_down = 0;
static volatile uint32_t g_fps_x10 = 0;
static volatile int g_sky_peek_manual = 0;
static volatile uint32_t g_state_seq = 0;
static VitaGameState g_game_state = { 0x3f, 0, 0, 0, 0, 0, 0, 0 };

void vita_port_set_stick(int rx, int ry) {
    if (rx < -127) rx = -127;
    if (rx > 127) rx = 127;
    if (ry < -127) ry = -127;
    if (ry > 127) ry = 127;
    __atomic_store_n(&g_stick_rx, rx, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stick_ry, ry, __ATOMIC_RELAXED);
}

void vita_port_get_stick(int *rx, int *ry) {
    if (rx) *rx = __atomic_load_n(&g_stick_rx, __ATOMIC_RELAXED);
    if (ry) *ry = __atomic_load_n(&g_stick_ry, __ATOMIC_RELAXED);
}

void vita_port_set_lstick(int lx, int ly) {
    if (lx < -127) lx = -127;
    if (lx > 127) lx = 127;
    if (ly < -127) ly = -127;
    if (ly > 127) ly = 127;
    __atomic_store_n(&g_stick_lx, lx, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stick_ly, ly, __ATOMIC_RELAXED);
}

void vita_port_get_lstick(int *lx, int *ly) {
    if (lx) *lx = __atomic_load_n(&g_stick_lx, __ATOMIC_RELAXED);
    if (ly) *ly = __atomic_load_n(&g_stick_ly, __ATOMIC_RELAXED);
}

void vita_port_set_run_held(int held) {
    __atomic_store_n(&g_run_held, held ? 1 : 0, __ATOMIC_RELAXED);
}

int vita_port_get_run_held(void) {
    return __atomic_load_n(&g_run_held, __ATOMIC_RELAXED);
}

void vita_port_push_actions(uint32_t mask) {
    uint32_t pm = mask & (VITA_ACT_TOOL_PREV | VITA_ACT_TOOL_NEXT | VITA_ACT_TOOL_UNEQUIP);
    if (pm) {
        __atomic_fetch_or(&g_player_actions, pm, __ATOMIC_RELEASE);
    }
    if (mask & VITA_ACT_EMOTE) {
        __atomic_store_n(&g_emote_action, 1u, __ATOMIC_RELEASE);
    }
    if (mask & VITA_ACT_PICKUP) {
        __atomic_store_n(&g_pickup_action, 1u, __ATOMIC_RELEASE);
    }
}

uint32_t vita_port_take_player_actions(void) {
    return __atomic_exchange_n(&g_player_actions, 0u, __ATOMIC_ACQ_REL);
}

int vita_port_take_emote_action(void) {
    return __atomic_exchange_n(&g_emote_action, 0u, __ATOMIC_ACQ_REL) ? 1 : 0;
}

int vita_port_take_pickup_action(void) {
    return __atomic_exchange_n(&g_pickup_action, 0u, __ATOMIC_ACQ_REL) ? 1 : 0;
}

void vita_port_set_new_leaf_mode(int enabled) {
    __atomic_store_n(&g_new_leaf_mode, enabled ? 1 : 0, __ATOMIC_RELAXED);
}

int vita_port_is_new_leaf_mode(void) {
    return __atomic_load_n(&g_new_leaf_mode, __ATOMIC_RELAXED);
}

void vita_port_update_touch(int down, int x, int y) {
    if (down) {
        if (x < 0) x = 0;
        if (x > 255) x = 255;
        if (y < 0) y = 0;
        if (y > 191) y = 191;
        if (!g_touch_hw_down) {
            g_touch_saw_press = 1;
            g_touch_press_x = x;
            g_touch_press_y = y;
        }
        g_touch_hw_down = 1;
        g_touch_hw_x = x;
        g_touch_hw_y = y;
    } else {
        if (g_touch_hw_down || g_touch_reported_down) {
            g_touch_saw_release = 1;
        }
        g_touch_hw_down = 0;
    }
}

void vita_port_reset_touch(void) {
    g_touch_hw_down = 0;
    g_touch_saw_press = 0;
    if (g_touch_reported_down) {
        g_touch_saw_release = 1;
    }
}

int vita_port_consume_touch(int *x, int *y) {
    int out_down = 0;
    int out_x = 0xff;
    int out_y = 0xff;
    if (g_touch_reported_down) {
        if (!g_touch_hw_down || g_touch_saw_release) {
            out_down = 0;
            g_touch_reported_down = 0;
            g_touch_saw_release = 0;
        } else {
            out_down = 1;
            out_x = g_touch_hw_x;
            out_y = g_touch_hw_y;
        }
    } else {
        if (g_touch_hw_down) {
            out_down = 1;
            out_x = g_touch_hw_x;
            out_y = g_touch_hw_y;
            g_touch_reported_down = 1;
            g_touch_saw_press = 0;
            g_touch_saw_release = 0;
        } else if (g_touch_saw_press) {
            out_down = 1;
            out_x = g_touch_press_x;
            out_y = g_touch_press_y;
            g_touch_reported_down = 1;
            g_touch_saw_press = 0;
            g_touch_saw_release = 0;
        } else {
            out_down = 0;
            g_touch_saw_release = 0;
        }
    }
    if (x) *x = out_x;
    if (y) *y = out_y;
    return out_down;
}

void vita_port_set_fps(float fps) {
    if (fps < 0.0f) fps = 0.0f;
    if (fps > 999.9f) fps = 999.9f;
    __atomic_store_n(&g_fps_x10, (uint32_t)(fps * 10.0f + 0.5f), __ATOMIC_RELAXED);
}

float vita_port_get_fps(void) {
    return (float)__atomic_load_n(&g_fps_x10, __ATOMIC_RELAXED) * 0.1f;
}

void vita_port_set_sky_peek(int manual) {
    __atomic_store_n(&g_sky_peek_manual, manual ? 1 : 0, __ATOMIC_RELAXED);
}

int vita_port_get_sky_peek(void) {
    return __atomic_load_n(&g_sky_peek_manual, __ATOMIC_RELAXED);
}

static volatile int g_sling_sky = 0;
static volatile int g_museum_hint = 0;
static volatile int g_sub_peek_hide = 0;

void vita_port_set_sling_sky(int on) {
    __atomic_store_n(&g_sling_sky, on ? 1 : 0, __ATOMIC_RELAXED);
}

int vita_port_get_sling_sky(void) {
    return __atomic_load_n(&g_sling_sky, __ATOMIC_RELAXED);
}

void vita_port_set_museum_hint(int state) {
    __atomic_store_n(&g_museum_hint, state, __ATOMIC_RELAXED);
}

int vita_port_get_museum_hint(void) {
    return __atomic_load_n(&g_museum_hint, __ATOMIC_RELAXED);
}

void vita_port_set_sub_peek_hide(int hide) {
    __atomic_store_n(&g_sub_peek_hide, hide ? 1 : 0, __ATOMIC_RELAXED);
}

int vita_port_get_sub_peek_hide(void) {
    return __atomic_load_n(&g_sub_peek_hide, __ATOMIC_RELAXED);
}

void vita_port_update_game_state(uint8_t scene_id, uint8_t is_outdoor, uint8_t camera_mode,
                                 uint8_t menu_open, uint8_t talk_active, uint8_t main_on_top,
                                 int16_t pitch_off, int16_t yaw_off) {
    uint32_t seq = __atomic_load_n(&g_state_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_state_seq, seq + 1u, __ATOMIC_RELEASE);
    g_game_state.scene_id = scene_id;
    g_game_state.is_outdoor = is_outdoor;
    g_game_state.camera_mode = camera_mode;
    g_game_state.menu_open = menu_open;
    g_game_state.talk_active = talk_active;
    g_game_state.main_on_top = main_on_top;
    g_game_state.cam_pitch_offset = pitch_off;
    g_game_state.cam_yaw_offset = yaw_off;
    __atomic_store_n(&g_state_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_get_game_state(VitaGameState *out) {
    if (!out) return;
    VitaGameState tmp;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_state_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tmp = g_game_state;
        uint32_t s2 = __atomic_load_n(&g_state_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    *out = tmp;
}

static volatile uint32_t g_hud_seq = 0;
static VitaHudRect g_hud_clock_rect = { 0, 0, 0, 0, 0 };
static VitaHudRect g_hud_wallet_rect = { 0, 0, 0, 0, 0 };
static volatile uint32_t g_hud_hw_seq = 0;
static VitaHudRect g_hud_hw_clock_rect = { 0, 0, 0, 0, 0 };
static VitaHudRect g_hud_hw_wallet_rect = { 0, 0, 0, 0, 0 };

void vita_port_set_hud_rects(const VitaHudRect *clock_r, const VitaHudRect *wallet_r) {
    uint32_t seq = __atomic_load_n(&g_hud_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hud_seq, seq + 1u, __ATOMIC_RELEASE);
    if (clock_r) g_hud_clock_rect = *clock_r;
    else memset(&g_hud_clock_rect, 0, sizeof(g_hud_clock_rect));
    if (wallet_r) g_hud_wallet_rect = *wallet_r;
    else memset(&g_hud_wallet_rect, 0, sizeof(g_hud_wallet_rect));
    __atomic_store_n(&g_hud_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_get_hud_rects(VitaHudRect *clock_r, VitaHudRect *wallet_r) {
    VitaHudRect tc, tw;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_hud_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tc = g_hud_clock_rect;
        tw = g_hud_wallet_rect;
        uint32_t s2 = __atomic_load_n(&g_hud_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    if (clock_r) *clock_r = tc;
    if (wallet_r) *wallet_r = tw;
}

void vita_port_commit_hud_rects(void) {
    VitaHudRect tc, tw;
    vita_port_get_hud_rects(&tc, &tw);
    uint32_t seq = __atomic_load_n(&g_hud_hw_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hud_hw_seq, seq + 1u, __ATOMIC_RELEASE);
    g_hud_hw_clock_rect = tc;
    g_hud_hw_wallet_rect = tw;
    __atomic_store_n(&g_hud_hw_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_clear_hud_rects(void) {
    vita_port_set_hud_rects(NULL, NULL);
    uint32_t seq = __atomic_load_n(&g_hud_hw_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hud_hw_seq, seq + 1u, __ATOMIC_RELEASE);
    memset(&g_hud_hw_clock_rect, 0, sizeof(g_hud_hw_clock_rect));
    memset(&g_hud_hw_wallet_rect, 0, sizeof(g_hud_hw_wallet_rect));
    __atomic_store_n(&g_hud_hw_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_get_hw_hud_rects(VitaHudRect *clock_r, VitaHudRect *wallet_r) {
    VitaHudRect tc, tw;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_hud_hw_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tc = g_hud_hw_clock_rect;
        tw = g_hud_hw_wallet_rect;
        uint32_t s2 = __atomic_load_n(&g_hud_hw_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    if (clock_r) *clock_r = tc;
    if (wallet_r) *wallet_r = tw;
}

static volatile int g_iris_progress = -1;

void vita_port_set_iris_progress(int progress) {
    __atomic_store_n(&g_iris_progress, progress, __ATOMIC_RELAXED);
}

int vita_port_get_iris_progress(void) {
    return __atomic_load_n(&g_iris_progress, __ATOMIC_RELAXED);
}

// ---- Cross-thread UI SFX queue (8-slot lock-free ring buffer) ----
#define VITA_SFX_RING 8u
static volatile uint32_t g_sfx_ring[VITA_SFX_RING] = { 0 };
static volatile uint32_t g_sfx_head = 0;
static volatile uint32_t g_sfx_tail = 0;

void vita_port_play_sfx(uint32_t se_id) {
    if (se_id == 0) return;
    uint32_t h = __atomic_load_n(&g_sfx_head, __ATOMIC_RELAXED);
    uint32_t t = __atomic_load_n(&g_sfx_tail, __ATOMIC_ACQUIRE);
    if ((h - t) >= VITA_SFX_RING) return;
    __atomic_store_n(&g_sfx_ring[h & (VITA_SFX_RING - 1u)], se_id, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sfx_head, h + 1u, __ATOMIC_RELEASE);
}

uint32_t vita_port_take_sfx(void) {
    uint32_t t = __atomic_load_n(&g_sfx_tail, __ATOMIC_RELAXED);
    uint32_t h = __atomic_load_n(&g_sfx_head, __ATOMIC_ACQUIRE);
    if (t == h) return 0;
    uint32_t se = __atomic_load_n(&g_sfx_ring[t & (VITA_SFX_RING - 1u)], __ATOMIC_RELAXED);
    __atomic_store_n(&g_sfx_tail, t + 1u, __ATOMIC_RELEASE);
    return se;
}

// ---- Design Editor state ----
static volatile uint32_t g_design_seq = 0;
static VitaDesignState g_design_state = { 0 };
static volatile uint32_t g_design_zoom_x100 = 100u;

void vita_port_update_design_state(const VitaDesignState *st) {
    if (!st) return;
    uint32_t seq = __atomic_load_n(&g_design_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_design_seq, seq + 1u, __ATOMIC_RELEASE);
    g_design_state = *st;
    __atomic_store_n(&g_design_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_clear_design_state(void) {
    uint32_t seq = __atomic_load_n(&g_design_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_design_seq, seq + 1u, __ATOMIC_RELEASE);
    memset(&g_design_state, 0, sizeof(g_design_state));
    __atomic_store_n(&g_design_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_design_zoom_x100, 100u, __ATOMIC_RELAXED);
}

void vita_port_get_design_state(VitaDesignState *out) {
    if (!out) return;
    VitaDesignState tmp;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_design_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tmp = g_design_state;
        uint32_t s2 = __atomic_load_n(&g_design_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    *out = tmp;
}

void vita_port_set_design_zoom(float zoom) {
    if (zoom < 1.0f) zoom = 1.0f;
    if (zoom > 4.0f) zoom = 4.0f;
    __atomic_store_n(&g_design_zoom_x100, (uint32_t)(zoom * 100.0f + 0.5f), __ATOMIC_RELAXED);
}

float vita_port_get_design_zoom(void) {
    return (float)__atomic_load_n(&g_design_zoom_x100, __ATOMIC_RELAXED) * 0.01f;
}

// ---- Bedroom telephone & live face/tan changer state ----
static volatile uint32_t g_look_seq = 0;
static VitaLookState g_look_state = { 0 };
static volatile uint32_t g_look_req_seq = 0;
static volatile uint32_t g_look_req_ack = 0;
static volatile uint32_t g_look_req_packed = 0; // face | (tan << 8) | (shoes << 16) | (socks << 24)

void vita_port_set_phone_status(int phone_active, int on_call) {
    uint32_t seq = __atomic_load_n(&g_look_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_seq, seq + 1u, __ATOMIC_RELEASE);
    g_look_state.phone_active = phone_active ? 1u : 0u;
    g_look_state.on_call = on_call ? 1u : 0u;
    __atomic_store_n(&g_look_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_update_player_look(int valid, int gender, int face, int tan, int shoes, int socks) {
    if (face < 0) face = 0;
    if (face > 15) face = 15;
    if (tan < 0) tan = 0;
    if (tan > 7) tan = 7;
    if (shoes < 0 || shoes > 11) shoes = 0;
    if (socks < 0 || socks > 10) socks = 0;
    uint32_t seq = __atomic_load_n(&g_look_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_seq, seq + 1u, __ATOMIC_RELEASE);
    g_look_state.valid = valid ? 1u : 0u;
    g_look_state.gender = gender ? 1u : 0u;
    g_look_state.face = (uint8_t)face;
    g_look_state.tan = (uint8_t)tan;
    g_look_state.shoes = (uint8_t)shoes;
    g_look_state.socks = (uint8_t)socks;
    __atomic_store_n(&g_look_seq, seq + 2u, __ATOMIC_RELEASE);
}

void vita_port_get_look_state(VitaLookState *out) {
    if (!out) return;
    VitaLookState tmp;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_look_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tmp = g_look_state;
        uint32_t s2 = __atomic_load_n(&g_look_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    *out = tmp;
}

void vita_port_request_look_change(int face, int tan, int shoes, int socks) {
    if (face < 0) face = 0;
    if (face > 15) face = 15;
    if (tan < 0) tan = 0;
    if (tan > 7) tan = 7;
    if (shoes < 0 || shoes > 11) shoes = 0;
    if (socks < 0 || socks > 10) socks = 0;
    uint32_t packed = (uint32_t)face | ((uint32_t)tan << 8) |
                      ((uint32_t)shoes << 16) | ((uint32_t)socks << 24);
    __atomic_store_n(&g_look_req_packed, packed, __ATOMIC_RELAXED);
    uint32_t seq = __atomic_load_n(&g_look_req_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_req_seq, seq + 1u, __ATOMIC_RELEASE);
}

int vita_port_take_look_change(int *face, int *tan, int *shoes, int *socks) {
    uint32_t seq = __atomic_load_n(&g_look_req_seq, __ATOMIC_ACQUIRE);
    uint32_t ack = __atomic_load_n(&g_look_req_ack, __ATOMIC_RELAXED);
    if (seq == ack) return 0;
    uint32_t packed = __atomic_load_n(&g_look_req_packed, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_req_ack, seq, __ATOMIC_RELEASE);
    if (face) *face = (int)(packed & 0x0fu);
    if (tan) *tan = (int)((packed >> 8) & 0x07u);
    if (shoes) *shoes = (int)((packed >> 16) & 0x0fu);
    if (socks) *socks = (int)((packed >> 24) & 0x0fu);
    return 1;
}

#endif
