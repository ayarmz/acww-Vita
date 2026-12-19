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

void vita_port_inc_touch_tick(void);
uint32_t vita_port_get_touch_tick(void);

void vita_port_set_fps(float fps);
float vita_port_get_fps(void);

void vita_port_set_sky_peek(int manual);
int vita_port_get_sky_peek(void);

void vita_port_update_game_state(uint8_t scene_id, uint8_t is_outdoor, uint8_t camera_mode,
                                 uint8_t menu_open, uint8_t talk_active, uint8_t main_on_top,
                                 int16_t pitch_off, int16_t yaw_off);
void vita_port_get_game_state(VitaGameState *out);

#ifdef __cplusplus
}
#endif

#endif // ACWW_VITA_PORT_H
