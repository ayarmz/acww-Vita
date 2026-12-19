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
static volatile uint32_t g_touch_tick = 0;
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

void vita_port_inc_touch_tick(void) {
    __atomic_fetch_add(&g_touch_tick, 1u, __ATOMIC_RELEASE);
}

uint32_t vita_port_get_touch_tick(void) {
    return __atomic_load_n(&g_touch_tick, __ATOMIC_ACQUIRE);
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

#endif
