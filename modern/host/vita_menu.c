#ifdef __vita__

#include "vita_menu.h"
#include "vita_config.h"
#include "vita_port.h"

#include <psp2/ctrl.h>
#include <stdio.h>
#include <string.h>

#ifdef ACWW_VITAGL_RENDER
#include <vitaGL.h>
#endif

extern int host_lang_get_mode(void);
extern volatile int g_vita_hwdiag_mode;

static volatile int g_menu_open = 0;
static volatile int g_menu_sel = 0;
static volatile int g_menu_dirty = 0;
static int g_rep_dir = 0;
static int g_rep_timer = 0;

static volatile int g_dt_open = 0;
static volatile int g_dt_sel = 0;
static volatile int g_dt_year = 2026;
static volatile int g_dt_month = 1;
static volatile int g_dt_day = 1;
static volatile int g_dt_hour = 12;
static volatile int g_dt_min = 0;
static volatile int g_restart_requested = 0;

enum {
    MENU_ROW_DISPLAY = 0,
    MENU_ROW_CONTROLS,
    MENU_ROW_SKY_LIFT,
    MENU_ROW_INVERT_Y,
    MENU_ROW_INTERP,
    MENU_ROW_FPS,
    MENU_ROW_HWDIAG,
    MENU_ROW_MENU_LANG,
    MENU_ROW_DS_LANG,
    MENU_ROW_DATETIME,
    MENU_ROW_SAVE,
    MENU_ROW_RESET,
    MENU_ROW_COUNT
};

enum {
    DT_ROW_YEAR = 0,
    DT_ROW_MONTH,
    DT_ROW_DAY,
    DT_ROW_HOUR,
    DT_ROW_MIN,
    DT_ROW_APPLY,
    DT_ROW_RESET_SYS,
    DT_ROW_BACK,
    DT_ROW_COUNT
};

static int is_on_title_screen(void) {
    VitaGameState gs;
    vita_port_get_game_state(&gs);
    return gs.scene_id == 0x2c;
}

int vita_menu_take_restart_request(void) {
    return __atomic_exchange_n(&g_restart_requested, 0, __ATOMIC_ACQ_REL);
}

int vita_menu_is_open(void) {
    return __atomic_load_n(&g_menu_open, __ATOMIC_ACQUIRE);
}

void vita_menu_close(void) {
    if (__atomic_load_n(&g_menu_dirty, __ATOMIC_ACQUIRE)) {
        vita_config_save();
        __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&g_dt_open, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_menu_open, 0, __ATOMIC_RELEASE);
    g_rep_dir = 0;
    g_rep_timer = 0;
}

void vita_menu_toggle(void) {
    if (vita_menu_is_open()) {
        vita_menu_close();
    } else {
        g_rep_dir = 0;
        g_rep_timer = 0;
        __atomic_store_n(&g_menu_open, 1, __ATOMIC_RELEASE);
    }
}

static int wrap_i(int v, int count) {
    v %= count;
    if (v < 0) v += count;
    return v;
}

static void dt_open_submenu(void) {
    VitaDateTime dt;
    if (!vita_rtc_get_effective_datetime(vita_config_get_boot_rtc_offset(), &dt)) {
        dt.year = 2026;
        dt.month = 1;
        dt.day = 1;
        dt.hour = 12;
        dt.minute = 0;
        dt.second = 0;
        dt.wday = 4;
    }
    __atomic_store_n(&g_dt_year, dt.year, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_month, dt.month, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_day, dt.day, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_hour, dt.hour, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_min, dt.minute, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_sel, DT_ROW_YEAR, __ATOMIC_RELAXED);
    g_rep_dir = 0;
    g_rep_timer = 0;
    __atomic_store_n(&g_dt_open, 1, __ATOMIC_RELEASE);
}

static void dt_adjust_field(int row, int delta) {
    int y = __atomic_load_n(&g_dt_year, __ATOMIC_RELAXED);
    int m = __atomic_load_n(&g_dt_month, __ATOMIC_RELAXED);
    int d = __atomic_load_n(&g_dt_day, __ATOMIC_RELAXED);
    int h = __atomic_load_n(&g_dt_hour, __ATOMIC_RELAXED);
    int mi = __atomic_load_n(&g_dt_min, __ATOMIC_RELAXED);

    switch (row) {
    case DT_ROW_YEAR:
        y = 2000 + wrap_i((y - 2000) + delta, 100);
        break;
    case DT_ROW_MONTH:
        m = 1 + wrap_i((m - 1) + delta, 12);
        break;
    case DT_ROW_DAY: {
        int dim = vita_rtc_days_in_month(y, m);
        d = 1 + wrap_i((d - 1) + delta, dim);
        break;
    }
    case DT_ROW_HOUR:
        h = wrap_i(h + delta, 24);
        break;
    case DT_ROW_MIN:
        mi = wrap_i(mi + delta, 60);
        break;
    default:
        return;
    }

    int maxd = vita_rtc_days_in_month(y, m);
    if (d > maxd) d = maxd;

    __atomic_store_n(&g_dt_year, y, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_month, m, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_day, d, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_hour, h, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dt_min, mi, __ATOMIC_RELAXED);
}

