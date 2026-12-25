#ifndef ACWW_VITA_MENU_H
#define ACWW_VITA_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int vita_menu_is_open(void);
int vita_menu_is_look_open(void);
void vita_menu_open_look_changer(void);
void vita_menu_toggle(void);
void vita_menu_close(void);
void vita_menu_input(uint32_t buttons, uint32_t newly_pressed, int lx, int ly);
void vita_menu_render(void);
int vita_menu_take_restart_request(void);

#ifdef __cplusplus
}
#endif

#endif // ACWW_VITA_MENU_H
