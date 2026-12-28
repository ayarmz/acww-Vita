#ifndef ACWW_VITA_PORT_H
#define ACWW_VITA_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VitaGameState {
    uint8_t scene_id;
    uint8_t is_outdoor;
    uint8_t camera_mode;
    uint8_t menu_open;
    uint8_t talk_active;
    uint8_t main_on_top;
    int16_t cam_pitch_offset;
    int16_t cam_yaw_offset;
} VitaGameState;

#define VITA_ACT_TOOL_PREV    (1u << 0)
#define VITA_ACT_TOOL_NEXT    (1u << 1)
#define VITA_ACT_TOOL_UNEQUIP (1u << 2)
#define VITA_ACT_EMOTE        (1u << 3)
#define VITA_ACT_PICKUP       (1u << 4)

void vita_port_set_stick(int rx, int ry);
void vita_port_get_stick(int *rx, int *ry);

void vita_port_set_lstick(int lx, int ly);
void vita_port_get_lstick(int *lx, int *ly);

void vita_port_set_run_held(int held);
int vita_port_get_run_held(void);

void vita_port_push_actions(uint32_t mask);
uint32_t vita_port_take_player_actions(void);
int vita_port_take_emote_action(void);
int vita_port_take_pickup_action(void);

void vita_port_set_new_leaf_mode(int enabled);
int vita_port_is_new_leaf_mode(void);

void vita_port_update_touch(int down, int x, int y);
void vita_port_reset_touch(void);
int vita_port_consume_touch(int *x, int *y);

void vita_port_set_fps(float fps);
float vita_port_get_fps(void);

void vita_port_set_sky_peek(int manual);
int vita_port_get_sky_peek(void);

// Slingshot sky view (set by the game while the shot animation runs) and the museum badge state
// (0 none, 1 not yet donated, 2 already donated), set by the pockets menu for the item under the cursor.
void vita_port_set_sling_sky(int on);
int vita_port_get_sling_sky(void);
void vita_port_set_museum_hint(int state);
int vita_port_get_museum_hint(void);
void vita_port_set_sub_peek_hide(int hide);
int vita_port_get_sub_peek_hide(void);

void vita_port_update_game_state(uint8_t scene_id, uint8_t is_outdoor, uint8_t camera_mode,
                                 uint8_t menu_open, uint8_t talk_active, uint8_t main_on_top,
                                 int16_t pitch_off, int16_t yaw_off);
void vita_port_get_game_state(VitaGameState *out);

typedef struct VitaHudRect {
    uint8_t active;
    uint16_t x0, y0, x1, y1; // clamped DS pixel rect [0..256, 0..192]
} VitaHudRect;

void vita_port_set_hud_rects(const VitaHudRect *clock_r, const VitaHudRect *wallet_r);
void vita_port_get_hud_rects(VitaHudRect *clock_r, VitaHudRect *wallet_r);
void vita_port_commit_hud_rects(void);
void vita_port_clear_hud_rects(void);
void vita_port_get_hw_hud_rects(VitaHudRect *clock_r, VitaHudRect *wallet_r);

void vita_port_set_iris_progress(int progress); // -1 = inactive, 0..0x1000 = open..closed
int vita_port_get_iris_progress(void);

// Cross-thread UI SFX queue (frontend -> game thread Snd_Update)
void vita_port_play_sfx(uint32_t se_id);
uint32_t vita_port_take_sfx(void);

// Design Editor (ov123 PatternEditorMenu) state for stick zoom & HUD
typedef struct VitaDesignState {
    uint8_t active;
    uint8_t cursor_x;     // 0..31
    uint8_t cursor_y;     // 0..31
    uint8_t cursor_mode;  // 0=tools, 1=colors, 2=canvas
    uint8_t tool;         // 0..11
    uint8_t color;        // 1..15
    uint8_t palette_idx;  // 0..15
    uint8_t confirming;   // 1 during Save/Quit confirmation
} VitaDesignState;

void vita_port_update_design_state(const VitaDesignState *st);
void vita_port_clear_design_state(void);
void vita_port_get_design_state(VitaDesignState *out);
void vita_port_set_design_zoom(float zoom);
float vita_port_get_design_zoom(void);

// Bedroom telephone & live face/tan changer state
typedef struct VitaLookState {
    uint8_t valid;         // 1 when a local/bedroom player record is available
    uint8_t phone_active;  // 1 when player is on or standing at bedroom telephone
    uint8_t on_call;       // 1 specifically while telephone dialogue/choice menu is open
    uint8_t gender;        // 0=boy, 1=girl
    uint8_t face;          // 0..15 (vanilla PlayerData::getFaceType)
    uint8_t tan;           // 0..7  (vanilla PlayerData::getTan)
    uint8_t shoes;         // 0..11 (0 = vanilla/default)
    uint8_t socks;         // 0..10 (0 = vanilla/default)
} VitaLookState;

void vita_port_set_phone_status(int phone_active, int on_call);
void vita_port_update_player_look(int valid, int gender, int face, int tan, int shoes, int socks);
void vita_port_get_look_state(VitaLookState *out);
void vita_port_request_look_change(int face, int tan, int shoes, int socks);
int vita_port_take_look_change(int *face, int *tan, int *shoes, int *socks);

// Ingame ACWW font (gFontA) reader for native Vita menu rendering
int vita_game_font_ready(void);
int vita_game_font_get_glyph(uint16_t cp, int *out_w, int *out_cw, int *out_ch,
                             uint8_t *out_bits, int max_bytes);

#ifdef __cplusplus
}
#endif

#endif // ACWW_VITA_PORT_H