static void menu_adjust_row(int row, int delta) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    int changed = 1;
    switch (row) {
    case MENU_ROW_DISPLAY:
        cfg.layout_mode = wrap_i(cfg.layout_mode + delta, VITA_DISP_COUNT);
        break;
    case MENU_ROW_CONTROLS:
        cfg.control_scheme = wrap_i(cfg.control_scheme + delta, VITA_CTRL_COUNT);
        break;
    case MENU_ROW_SKY_LIFT:
        cfg.sky_pivot_lift ^= 1;
        break;
    case MENU_ROW_INVERT_Y:
        cfg.invert_cam_y ^= 1;
        break;
    case MENU_ROW_INTERP:
        cfg.interp_60fps ^= 1;
        break;
    case MENU_ROW_FPS:
        cfg.show_fps ^= 1;
        break;
    case MENU_ROW_HWDIAG: {
        int m = __atomic_load_n(&g_vita_hwdiag_mode, __ATOMIC_RELAXED);
        m = wrap_i(m + delta, 4);
        __atomic_store_n(&g_vita_hwdiag_mode, m, __ATOMIC_RELEASE);
        changed = 0;
        break;
    }
    case MENU_ROW_MENU_LANG:
        cfg.menu_lang ^= 1;
        break;
    case MENU_ROW_DS_LANG:
        cfg.ds_firmware_lang = 1 + wrap_i((cfg.ds_firmware_lang - 1) + delta, 5);
        break;
    default:
        changed = 0;
        break;
    }
    if (changed) {
        vita_config_set(&cfg);
        __atomic_store_n(&g_menu_dirty, 1, __ATOMIC_RELEASE);
    }
}

void vita_menu_input(uint32_t buttons, uint32_t newly_pressed, int lx, int ly) {
    if (!vita_menu_is_open()) return;

    int sel = __atomic_load_n(&g_menu_sel, __ATOMIC_RELAXED);

    int nav_dir = 0;
    if ((buttons & SCE_CTRL_UP) || ly < -60) nav_dir = -1;
    else if ((buttons & SCE_CTRL_DOWN) || ly > 60) nav_dir = 1;
    else if ((buttons & SCE_CTRL_LEFT) || lx < -60) nav_dir = -2;
    else if ((buttons & SCE_CTRL_RIGHT) || lx > 60) nav_dir = 2;

    int fire_dir = 0;
    if (newly_pressed & SCE_CTRL_UP)         { fire_dir = -1; g_rep_dir = -1; g_rep_timer = 18; }
    else if (newly_pressed & SCE_CTRL_DOWN)  { fire_dir =  1; g_rep_dir =  1; g_rep_timer = 18; }
    else if (newly_pressed & SCE_CTRL_LEFT)  { fire_dir = -2; g_rep_dir = -2; g_rep_timer = 18; }
    else if (newly_pressed & SCE_CTRL_RIGHT) { fire_dir =  2; g_rep_dir =  2; g_rep_timer = 18; }
    else if (nav_dir != 0) {
        if (nav_dir != g_rep_dir) {
            g_rep_dir = nav_dir;
            g_rep_timer = 18;
            fire_dir = nav_dir;
        } else if (--g_rep_timer <= 0) {
            g_rep_timer = 5;
            fire_dir = nav_dir;
        }
    } else {
        g_rep_dir = 0;
        g_rep_timer = 0;
    }

    if (__atomic_load_n(&g_dt_open, __ATOMIC_ACQUIRE)) {
        int dsel = __atomic_load_n(&g_dt_sel, __ATOMIC_RELAXED);
        if (fire_dir == -1) {
            dsel = wrap_i(dsel - 1, DT_ROW_COUNT);
            __atomic_store_n(&g_dt_sel, dsel, __ATOMIC_RELAXED);
        } else if (fire_dir == 1) {
            dsel = wrap_i(dsel + 1, DT_ROW_COUNT);
            __atomic_store_n(&g_dt_sel, dsel, __ATOMIC_RELAXED);
        } else if (fire_dir == -2) {
            dt_adjust_field(dsel, -1);
        } else if (fire_dir == 2) {
            dt_adjust_field(dsel, 1);
        }

        if (newly_pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
            int dir = (newly_pressed & SCE_CTRL_RTRIGGER) ? 1 : -1;
            int step = 1;
            if (dsel == DT_ROW_YEAR || dsel == DT_ROW_MIN) step = 10;
            else if (dsel == DT_ROW_DAY || dsel == DT_ROW_HOUR) step = 5;
            else if (dsel == DT_ROW_MONTH) step = 3;
            dt_adjust_field(dsel, dir * step);
        }

        if (newly_pressed & SCE_CTRL_CROSS) {
            if (dsel == DT_ROW_APPLY) {
                if (is_on_title_screen()) {
                    VitaDateTime sys;
                    if (vita_rtc_get_system_datetime(&sys)) {
                        VitaDateTime target;
                        target.year = __atomic_load_n(&g_dt_year, __ATOMIC_RELAXED);
                        target.month = __atomic_load_n(&g_dt_month, __ATOMIC_RELAXED);
                        target.day = __atomic_load_n(&g_dt_day, __ATOMIC_RELAXED);
                        target.hour = __atomic_load_n(&g_dt_hour, __ATOMIC_RELAXED);
                        target.minute = __atomic_load_n(&g_dt_min, __ATOMIC_RELAXED);
                        target.second = 0;
                        target.wday = 0;
                        int maxd = vita_rtc_days_in_month(target.year, target.month);
                        if (target.day > maxd) target.day = maxd;
                        int64_t offset = vita_rtc_datetime_to_epoch(&target) - vita_rtc_datetime_to_epoch(&sys);
                        vita_config_set_rtc_offset(offset);
                        __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
                        vita_menu_close();
                        __atomic_store_n(&g_restart_requested, 1, __ATOMIC_RELEASE);
                        return;
                    }
                }
            } else if (dsel == DT_ROW_RESET_SYS) {
                if (is_on_title_screen()) {
                    if (vita_config_get_boot_rtc_offset() != 0 || vita_config_get_rtc_offset() != 0) {
                        vita_config_set_rtc_offset(0);
                        __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
                        vita_menu_close();
                        __atomic_store_n(&g_restart_requested, 1, __ATOMIC_RELEASE);
                        return;
                    } else {
                        VitaDateTime sys;
                        if (vita_rtc_get_system_datetime(&sys)) {
                            __atomic_store_n(&g_dt_year, sys.year, __ATOMIC_RELAXED);
                            __atomic_store_n(&g_dt_month, sys.month, __ATOMIC_RELAXED);
                            __atomic_store_n(&g_dt_day, sys.day, __ATOMIC_RELAXED);
                            __atomic_store_n(&g_dt_hour, sys.hour, __ATOMIC_RELAXED);
                            __atomic_store_n(&g_dt_min, sys.minute, __ATOMIC_RELAXED);
                        }
                    }
                }
            } else if (dsel == DT_ROW_BACK) {
                __atomic_store_n(&g_dt_open, 0, __ATOMIC_RELEASE);
                g_rep_dir = 0;
                g_rep_timer = 0;
                return;
            } else {
                dt_adjust_field(dsel, 1);
            }
        } else if (newly_pressed & SCE_CTRL_CIRCLE) {
            __atomic_store_n(&g_dt_open, 0, __ATOMIC_RELEASE);
            g_rep_dir = 0;
            g_rep_timer = 0;
        } else if (newly_pressed & SCE_CTRL_START) {
            vita_menu_close();
        }
        return;
    }

    if (fire_dir == -1) {
        sel = wrap_i(sel - 1, MENU_ROW_COUNT);
        __atomic_store_n(&g_menu_sel, sel, __ATOMIC_RELAXED);
    } else if (fire_dir == 1) {
        sel = wrap_i(sel + 1, MENU_ROW_COUNT);
        __atomic_store_n(&g_menu_sel, sel, __ATOMIC_RELAXED);
    } else if (fire_dir == -2) {
        menu_adjust_row(sel, -1);
    } else if (fire_dir == 2) {
        if (sel == MENU_ROW_DATETIME) {
            if (is_on_title_screen()) {
                dt_open_submenu();
                return;
            }
        } else {
            menu_adjust_row(sel, 1);
        }
    }

    if (newly_pressed & SCE_CTRL_CROSS) {
        if (sel == MENU_ROW_DATETIME) {
            if (is_on_title_screen()) {
                dt_open_submenu();
                return;
            }
        } else if (sel == MENU_ROW_SAVE) {
            vita_config_save();
            __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
            vita_menu_close();
            return;
        } else if (sel == MENU_ROW_RESET) {
            VitaConfig cur, def;
            vita_config_get(&cur);
            vita_config_defaults(&def);
            def.rtc_offset_seconds = cur.rtc_offset_seconds;
            vita_config_set(&def);
            __atomic_store_n(&g_menu_dirty, 1, __ATOMIC_RELEASE);
        } else {
            menu_adjust_row(sel, 1);
        }
    } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
        vita_menu_close();
    }
}

#ifdef ACWW_VITAGL_RENDER

// Compact 8x8 bitmap font (ASCII 32..126, MSB = leftmost pixel, 8 bytes per glyph)
static const uint8_t kFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00}, // '!'
    {0x6C,0x6C,0x48,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, // '#'
    {0x18,0x3E,0x58,0x3C,0x1A,0x7C,0x18,0x00}, // '$'
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, // '%'
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, // '&'
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, // '''
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // '('
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // ')'
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // '*'
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, // ','
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // '.'
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, // '/'
    {0x7C,0xCE,0xDE,0xF6,0xE6,0xC6,0x7C,0x00}, // '0'
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, // '1'
    {0x7C,0xC6,0x0C,0x18,0x30,0x66,0xFE,0x00}, // '2'
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, // '3'
    {0x0C,0x1C,0x3C,0x6C,0xFE,0x0C,0x0C,0x00}, // '4'
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, // '5'
    {0x3C,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, // '6'
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, // '7'
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, // '8'
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, // '9'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // ':'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, // ';'
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // '<'
    {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00}, // '='
    {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0x00}, // '>'
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, // '?'
    {0x7C,0xC6,0xDE,0xDE,0xDC,0xC0,0x7E,0x00}, // '@'
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'A'
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, // 'B'
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, // 'C'
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, // 'D'
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, // 'E'
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, // 'F'
    {0x3C,0x66,0xC0,0xCE,0xC6,0x66,0x3E,0x00}, // 'G'
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'H'
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, // 'J'
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, // 'K'
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00}, // 'M'
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, // 'N'
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'O'
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, // 'P'
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, // 'Q'
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, // 'R'
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, // 'S'
    {0xFE,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'T'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'U'
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00}, // 'V'
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0xC6,0x6C,0x38,0x38,0x6C,0xC6,0xC6,0x00}, // 'X'
    {0x66,0x66,0x3C,0x18,0x18,0x18,0x3C,0x00}, // 'Y'
    {0xFE,0x86,0x0C,0x18,0x30,0x62,0xFE,0x00}, // 'Z'
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, // '['
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, // '\'
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, // ']'
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // '_'
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, // 'a'
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, // 'b'
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, // 'c'
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, // 'd'
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, // 'e'
    {0x38,0x6C,0x60,0xF8,0x60,0x60,0xF0,0x00}, // 'f'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x78}, // 'g'
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xE6,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x0C,0x00,0x1C,0x0C,0x0C,0xCC,0xCC,0x78}, // 'j'
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0x00}, // 'm'
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, // 'o'
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, // 'p'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, // 'q'
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, // 'r'
    {0x00,0x00,0x7E,0xC0,0x7C,0x06,0xFC,0x00}, // 's'
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, // 't'
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, // 'u'
    {0x00,0x00,0xC6,0xC6,0x6C,0x38,0x10,0x00}, // 'v'
    {0x00,0x00,0xC6,0xD6,0xD6,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, // 'x'
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0x7C}, // 'y'
    {0x00,0x00,0xFE,0x0C,0x38,0x60,0xFE,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, // '|'
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, // '}'
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}  // '~'
};

// Extra German glyphs at indices 95..101: ä ö ü Ä Ö Ü ß
static const uint8_t kFontDe[7][8] = {
    {0x6C,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, // ä
    {0x6C,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, // ö
    {0x6C,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, // ü
    {0x6C,0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0x00}, // Ä
    {0x6C,0x7C,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // Ö
    {0x6C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // Ü
    {0x78,0xCC,0xCC,0xD8,0xCC,0xCC,0xB8,0xC0}  // ß
};

static GLuint g_font_tex = 0;

static void ensure_font_tex(void) {
    if (g_font_tex) return;
    static uint32_t atlas[128 * 64];
    memset(atlas, 0, sizeof(atlas));
    for (int g = 0; g < 102; g++) {
        const uint8_t *rows = (g < 95) ? kFont8x8[g] : kFontDe[g - 95];
        int gx = (g & 15) * 8;
        int gy = (g >> 4) * 8;
        for (int y = 0; y < 8; y++) {
            uint8_t row = rows[y];
            for (int x = 0; x < 8; x++) {
                if (row & (0x80u >> x)) {
                    atlas[(gy + y) * 128 + (gx + x)] = 0xFFFFFFFFu;
                }
            }
        }
    }
    glGenTextures(1, &g_font_tex);
    glBindTexture(GL_TEXTURE_2D, g_font_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlas);
}

static void draw_rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const float vtx[8] = { x, y, x + w, y, x, y + h, x + w, y + h };
    const uint8_t col[16] = { r, g, b, a, r, g, b, a, r, g, b, a, r, g, b, a };
    glDisable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(2, GL_FLOAT, 0, vtx);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

static int next_glyph(const char **sp) {
    const unsigned char *s = (const unsigned char *)(*sp);
    unsigned char c = *s;
    if (!c) return -1;
    if (c == 0xC3u && s[1] != 0) {
        unsigned char c2 = s[1];
        *sp += 2;
        switch (c2) {
        case 0xA4u: return 95;  // ä
        case 0xB6u: return 96;  // ö
        case 0xBCu: return 97;  // ü
        case 0x84u: return 98;  // Ä
        case 0x96u: return 99;  // Ö
        case 0x9Cu: return 100; // Ü
        case 0x9Fu: return 101; // ß
        default: return '?' - 32;
        }
    }
    *sp += 1;
    if (c < 32 || c > 126) return '?' - 32;
    return (int)(c - 32);
}

static void draw_text(float x, float y, float scale, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char *txt) {
    if (!txt || !txt[0]) return;
    ensure_font_tex();
    float vtx[1024];
    float uv[1024];
    uint8_t col[2048];
    int nq = 0;
    const float adv = 8.0f * scale;
    const float du = 8.0f / 128.0f;
    const float dv = 8.0f / 64.0f;
    const char *p = txt;
    float cx = x;
    while (*p && nq < 85) {
        int gi = next_glyph(&p);
        if (gi < 0) break;
        if (gi != 0) {
            float u0 = (float)(gi & 15) * du;
            float v0 = (float)(gi >> 4) * dv;
            float u1 = u0 + du;
            float v1 = v0 + dv;
            float x0 = cx, y0 = y, x1 = cx + adv, y1 = y + adv;
            int vi = nq * 12;
            vtx[vi + 0] = x0; vtx[vi + 1] = y0;  uv[vi + 0] = u0; uv[vi + 1] = v0;
            vtx[vi + 2] = x1; vtx[vi + 3] = y0;  uv[vi + 2] = u1; uv[vi + 3] = v0;
            vtx[vi + 4] = x0; vtx[vi + 5] = y1;  uv[vi + 4] = u0; uv[vi + 5] = v1;
            vtx[vi + 6] = x1; vtx[vi + 7] = y0;  uv[vi + 6] = u1; uv[vi + 7] = v0;
            vtx[vi + 8] = x0; vtx[vi + 9] = y1;  uv[vi + 8] = u0; uv[vi + 9] = v1;
            vtx[vi + 10] = x1; vtx[vi + 11] = y1; uv[vi + 10] = u1; uv[vi + 11] = v1;
            int ci = nq * 24;
            for (int k = 0; k < 6; k++) {
                col[ci + k * 4 + 0] = r;
                col[ci + k * 4 + 1] = g;
                col[ci + k * 4 + 2] = b;
                col[ci + k * 4 + 3] = a;
            }
            nq++;
        }
        cx += adv;
    }
    if (nq == 0) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, g_font_tex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, 0, vtx);
    glTexCoordPointer(2, GL_FLOAT, 0, uv);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLES, 0, nq * 6);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_TEXTURE_2D);
}

static void draw_text_shadow(float x, float y, float scale, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char *txt) {
    draw_text(x + 2.0f, y + 2.0f, scale, 18, 22, 16, (uint8_t)(a * 3 / 4), txt);
    draw_text(x, y, scale, r, g, b, a, txt);
}

void vita_menu_render(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    const int open = vita_menu_is_open();
    if (!open && !cfg.show_fps) return;

    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 960.0, 544.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    if (cfg.show_fps) {
        char fbuf[32];
        snprintf(fbuf, sizeof(fbuf), "FPS: %.1f", (double)vita_port_get_fps());
        draw_rect(12.0f, 10.0f, 148.0f, 26.0f, 16, 28, 20, 190);
        draw_text_shadow(20.0f, 15.0f, 2.0f, 230, 248, 195, 255, fbuf);
    }

    if (open) {
        const int de = (cfg.menu_lang == 0);
        const int dt_open = __atomic_load_n(&g_dt_open, __ATOMIC_ACQUIRE);
        const int on_title = is_on_title_screen();

        // Dim full 960x544 background
        draw_rect(0.0f, 0.0f, 960.0f, 544.0f, 8, 12, 10, 168);

        // ACWW-inspired warm cream card with leaf-green header
        const float px = 80.0f, py = 32.0f, pw = 800.0f, ph = 480.0f;
        draw_rect(px - 6.0f, py - 6.0f, pw + 12.0f, ph + 12.0f, 12, 20, 14, 150);
        draw_rect(px - 3.0f, py - 3.0f, pw + 6.0f, ph + 6.0f, 118, 178, 92, 245);
        draw_rect(px, py, pw, ph, 247, 241, 218, 248);
        draw_rect(px, py, pw, 48.0f, 76, 148, 72, 255);

        if (dt_open) {
            draw_text_shadow(px + 24.0f, py + 14.0f, 2.25f, 255, 252, 232, 255,
                             de ? "Datum & Uhrzeit (Zeitreise)" : "Date & Time (Time Travel)");

            static const char *kWdayDe[7] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
            static const char *kWdayEn[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

            VitaDateTime eff, sys;
            const int64_t boot_off = vita_config_get_boot_rtc_offset();
            const int eff_ok = vita_rtc_get_effective_datetime(boot_off, &eff);
            const int sys_ok = vita_rtc_get_system_datetime(&sys);

            draw_rect(px + 20.0f, py + 58.0f, pw - 40.0f, 58.0f, 235, 229, 203, 255);
            char info1[96], info2[96];
            if (eff_ok) {
                int wd = (eff.wday >= 0 && eff.wday <= 6) ? eff.wday : 0;
                snprintf(info1, sizeof(info1),
                         de ? "Ingame: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]"
                            : "In-Game: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
                         eff.year, eff.month, eff.day,
                         de ? kWdayDe[wd] : kWdayEn[wd],
                         eff.hour, eff.minute, eff.second,
                         boot_off == 0 ? "System" : "Offset");
            } else {
                snprintf(info1, sizeof(info1), de ? "Ingame: unbekannt" : "In-Game: unknown");
            }
            if (sys_ok) {
                snprintf(info2, sizeof(info2),
                         de ? "Vita-Systemzeit: %04d-%02d-%02d %02d:%02d:%02d"
                            : "Vita System Time: %04d-%02d-%02d %02d:%02d:%02d",
                         sys.year, sys.month, sys.day,
                         sys.hour, sys.minute, sys.second);
            } else {
                snprintf(info2, sizeof(info2), de ? "Vita-Systemzeit: unbekannt" : "Vita System Time: unknown");
            }
            draw_text(px + 34.0f, py + 68.0f, 1.55f, 44, 82, 38, 255, info1);
            draw_text(px + 34.0f, py + 92.0f, 1.45f, 102, 92, 74, 255, info2);

            const int dsel = __atomic_load_n(&g_dt_sel, __ATOMIC_ACQUIRE);
            const int dy = __atomic_load_n(&g_dt_year, __ATOMIC_RELAXED);
            const int dm = __atomic_load_n(&g_dt_month, __ATOMIC_RELAXED);
            const int dd = __atomic_load_n(&g_dt_day, __ATOMIC_RELAXED);
            const int dh = __atomic_load_n(&g_dt_hour, __ATOMIC_RELAXED);
            const int dmi = __atomic_load_n(&g_dt_min, __ATOMIC_RELAXED);
            const int dim = vita_rtc_days_in_month(dy, dm);

            const float dy0 = py + 128.0f;
            const float dh_row = 34.0f;
            for (int i = 0; i < DT_ROW_COUNT; i++) {
                float ry = dy0 + (float)i * dh_row;
                const int active = (i == dsel);
                if (active) {
                    draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, dh_row - 3.0f, 215, 236, 176, 255);
                    draw_rect(px + 14.0f, ry - 2.0f, 6.0f, dh_row - 3.0f, 68, 142, 66, 255);
                }

                const char *lbl = "";
                char raw_val[48];
                raw_val[0] = '\0';
                switch (i) {
                case DT_ROW_YEAR:
                    lbl = de ? "Jahr" : "Year";
                    snprintf(raw_val, sizeof(raw_val), "%04d", dy);
                    break;
                case DT_ROW_MONTH:
                    lbl = de ? "Monat" : "Month";
                    snprintf(raw_val, sizeof(raw_val), "%02d", dm);
                    break;
                case DT_ROW_DAY:
                    lbl = de ? "Tag" : "Day";
                    snprintf(raw_val, sizeof(raw_val), "%02d / %02d", dd, dim);
                    break;
                case DT_ROW_HOUR:
                    lbl = de ? "Stunde" : "Hour";
                    snprintf(raw_val, sizeof(raw_val), "%02d", dh);
                    break;
                case DT_ROW_MIN:
                    lbl = de ? "Minute" : "Minute";
                    snprintf(raw_val, sizeof(raw_val), "%02d", dmi);
                    break;
                case DT_ROW_APPLY:
                    lbl = de ? "[ Anwenden & Neustarten ]" : "[ Apply & Restart ]";
                    break;
                case DT_ROW_RESET_SYS:
                    lbl = de ? "[ Auf Vita-Systemzeit zurücksetzen ]" : "[ Reset to Vita System Time ]";
                    break;
                case DT_ROW_BACK:
                    lbl = de ? "[ Zurück ]" : "[ Back ]";
                    break;
                }

                const uint8_t lr = active ? 32 : 76;
                const uint8_t lg = active ? 72 : 66;
                const uint8_t lb = active ? 28 : 52;
                draw_text(px + 26.0f, ry + 9.0f, 1.75f, lr, lg, lb, 255, lbl);
                if (raw_val[0]) {
                    char vbuf[64];
                    if (active) snprintf(vbuf, sizeof(vbuf), "< %s >", raw_val);
                    else snprintf(vbuf, sizeof(vbuf), "%s", raw_val);
                    draw_text(px + 392.0f, ry + 9.0f, 1.75f,
                              active ? 36 : 92, active ? 105 : 88, active ? 34 : 72, 255, vbuf);
                }
            }

            draw_rect(px, py + ph - 60.0f, pw, 60.0f, 232, 224, 196, 255);
            draw_text(px + 20.0f, py + ph - 50.0f, 1.35f, 112, 98, 76, 255,
                      de ? "Startet im Title Screen sauber neu (100% Vanilla-.sav)"
                         : "Cleanly restarts from Title Screen (100% vanilla .sav)");
            draw_text(px + 20.0f, py + ph - 28.0f, 1.25f, 64, 96, 56, 255,
                      de ? "D-Pad: Ändern  L/R: Schnell  X: OK  O: Zurück"
                         : "D-Pad: Adjust  L/R: Fast step  X: OK  O: Back");
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            return;
        }

        const int sel = __atomic_load_n(&g_menu_sel, __ATOMIC_ACQUIRE);

        draw_text_shadow(px + 24.0f, py + 14.0f, 2.25f, 255, 252, 232, 255,
                         de ? "ACWW Vita-Port Optionen" : "ACWW Vita Port Options");

        static const char *kDispDe[4] = {
            "Single Auto (600x450)",
            "Single Auto (724x544)",
            "Single + PiP",
            "Side-by-Side"
        };
        static const char *kDispEn[4] = {
            "Single Auto (600x450)",
            "Single Auto (724x544)",
            "Single + PiP",
            "Side-by-Side"
        };
        static const char *kGameLangsDe[5] = {
            "Englisch (ENG)", "Französisch (FRN)", "Deutsch (GER)",
            "Italienisch (ITA)", "Spanisch (SPN)"
        };
        static const char *kGameLangsEn[5] = {
            "English (ENG)", "French (FRN)", "German (GER)",
            "Italian (ITA)", "Spanish (SPN)"
        };

        static const char *kHwDiagModes[4] = {
            "0: Baseline",
            "1: NoDiscard",
            "2: RGBA8",
            "3: Both"
        };

        char dt_val[48];
        {
            VitaDateTime eff;
            if (vita_rtc_get_effective_datetime(vita_config_get_boot_rtc_offset(), &eff)) {
                snprintf(dt_val, sizeof(dt_val), "%04d-%02d-%02d %02d:%02d",
                         eff.year, eff.month, eff.day, eff.hour, eff.minute);
            } else {
                snprintf(dt_val, sizeof(dt_val), "----");
            }
        }

        const float row_y0 = py + 56.0f;
        const float row_h = 29.5f;
        for (int i = 0; i < MENU_ROW_COUNT; i++) {
            float ry = row_y0 + (float)i * row_h;
            const int active = (i == sel);
            if (active) {
                draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, row_h - 3.0f, 215, 236, 176, 255);
                draw_rect(px + 14.0f, ry - 2.0f, 6.0f, row_h - 3.0f, 68, 142, 66, 255);
            }

            const char *lbl = "";
            const char *val = "";
            int greyed = 0;
            switch (i) {
            case MENU_ROW_DISPLAY:
                lbl = de ? "Anzeigemodus" : "Display Mode";
                val = de ? kDispDe[cfg.layout_mode] : kDispEn[cfg.layout_mode];
                break;
            case MENU_ROW_CONTROLS:
                lbl = de ? "Steuerung" : "Controls";
                val = (cfg.control_scheme == VITA_CTRL_NEW_LEAF)
                    ? "New Leaf (Vita)"
                    : (de ? "Klassisch (DS)" : "Classic (DS)");
                break;
            case MENU_ROW_SKY_LIFT:
                lbl = de ? "Sky-Kamera Pivot anheben" : "Sky Camera Pivot Lift";
                val = cfg.sky_pivot_lift ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case MENU_ROW_INVERT_Y:
                lbl = de ? "Rechter Stick Y invert." : "Invert Right Stick Y";
                val = cfg.invert_cam_y ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case MENU_ROW_INTERP:
                lbl = de ? "60-FPS-Interpolation" : "60 FPS Interpolation";
                val = cfg.interp_60fps ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case MENU_ROW_FPS:
                lbl = de ? "FPS-Anzeige" : "FPS Overlay";
                val = cfg.show_fps ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case MENU_ROW_HWDIAG: {
                int hm = __atomic_load_n(&g_vita_hwdiag_mode, __ATOMIC_RELAXED);
                if (hm < 0 || hm > 3) hm = 0;
                lbl = "HW-Diag (Temp)";
                val = kHwDiagModes[hm];
                break;
            }
            case MENU_ROW_MENU_LANG:
                lbl = de ? "Menü-Sprache" : "Menu Language";
                val = (cfg.menu_lang == 0) ? "Deutsch" : "English";
                break;
            case MENU_ROW_DS_LANG: {
                int lidx = cfg.ds_firmware_lang - 1;
                if (lidx < 0) lidx = 0;
                if (lidx > 4) lidx = 4;
                lbl = de ? "Spielsprache*" : "Game Language*";
                val = de ? kGameLangsDe[lidx] : kGameLangsEn[lidx];
                break;
            }
            case MENU_ROW_DATETIME:
                lbl = de ? "Datum & Uhrzeit" : "Date & Time";
                val = dt_val;
                greyed = !on_title;
                break;
            case MENU_ROW_SAVE:
                lbl = de ? "[ Speichern & Schließen ]" : "[ Save & Close ]";
                val = "";
                break;
            case MENU_ROW_RESET:
                lbl = de ? "[ Standardwerte laden ]" : "[ Reset Defaults ]";
                val = "";
                break;
            }

            uint8_t lr = active ? 32 : 76;
            uint8_t lg = active ? 72 : 66;
            uint8_t lb = active ? 28 : 52;
            uint8_t vr = active ? 36 : 92;
            uint8_t vg = active ? 105 : 88;
            uint8_t vb = active ? 34 : 72;
            if (greyed) {
                lr = vr = 148;
                lg = vg = 140;
                lb = vb = 124;
            }
            draw_text(px + 26.0f, ry + 7.5f, 1.70f, lr, lg, lb, 255, lbl);
            if (val[0]) {
                char vbuf[64];
                if (i == MENU_ROW_DATETIME) {
                    if (active && on_title) snprintf(vbuf, sizeof(vbuf), "%s [X]", val);
                    else snprintf(vbuf, sizeof(vbuf), "%s", val);
                } else {
                    if (active) snprintf(vbuf, sizeof(vbuf), "< %s >", val);
                    else snprintf(vbuf, sizeof(vbuf), "%s", val);
                }
                draw_text(px + 392.0f, ry + 7.5f, 1.70f, vr, vg, vb, 255, vbuf);
            }
        }

        // Footer notes & controls
        draw_rect(px, py + ph - 60.0f, pw, 60.0f, 232, 224, 196, 255);
        {
            const int needs_restart = vita_config_lang_needs_restart();
            const int lmode = host_lang_get_mode();
            const char *note = "";
            uint8_t nr = 112, ng = 98, nb = 76;
            if (sel == MENU_ROW_DATETIME && !on_title) {
                nr = 190; ng = 62; nb = 24;
                note = de ? "Datum & Uhrzeit nur im Title Screen änderbar (erst speichern!)"
                          : "Date & Time editable on Title Screen only (save first!)";
            } else if (needs_restart) {
                nr = 190; ng = 62; nb = 24;
                note = de ? "*Sprache geändert - bitte Spiel neu starten!"
                          : "*Language changed - please restart the game!";
            } else if (lmode == 1) {
                note = de ? "*PAL-ROM erkannt - Sprachwechsel erst nach Neustart"
                          : "*PAL ROM detected - restart required after change";
            } else if (lmode == 2) {
                note = de ? "*US + lang.nds - Sprachwechsel erst nach Neustart"
                          : "*US + lang.nds - restart required after change";
            } else {
                note = de ? "*US-ROM (nur EN) - PAL-ROM als rom.nds nutzen"
                          : "*US ROM (EN only) - use PAL ROM as rom.nds";
            }
            draw_text(px + 20.0f, py + ph - 50.0f, 1.375f, nr, ng, nb, 255, note);
        }
        draw_text(px + 20.0f, py + ph - 28.0f, 1.25f, 64, 96, 56, 255,
                  de ? "D-Pad: Wählen  Links/Rechts: Ändern  X: OK  O/Select: Schließen"
                     : "D-Pad: Select  Left/Right: Change  X: OK  O/Select: Close");
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
}

#else

void vita_menu_render(void) {}

#endif

#endif
