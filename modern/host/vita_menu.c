#ifdef __vita__

#include "vita_menu.h"
#include "vita_config.h"
#include "vita_port.h"
#include "vita_perf.h"

#include <psp2/ctrl.h>
#include <stdio.h>
#include <string.h>

#ifdef ACWW_VITAGL_RENDER
#include <vitaGL.h>
#endif

extern int host_lang_get_mode(void);

// ACWW UI sound effects (played via game thread Snd_Update)
#define ACWW_SE_OPEN   0x4au
#define ACWW_SE_CLOSE  0x4bu
#define ACWW_SE_CURSOR 3u
#define ACWW_SE_OK     1u
#define ACWW_SE_CANCEL 2u

enum {
    TAB_STANDARD = 0,
    TAB_QOL = 1,
    TAB_LOOK = 2,
    TAB_DATETIME = 3,
    TAB_COUNT = 4
};

enum {
    STD_ROW_DISPLAY = 0,
    STD_ROW_CONTROLS,
    STD_ROW_SKY_LIFT,
    STD_ROW_INVERT_Y,
    STD_ROW_INTERP,
    STD_ROW_MSAA,
    STD_ROW_FPS,
    STD_ROW_MENU_LANG,
    STD_ROW_DS_LANG,
    STD_ROW_SAVE,
    STD_ROW_RESET,
    STD_ROW_COUNT
};

enum {
    QOL_ROW_DESIGN = 0,
    QOL_ROW_OUTDOOR_FTR,
    QOL_ROW_SLING_SKY,
    QOL_ROW_MUSEUM_HINT,
    QOL_ROW_TOOL_SHAKE,
    QOL_ROW_NOOK_SOLO,
    QOL_ROW_MUSEUM_BULK,
    QOL_ROW_NO_RESETTI,
    QOL_ROW_BELL_STACK,
    QOL_ROW_MONKEYS,
    QOL_ROW_PATTERN_ALPHA,
    QOL_ROW_COUNT
};

enum {
    DT_ROW_YEAR = 0,
    DT_ROW_MONTH,
    DT_ROW_DAY,
    DT_ROW_HOUR,
    DT_ROW_MIN,
    DT_ROW_APPLY,
    DT_ROW_RESET_SYS,
    DT_ROW_COUNT
};

enum {
    LOOK_ROW_BOY = 0,
    LOOK_ROW_GIRL,
    LOOK_ROW_TAN,
    LOOK_ROW_COUNT
};

static volatile int g_menu_open = 0;
static volatile int g_look_open = 0;
static volatile int g_menu_tab = TAB_STANDARD;
static volatile int g_tab_sel[TAB_COUNT] = { 0, 0, 0, 0 };
static volatile int g_menu_dirty = 0;
static int g_rep_dir = 0;
static int g_rep_timer = 0;

static volatile int g_dt_year = 2026;
static volatile int g_dt_month = 1;
static volatile int g_dt_day = 1;
static volatile int g_dt_hour = 12;
static volatile int g_dt_min = 0;
static volatile int g_restart_requested = 0;

static volatile int g_look_sel = 0;
static volatile int g_look_face = 0;
static volatile int g_look_tan = 0;
static volatile int g_look_last_boy = 0;
static volatile int g_look_last_girl = 0;
static int g_look_orig_face = 0;
static int g_look_orig_tan = 0;
static uint32_t g_ui_tick = 0;

static int is_on_title_screen(void) {
    VitaGameState gs;
    vita_port_get_game_state(&gs);
    return gs.scene_id == 0x2c;
}

static int wrap_i(int v, int count) {
    v %= count;
    if (v < 0) v += count;
    return v;
}

static void dt_sync_from_clock(void) {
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
}

static void look_sync_from_state(void) {
    VitaLookState lk;
    vita_port_get_look_state(&lk);
    if (!lk.valid) return;
    int f = (int)lk.face;
    int t = (int)lk.tan;
    if (f < 0) f = 0;
    if (f > 15) f = 15;
    if (t < 0) t = 0;
    if (t > 7) t = 7;
    __atomic_store_n(&g_look_face, f, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_tan, t, __ATOMIC_RELAXED);
    if (f < 8) __atomic_store_n(&g_look_last_boy, f, __ATOMIC_RELAXED);
    else __atomic_store_n(&g_look_last_girl, f - 8, __ATOMIC_RELAXED);
}

static int tab_row_count(int tab) {
    switch (tab) {
    case TAB_STANDARD: return STD_ROW_COUNT;
    case TAB_QOL:      return QOL_ROW_COUNT;
    case TAB_LOOK:     return LOOK_ROW_COUNT;
    case TAB_DATETIME: return DT_ROW_COUNT;
    default:           return STD_ROW_COUNT;
    }
}

int vita_menu_take_restart_request(void) {
    return __atomic_exchange_n(&g_restart_requested, 0, __ATOMIC_ACQ_REL);
}

int vita_menu_is_open(void) {
    return __atomic_load_n(&g_menu_open, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&g_look_open, __ATOMIC_ACQUIRE);
}

int vita_menu_is_look_open(void) {
    return __atomic_load_n(&g_look_open, __ATOMIC_ACQUIRE);
}

void vita_menu_open_look_changer(void) {
    VitaLookState lk;
    vita_port_get_look_state(&lk);
    if (!lk.valid) return;
    g_look_orig_face = (int)lk.face;
    g_look_orig_tan = (int)lk.tan;
    __atomic_store_n(&g_look_face, g_look_orig_face, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_tan, g_look_orig_tan, __ATOMIC_RELAXED);
    if (g_look_orig_face < 8) {
        __atomic_store_n(&g_look_last_boy, g_look_orig_face, __ATOMIC_RELAXED);
        __atomic_store_n(&g_look_sel, LOOK_ROW_BOY, __ATOMIC_RELAXED);
    } else {
        __atomic_store_n(&g_look_last_girl, g_look_orig_face - 8, __ATOMIC_RELAXED);
        __atomic_store_n(&g_look_sel, LOOK_ROW_GIRL, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_menu_open, 0, __ATOMIC_RELEASE);
    g_rep_dir = 0;
    g_rep_timer = 0;
    __atomic_store_n(&g_look_open, 1, __ATOMIC_RELEASE);
    vita_port_play_sfx(ACWW_SE_OPEN);
}

void vita_menu_close(void) {
    const int was_open = vita_menu_is_open();
    if (__atomic_load_n(&g_menu_dirty, __ATOMIC_ACQUIRE)) {
        vita_config_save();
        __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&g_look_open, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_menu_open, 0, __ATOMIC_RELEASE);
    g_rep_dir = 0;
    g_rep_timer = 0;
    if (was_open) {
        vita_port_play_sfx(ACWW_SE_CLOSE);
    }
}

void vita_menu_toggle(void) {
    if (vita_menu_is_open()) {
        vita_menu_close();
    } else {
        g_rep_dir = 0;
        g_rep_timer = 0;
        int cur_tab = __atomic_load_n(&g_menu_tab, __ATOMIC_RELAXED);
        if (cur_tab == TAB_DATETIME) {
            dt_sync_from_clock();
        } else if (cur_tab == TAB_LOOK) {
            look_sync_from_state();
        }
        __atomic_store_n(&g_menu_open, 1, __ATOMIC_RELEASE);
#ifdef ACWW_VITA_PERF_LOG
        vita_perf_flush_async();
#endif
        vita_port_play_sfx(ACWW_SE_OPEN);
    }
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
    vita_port_play_sfx(ACWW_SE_CURSOR);
}

static void std_adjust_row(int row, int delta) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    int changed = 1;
    switch (row) {
    case STD_ROW_DISPLAY:
        cfg.layout_mode = wrap_i(cfg.layout_mode + delta, VITA_DISP_COUNT);
        break;
    case STD_ROW_CONTROLS:
        cfg.control_scheme = wrap_i(cfg.control_scheme + delta, VITA_CTRL_COUNT);
        break;
    case STD_ROW_SKY_LIFT:
        cfg.sky_pivot_lift ^= 1;
        break;
    case STD_ROW_INVERT_Y:
        cfg.invert_cam_y ^= 1;
        break;
    case STD_ROW_INTERP:
        cfg.interp_60fps ^= 1;
        break;
    case STD_ROW_MSAA:
        cfg.msaa_mode = wrap_i(cfg.msaa_mode + delta, VITA_MSAA_COUNT);
        break;
    case STD_ROW_FPS:
        cfg.show_fps ^= 1;
        break;
    case STD_ROW_MENU_LANG:
        cfg.menu_lang ^= 1;
        break;
    case STD_ROW_DS_LANG:
        cfg.ds_firmware_lang = 1 + wrap_i((cfg.ds_firmware_lang - 1) + delta, 5);
        break;
    default:
        changed = 0;
        break;
    }
    if (changed) {
        vita_config_set(&cfg);
        __atomic_store_n(&g_menu_dirty, 1, __ATOMIC_RELEASE);
        vita_port_play_sfx(ACWW_SE_CURSOR);
    }
}

static void qol_adjust_row(int row) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    int changed = 1;
    switch (row) {
    case QOL_ROW_DESIGN:
        cfg.design_enhancements ^= 1;
        break;
    case QOL_ROW_OUTDOOR_FTR:
        cfg.qol_outdoor_ftr ^= 1;
        break;
    case QOL_ROW_SLING_SKY:
        cfg.qol_sling_sky ^= 1;
        break;
    case QOL_ROW_MUSEUM_HINT:
        cfg.qol_museum_hint ^= 1;
        break;
    case QOL_ROW_TOOL_SHAKE:
        cfg.qol_tool_shake ^= 1;
        break;
    case QOL_ROW_NOOK_SOLO:
        cfg.qol_nook_solo ^= 1;
        break;
    case QOL_ROW_MUSEUM_BULK:
        cfg.qol_museum_bulk ^= 1;
        break;
    case QOL_ROW_NO_RESETTI:
        cfg.qol_no_resetti ^= 1;
        break;
    case QOL_ROW_BELL_STACK:
        cfg.qol_bell_stack ^= 1;
        break;
    case QOL_ROW_MONKEYS:
        cfg.qol_monkeys ^= 1;
        break;
    case QOL_ROW_PATTERN_ALPHA:
        cfg.qol_pattern_alpha ^= 1;
        break;
    default:
        changed = 0;
        break;
    }
    if (changed) {
        vita_config_set(&cfg);
        __atomic_store_n(&g_menu_dirty, 1, __ATOMIC_RELEASE);
        vita_port_play_sfx(ACWW_SE_CURSOR);
    }
}

static void look_adjust_row(int row, int delta) {
    int f = __atomic_load_n(&g_look_face, __ATOMIC_RELAXED);
    int t = __atomic_load_n(&g_look_tan, __ATOMIC_RELAXED);
    if (row == LOOK_ROW_BOY) {
        if (f >= 8) {
            f = __atomic_load_n(&g_look_last_boy, __ATOMIC_RELAXED);
        } else {
            f = wrap_i(f + delta, 8);
            __atomic_store_n(&g_look_last_boy, f, __ATOMIC_RELAXED);
        }
    } else if (row == LOOK_ROW_GIRL) {
        if (f < 8) {
            f = 8 + __atomic_load_n(&g_look_last_girl, __ATOMIC_RELAXED);
        } else {
            int gi = wrap_i((f - 8) + delta, 8);
            __atomic_store_n(&g_look_last_girl, gi, __ATOMIC_RELAXED);
            f = 8 + gi;
        }
    } else if (row == LOOK_ROW_TAN) {
        t = wrap_i(t + delta, 8);
    } else {
        return;
    }
    __atomic_store_n(&g_look_face, f, __ATOMIC_RELAXED);
    __atomic_store_n(&g_look_tan, t, __ATOMIC_RELAXED);
    vita_port_request_look_change(f, t);
    vita_port_play_sfx(ACWW_SE_CURSOR);
}

void vita_menu_input(uint32_t buttons, uint32_t newly_pressed, int lx, int ly) {
    if (!vita_menu_is_open()) return;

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

    // Live-preview Face & Tan overlay at the bedroom telephone
    if (__atomic_load_n(&g_look_open, __ATOMIC_ACQUIRE)) {
        int lsel = __atomic_load_n(&g_look_sel, __ATOMIC_RELAXED);
        if (fire_dir == -1) {
            lsel = wrap_i(lsel - 1, LOOK_ROW_COUNT);
            __atomic_store_n(&g_look_sel, lsel, __ATOMIC_RELAXED);
            vita_port_play_sfx(ACWW_SE_CURSOR);
        } else if (fire_dir == 1) {
            lsel = wrap_i(lsel + 1, LOOK_ROW_COUNT);
            __atomic_store_n(&g_look_sel, lsel, __ATOMIC_RELAXED);
            vita_port_play_sfx(ACWW_SE_CURSOR);
        } else if (fire_dir == -2) {
            look_adjust_row(lsel, -1);
        } else if (fire_dir == 2) {
            look_adjust_row(lsel, 1);
        }

        if (newly_pressed & SCE_CTRL_TRIANGLE) {
            __atomic_store_n(&g_look_face, g_look_orig_face, __ATOMIC_RELAXED);
            __atomic_store_n(&g_look_tan, g_look_orig_tan, __ATOMIC_RELAXED);
            vita_port_request_look_change(g_look_orig_face, g_look_orig_tan);
            vita_port_play_sfx(ACWW_SE_CANCEL);
        } else if (newly_pressed & SCE_CTRL_CROSS) {
            __atomic_store_n(&g_look_open, 0, __ATOMIC_RELEASE);
            vita_port_play_sfx(ACWW_SE_OK);
        } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            __atomic_store_n(&g_look_face, g_look_orig_face, __ATOMIC_RELAXED);
            __atomic_store_n(&g_look_tan, g_look_orig_tan, __ATOMIC_RELAXED);
            vita_port_request_look_change(g_look_orig_face, g_look_orig_tan);
            __atomic_store_n(&g_look_open, 0, __ATOMIC_RELEASE);
            vita_port_play_sfx(ACWW_SE_CANCEL);
        }
        return;
    }

    // Main tabbed Vita menu: L / R always switch tabs
    int tab = __atomic_load_n(&g_menu_tab, __ATOMIC_RELAXED);
    if (newly_pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
        int dir = (newly_pressed & SCE_CTRL_RTRIGGER) ? 1 : -1;
        tab = wrap_i(tab + dir, TAB_COUNT);
        __atomic_store_n(&g_menu_tab, tab, __ATOMIC_RELEASE);
        if (tab == TAB_DATETIME) {
            dt_sync_from_clock();
        } else if (tab == TAB_LOOK) {
            look_sync_from_state();
        }
        g_rep_dir = 0;
        g_rep_timer = 0;
        vita_port_play_sfx(ACWW_SE_CURSOR);
        return;
    }

    int sel = __atomic_load_n(&g_tab_sel[tab], __ATOMIC_RELAXED);
    int rcnt = tab_row_count(tab);
    if (fire_dir == -1) {
        sel = wrap_i(sel - 1, rcnt);
        __atomic_store_n(&g_tab_sel[tab], sel, __ATOMIC_RELAXED);
        vita_port_play_sfx(ACWW_SE_CURSOR);
    } else if (fire_dir == 1) {
        sel = wrap_i(sel + 1, rcnt);
        __atomic_store_n(&g_tab_sel[tab], sel, __ATOMIC_RELAXED);
        vita_port_play_sfx(ACWW_SE_CURSOR);
    }

    if (tab == TAB_STANDARD) {
        if (fire_dir == -2) std_adjust_row(sel, -1);
        else if (fire_dir == 2) std_adjust_row(sel, 1);

        if (newly_pressed & SCE_CTRL_CROSS) {
            if (sel == STD_ROW_SAVE) {
                vita_config_save();
                __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
                vita_port_play_sfx(ACWW_SE_OK);
                vita_menu_close();
                return;
            } else if (sel == STD_ROW_RESET) {
                VitaConfig cur, def;
                vita_config_get(&cur);
                vita_config_defaults(&def);
                def.rtc_offset_seconds = cur.rtc_offset_seconds;
                def.design_enhancements = cur.design_enhancements;
                def.phone_look_changer = cur.phone_look_changer;
                def.qol_tool_shake = cur.qol_tool_shake;
                def.qol_nook_solo = cur.qol_nook_solo;
                def.qol_museum_bulk = cur.qol_museum_bulk;
                def.qol_bell_stack = cur.qol_bell_stack;
                def.qol_monkeys = cur.qol_monkeys;
                def.qol_pattern_alpha = cur.qol_pattern_alpha;
                def.qol_outdoor_ftr = cur.qol_outdoor_ftr;
                def.qol_sling_sky = cur.qol_sling_sky;
                def.qol_museum_hint = cur.qol_museum_hint;
                vita_config_set(&def);
                __atomic_store_n(&g_menu_dirty, 1, __ATOMIC_RELEASE);
                vita_port_play_sfx(ACWW_SE_OK);
            } else {
                std_adjust_row(sel, 1);
            }
        } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            vita_menu_close();
        }
    } else if (tab == TAB_QOL) {
        if (fire_dir == -2 || fire_dir == 2) {
            qol_adjust_row(sel);
        }
        if (newly_pressed & SCE_CTRL_CROSS) {
            qol_adjust_row(sel);
        } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            vita_menu_close();
        }
    } else if (tab == TAB_LOOK) {
        VitaLookState lk;
        vita_port_get_look_state(&lk);
        if (lk.valid && (fire_dir == -2 || fire_dir == 2)) {
            look_adjust_row(sel, fire_dir == 2 ? 1 : -1);
        }
        if (newly_pressed & SCE_CTRL_CROSS) {
            if (lk.valid) {
                g_look_orig_face = (int)lk.face;
                g_look_orig_tan = (int)lk.tan;
                __atomic_store_n(&g_look_face, g_look_orig_face, __ATOMIC_RELAXED);
                __atomic_store_n(&g_look_tan, g_look_orig_tan, __ATOMIC_RELAXED);
                if (g_look_orig_face < 8) __atomic_store_n(&g_look_last_boy, g_look_orig_face, __ATOMIC_RELAXED);
                else __atomic_store_n(&g_look_last_girl, g_look_orig_face - 8, __ATOMIC_RELAXED);
                __atomic_store_n(&g_look_sel, sel, __ATOMIC_RELAXED);
                if (__atomic_load_n(&g_menu_dirty, __ATOMIC_ACQUIRE)) {
                    vita_config_save();
                    __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
                }
                __atomic_store_n(&g_menu_open, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&g_look_open, 1, __ATOMIC_RELEASE);
                g_rep_dir = 0;
                g_rep_timer = 0;
                vita_port_play_sfx(ACWW_SE_OK);
            } else {
                vita_port_play_sfx(ACWW_SE_CANCEL);
            }
        } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            vita_menu_close();
        }
    } else if (tab == TAB_DATETIME) {
        const int on_title = is_on_title_screen();
        if (!on_title) {
            if (newly_pressed & SCE_CTRL_CROSS) {
                vita_port_play_sfx(ACWW_SE_CANCEL);
            } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
                vita_menu_close();
            }
            return;
        }
        if (fire_dir == -2) dt_adjust_field(sel, -1);
        else if (fire_dir == 2) dt_adjust_field(sel, 1);

        // Fast-step with Square (-) / Triangle (+) so L/R remain dedicated to tab switching
        if (newly_pressed & (SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE)) {
            int dir = (newly_pressed & SCE_CTRL_TRIANGLE) ? 1 : -1;
            int step = 1;
            if (sel == DT_ROW_YEAR || sel == DT_ROW_MIN) step = 10;
            else if (sel == DT_ROW_DAY || sel == DT_ROW_HOUR) step = 5;
            else if (sel == DT_ROW_MONTH) step = 3;
            dt_adjust_field(sel, dir * step);
        }

        if (newly_pressed & SCE_CTRL_CROSS) {
            if (sel == DT_ROW_APPLY) {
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
                    vita_port_play_sfx(ACWW_SE_OK);
                    vita_menu_close();
                    __atomic_store_n(&g_restart_requested, 1, __ATOMIC_RELEASE);
                    return;
                } else {
                    vita_port_play_sfx(ACWW_SE_CANCEL);
                }
            } else if (sel == DT_ROW_RESET_SYS) {
                if (vita_config_get_boot_rtc_offset() != 0 || vita_config_get_rtc_offset() != 0) {
                    vita_config_set_rtc_offset(0);
                    __atomic_store_n(&g_menu_dirty, 0, __ATOMIC_RELEASE);
                    vita_port_play_sfx(ACWW_SE_OK);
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
                        vita_port_play_sfx(ACWW_SE_OK);
                    }
                }
            } else {
                dt_adjust_field(sel, 1);
            }
        } else if (newly_pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            vita_menu_close();
        }
    }
}

#ifdef ACWW_VITAGL_RENDER

// Fallback 8x8 bitmap font (ASCII 32..126) used briefly before gFontA finishes loading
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
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, // '@'
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'A'
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, // 'B'
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, // 'C'
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, // 'D'
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, // 'E'
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, // 'F'
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3A,0x00}, // 'G'
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'H'
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, // 'J'
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, // 'K'
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, // 'M'
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, // 'N'
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'O'
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, // 'P'
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, // 'Q'
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, // 'R'
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, // 'S'
    {0x7E,0x7E,0x5A,0x18,0x18,0x18,0x3C,0x00}, // 'T'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'U'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, // 'V'
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0xC6,0xC6,0x6C,0x38,0x6C,0xC6,0xC6,0x00}, // 'X'
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, // 'Y'
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, // 'Z'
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
    {0x38,0x6C,0x60,0xF0,0x60,0x60,0xF0,0x00}, // 'f'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x78}, // 'g'
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x06,0x00,0x06,0x06,0x06,0x66,0x66,0x3C}, // 'j'
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0x00}, // 'm'
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, // 'o'
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, // 'p'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, // 'q'
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, // 'r'
    {0x00,0x00,0x7C,0xC0,0x7C,0x06,0x7C,0x00}, // 's'
    {0x30,0x30,0xFC,0x30,0x30,0x34,0x18,0x00}, // 't'
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, // 'u'
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, // 'v'
    {0x00,0x00,0xC6,0xD6,0xD6,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, // 'x'
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0x7C}, // 'y'
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // '|'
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

typedef struct {
    float u0, v0, u1, v1;
    float w;
    float adv;
    float h;
} AcwwGlyphInfo;

static GLuint g_font_tex = 0;
static GLuint g_acww_font_tex = 0;
static int g_acww_font_ready = 0;
static int g_acww_cell_h = 12;
static AcwwGlyphInfo g_acww_glyphs[102];

static uint16_t slot_to_cp(int g) {
    static const uint16_t kDe[7] = { 0xE4, 0xF6, 0xFC, 0xC4, 0xD6, 0xDC, 0xDF };
    if (g < 95) return (uint16_t)(32 + g);
    if (g < 102) return kDe[g - 95];
    return '?';
}

static void ensure_font_tex(void) {
    if (!g_font_tex) {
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

    if (!g_acww_font_ready && vita_game_font_ready()) {
        static uint32_t acww_atlas[256 * 256];
        memset(acww_atlas, 0, sizeof(acww_atlas));
        int found_any = 0;
        int max_ch = 8;
        uint8_t bits[64];
        for (int g = 0; g < 102; g++) {
            uint16_t cp = slot_to_cp(g);
            int w = 0, cw = 0, ch = 0;
            int gx = (g & 15) * 16;
            int gy = (g >> 4) * 16;
            if (vita_game_font_get_glyph(cp, &w, &cw, &ch, bits, (int)sizeof(bits)) &&
                cw > 0 && ch > 0) {
                found_any = 1;
                if (ch > 16) ch = 16;
                if (ch > max_ch) max_ch = ch;
                int pos = 0;
                uint8_t mask = 0x80u;
                for (int row = 0; row < ch; row++) {
                    for (int col = 0; col < cw; col++) {
                        int on = (pos < (int)sizeof(bits)) && ((bits[pos] & mask) != 0);
                        if (on && col < 16 && col < w) {
                            acww_atlas[(gy + row) * 256 + (gx + col)] = 0xFFFFFFFFu;
                        }
                        mask >>= 1;
                        if (mask == 0) {
                            mask = 0x80u;
                            pos++;
                        }
                    }
                }
                int draw_w = (w > 0 && w <= 16) ? w : (cw <= 16 ? cw : 16);
                g_acww_glyphs[g].u0 = (float)gx / 256.0f;
                g_acww_glyphs[g].v0 = (float)gy / 256.0f;
                g_acww_glyphs[g].u1 = (float)(gx + draw_w) / 256.0f;
                g_acww_glyphs[g].v1 = (float)(gy + ch) / 256.0f;
                g_acww_glyphs[g].w = (float)draw_w;
                g_acww_glyphs[g].adv = (cp == ' ') ? (float)(w > 0 ? w : 4) : (float)(w > 0 ? (w + 1) : 4);
                g_acww_glyphs[g].h = (float)ch;
            } else {
                // Fallback single glyph into the 16x16 cell if missing in gFontA
                const uint8_t *rows = (g < 95) ? kFont8x8[g] : kFontDe[g - 95];
                for (int y = 0; y < 8; y++) {
                    uint8_t row = rows[y];
                    for (int x = 0; x < 8; x++) {
                        if (row & (0x80u >> x)) {
                            acww_atlas[(gy + y + 2) * 256 + (gx + x)] = 0xFFFFFFFFu;
                        }
                    }
                }
                g_acww_glyphs[g].u0 = (float)gx / 256.0f;
                g_acww_glyphs[g].v0 = (float)gy / 256.0f;
                g_acww_glyphs[g].u1 = (float)(gx + 8) / 256.0f;
                g_acww_glyphs[g].v1 = (float)(gy + 12) / 256.0f;
                g_acww_glyphs[g].w = 8.0f;
                g_acww_glyphs[g].adv = 8.0f;
                g_acww_glyphs[g].h = 12.0f;
            }
        }
        if (found_any) {
            g_acww_cell_h = max_ch;
            glGenTextures(1, &g_acww_font_tex);
            glBindTexture(GL_TEXTURE_2D, g_acww_font_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, acww_atlas);
            g_acww_font_ready = 1;
        }
    }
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

static void draw_round_rect(float x, float y, float w, float h, float rad,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (rad <= 0.5f) {
        draw_rect(x, y, w, h, r, g, b, a);
        return;
    }
    draw_rect(x + rad, y, w - rad * 2.0f, h, r, g, b, a);
    draw_rect(x, y + rad, rad, h - rad * 2.0f, r, g, b, a);
    draw_rect(x + w - rad, y + rad, rad, h - rad * 2.0f, r, g, b, a);
    draw_rect(x + 2.0f, y + 2.0f, rad - 2.0f, rad - 2.0f, r, g, b, a);
    draw_rect(x + w - rad, y + 2.0f, rad - 2.0f, rad - 2.0f, r, g, b, a);
    draw_rect(x + 2.0f, y + h - rad, rad - 2.0f, rad - 2.0f, r, g, b, a);
    draw_rect(x + w - rad, y + h - rad, rad - 2.0f, rad - 2.0f, r, g, b, a);
}

static void draw_tri(float x0, float y0, float x1, float y1, float x2, float y2,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const float vtx[6] = { x0, y0, x1, y1, x2, y2 };
    const uint8_t col[12] = { r, g, b, a, r, g, b, a, r, g, b, a };
    glDisable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(2, GL_FLOAT, 0, vtx);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLES, 0, 3);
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

static float measure_text(float scale, const char *txt) {
    if (!txt || !txt[0]) return 0.0f;
    ensure_font_tex();
    const char *p = txt;
    float w = 0.0f;
    if (g_acww_font_ready) {
        float fs = (scale * 9.0f) / (float)g_acww_cell_h;
        if (fs < 1.15f) fs = 1.0f;
        while (*p) {
            int gi = next_glyph(&p);
            if (gi < 0) break;
            w += g_acww_glyphs[gi].adv * fs;
        }
    } else {
        const float adv = 8.0f * scale;
        while (*p) {
            if (next_glyph(&p) < 0) break;
            w += adv;
        }
    }
    return w;
}

static void draw_text(float x, float y, float scale, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char *txt) {
    if (!txt || !txt[0]) return;
    ensure_font_tex();
    float vtx[1080];
    float uv[1080];
    uint8_t col[2160];
    int nq = 0;
    const char *p = txt;
    float cx = x;

    if (g_acww_font_ready) {
        float fs = (scale * 9.0f) / (float)g_acww_cell_h;
        if (fs < 1.15f) fs = 1.0f;
        float y_adj = y - fs * 1.5f;
        if (fs == 1.0f) {
            cx = (float)(int)(cx + 0.5f);
            y_adj = (float)(int)(y_adj + 0.5f);
        }
        while (*p && nq < 90) {
            int gi = next_glyph(&p);
            if (gi < 0) break;
            const AcwwGlyphInfo *gf = &g_acww_glyphs[gi];
            if (gi != 0) {
                float x0 = cx;
                float y0 = y_adj;
                float x1 = cx + gf->w * fs;
                float y1 = y_adj + gf->h * fs;
                int vi = nq * 12;
                vtx[vi + 0] = x0; vtx[vi + 1] = y0;  uv[vi + 0] = gf->u0; uv[vi + 1] = gf->v0;
                vtx[vi + 2] = x1; vtx[vi + 3] = y0;  uv[vi + 2] = gf->u1; uv[vi + 3] = gf->v0;
                vtx[vi + 4] = x0; vtx[vi + 5] = y1;  uv[vi + 4] = gf->u0; uv[vi + 5] = gf->v1;
                vtx[vi + 6] = x1; vtx[vi + 7] = y0;  uv[vi + 6] = gf->u1; uv[vi + 7] = gf->v0;
                vtx[vi + 8] = x0; vtx[vi + 9] = y1;  uv[vi + 8] = gf->u0; uv[vi + 9] = gf->v1;
                vtx[vi + 10] = x1; vtx[vi + 11] = y1; uv[vi + 10] = gf->u1; uv[vi + 11] = gf->v1;
                int ci = nq * 24;
                for (int k = 0; k < 6; k++) {
                    col[ci + k * 4 + 0] = r;
                    col[ci + k * 4 + 1] = g;
                    col[ci + k * 4 + 2] = b;
                    col[ci + k * 4 + 3] = a;
                }
                nq++;
            }
            cx += gf->adv * fs;
        }
        if (nq == 0) return;
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_acww_font_tex);
    } else {
        const float adv = 8.0f * scale;
        const float du = 8.0f / 128.0f;
        const float dv = 8.0f / 64.0f;
        while (*p && nq < 90) {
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
    }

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
    draw_text(x + 2.0f, y + 2.0f, scale, 32, 34, 24, (uint8_t)(a * 3 / 4), txt);
    draw_text(x, y, scale, r, g, b, a, txt);
}

static void draw_cursor_arrow(float x, float y, uint8_t r, uint8_t g, uint8_t b) {
    float bob = ((g_ui_tick / 12u) & 1u) ? 2.5f : 0.0f;
    float ax = x + bob;
    draw_tri(ax + 1.0f, y + 1.0f, ax + 11.0f, y + 7.0f, ax + 1.0f, y + 13.0f, 38, 62, 32, 160);
    draw_tri(ax, y, ax + 10.0f, y + 6.0f, ax, y + 12.0f, r, g, b, 255);
}

void vita_menu_render(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    VitaDesignState ds;
    vita_port_get_design_state(&ds);
    VitaLookState lk;
    vita_port_get_look_state(&lk);
    const float dzoom = vita_port_get_design_zoom();

    const int main_open = __atomic_load_n(&g_menu_open, __ATOMIC_ACQUIRE);
    const int look_open = __atomic_load_n(&g_look_open, __ATOMIC_ACQUIRE);
    const int show_phone_hint = (!main_open && !look_open && cfg.phone_look_changer && lk.valid && lk.on_call);
    const int museum_hint = (!main_open && !look_open && cfg.qol_museum_hint) ? vita_port_get_museum_hint() : 0;
    const int show_zoom_badge = (!main_open && !look_open && cfg.design_enhancements && ds.active && !ds.confirming && dzoom > 1.02f);

    if (!main_open && !look_open && !cfg.show_fps && !show_phone_hint && !show_zoom_badge && !museum_hint) return;

    g_ui_tick++;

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

    const int de = (cfg.menu_lang == 0);

    if (cfg.show_fps) {
        char fbuf[32];
        snprintf(fbuf, sizeof(fbuf), "FPS: %.1f", (double)vita_port_get_fps());
        draw_round_rect(12.0f, 10.0f, 148.0f, 28.0f, 6.0f, 24, 42, 26, 200);
        draw_text_shadow(22.0f, 15.0f, 1.95f, 234, 248, 198, 255, fbuf);
    }

    if (museum_hint) {
        // Subtle badge, bottom-right: small coloured dot + short text
        const int got = (museum_hint == 2);
        const char *mt = got ? (de ? "Im Museum" : "In museum") : (de ? "Fehlt im Museum" : "Not in museum");
        float tw = measure_text(1.5f, mt);
        float bw = tw + 38.0f;
        float bx = 960.0f - bw - 14.0f;
        draw_round_rect(bx, 500.0f, bw, 26.0f, 6.0f, 40, 52, 36, 150);
        if (got) draw_round_rect(bx + 9.0f, 508.0f, 10.0f, 10.0f, 4.0f, 132, 206, 108, 230);
        else draw_round_rect(bx + 9.0f, 508.0f, 10.0f, 10.0f, 4.0f, 236, 184, 84, 230);
        draw_text(bx + 26.0f, 506.0f, 1.5f, 240, 236, 214, 210, mt);
    }

    if (show_zoom_badge) {
        char zbuf[32];
        snprintf(zbuf, sizeof(zbuf), "Zoom %.1fx", (double)dzoom);
        float bw = 136.0f;
        draw_round_rect(960.0f - bw - 14.0f, 10.0f, bw, 28.0f, 6.0f, 52, 98, 48, 224);
        draw_text_shadow(960.0f - bw - 2.0f, 15.0f, 1.85f, 255, 252, 228, 255, zbuf);
    }

    if (show_phone_hint) {
        const char *ht = de ? "[Viereck] Gesicht & Bräune" : "[Square] Face & Tan";
        float tw = measure_text(1.85f, ht);
        float pw = tw + 30.0f;
        draw_round_rect(16.0f, 496.0f, pw + 4.0f, 36.0f, 8.0f, 48, 86, 42, 230);
        draw_round_rect(18.0f, 498.0f, pw, 32.0f, 6.0f, 248, 242, 218, 242);
        draw_text(32.0f, 505.0f, 1.85f, 44, 78, 36, 255, ht);
    }

    // ---- Compact Bottom-Only Live-Preview Look Bar (no dimming above!) ----
    if (look_open) {
        static const uint8_t kTanRgb[8][3] = {
            { 252, 224, 192 },
            { 244, 206, 166 },
            { 230, 184, 138 },
            { 212, 158, 108 },
            { 190, 132, 82 },
            { 166, 108, 64 },
            { 140, 86, 48 },
            { 112, 66, 36 }
        };

        const float pw = 720.0f, ph = 136.0f;
        const float px = (960.0f - pw) * 0.5f;
        const float py = 544.0f - ph - 10.0f;
        draw_round_rect(px - 5.0f, py - 5.0f, pw + 10.0f, ph + 10.0f, 12.0f, 20, 28, 18, 110);
        draw_round_rect(px - 2.0f, py - 2.0f, pw + 4.0f, ph + 4.0f, 10.0f, 104, 164, 80, 248);
        draw_round_rect(px, py, pw, ph, 8.0f, 248, 242, 218, 242);
        draw_round_rect(px, py, pw, 28.0f, 8.0f, 78, 150, 72, 255);
        draw_rect(px, py + 16.0f, pw, 12.0f, 78, 150, 72, 255);

        draw_text_shadow(px + 18.0f, py + 6.0f, 1.65f, 255, 252, 230, 255,
                         de ? "Aussehen (Live-Vorschau)" : "Look (Live Preview)");
        draw_text_shadow(px + pw - 235.0f, py + 7.0f, 1.45f, 235, 250, 220, 255,
                         de ? "X: OK   O: Zurück" : "X: Apply   O: Revert");

        const int lsel = __atomic_load_n(&g_look_sel, __ATOMIC_ACQUIRE);
        const int face = __atomic_load_n(&g_look_face, __ATOMIC_RELAXED);
        const int tan = __atomic_load_n(&g_look_tan, __ATOMIC_RELAXED);

        const float ry0 = py + 34.0f;
        const float rh = 31.0f;
        for (int i = 0; i < LOOK_ROW_COUNT; i++) {
            float ry = ry0 + (float)i * rh;
            int active = (i == lsel);
            if (active) {
                draw_round_rect(px + 12.0f, ry - 1.0f, pw - 24.0f, rh - 2.0f, 6.0f, 210, 234, 168, 255);
                draw_cursor_arrow(px + 18.0f, ry + 6.5f, 52, 128, 48);
            } else if (i & 1) {
                draw_rect(px + 12.0f, ry - 1.0f, pw - 24.0f, rh - 2.0f, 239, 233, 208, 170);
            }

            const char *lbl = "";
            char vbuf[64];
            vbuf[0] = '\0';
            if (i == LOOK_ROW_BOY) {
                lbl = de ? "Gesicht (Junge)" : "Face (Boy)";
                if (face < 8) snprintf(vbuf, sizeof(vbuf), "#%d / 8", face + 1);
                else snprintf(vbuf, sizeof(vbuf), "--");
            } else if (i == LOOK_ROW_GIRL) {
                lbl = de ? "Gesicht (Mädchen)" : "Face (Girl)";
                if (face >= 8) snprintf(vbuf, sizeof(vbuf), "#%d / 8", face - 7);
                else snprintf(vbuf, sizeof(vbuf), "--");
            } else {
                lbl = de ? "Bräunungsstufe" : "Tan Level";
                snprintf(vbuf, sizeof(vbuf), de ? "Stufe %d" : "Level %d", tan);
            }

            draw_text(px + 38.0f, ry + 6.0f, 1.75f,
                      active ? 28 : 80, active ? 70 : 68, active ? 24 : 52, 255, lbl);
            char ftxt[80];
            if (active) snprintf(ftxt, sizeof(ftxt), "< %s >", vbuf);
            else snprintf(ftxt, sizeof(ftxt), "%s", vbuf);
            draw_text(px + 290.0f, ry + 6.0f, 1.75f,
                      active ? 32 : 92, active ? 104 : 84, active ? 30 : 66, 255, ftxt);

            if (i == LOOK_ROW_TAN) {
                float sx0 = px + 472.0f;
                for (int s = 0; s < 8; s++) {
                    float bx = sx0 + (float)s * 24.0f;
                    if (s == tan) {
                        draw_rect(bx - 2.0f, ry + 2.0f, 22.0f, 22.0f, 44, 118, 42, 255);
                    }
                    draw_rect(bx, ry + 4.0f, 18.0f, 18.0f,
                              kTanRgb[s][0], kTanRgb[s][1], kTanRgb[s][2], 255);
                }
            }
        }
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        return;
    }

    // ---- Main Native ACWW-Styled Tabbed Port Menu ----
    if (!main_open) {
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        return;
    }

    const int tab = __atomic_load_n(&g_menu_tab, __ATOMIC_ACQUIRE);
    const int sel = __atomic_load_n(&g_tab_sel[tab], __ATOMIC_ACQUIRE);
    const int on_title = is_on_title_screen();

    // Soft full-screen dim
    draw_rect(0.0f, 0.0f, 960.0f, 544.0f, 10, 18, 10, 152);

    const float px = 76.0f, py = 54.0f, pw = 808.0f, ph = 462.0f;

    // Folder Index Tabs along the top edge ([L]  Standard | QoL | Aussehen | Datum & Zeit  [R])
    static const char *kTabNamesDe[TAB_COUNT] = { "Standard", "QoL", "Aussehen", "Datum & Zeit" };
    static const char *kTabNamesEn[TAB_COUNT] = { "Standard", "QoL", "Look", "Time & Date" };
    const float tab_w[TAB_COUNT] = { 164.0f, 114.0f, 166.0f, 196.0f };
    const float tab_y = py - 34.0f;
    float tx = px + 62.0f;

    draw_round_rect(px + 10.0f, tab_y + 4.0f, 42.0f, 26.0f, 6.0f, 54, 102, 48, 235);
    draw_text_shadow(px + 22.0f, tab_y + 9.0f, 1.75f, 255, 250, 220, 255, "L");

    for (int t = 0; t < TAB_COUNT; t++) {
        int is_act = (t == tab);
        float ty = is_act ? tab_y : (tab_y + 6.0f);
        float th = is_act ? 42.0f : 32.0f;
        if (is_act) {
            draw_round_rect(tx - 3.0f, ty - 3.0f, tab_w[t] + 6.0f, th + 6.0f, 10.0f, 104, 164, 80, 255);
            draw_round_rect(tx, ty, tab_w[t], th + 4.0f, 8.0f, 78, 150, 72, 255);
        } else {
            draw_round_rect(tx - 2.0f, ty - 2.0f, tab_w[t] + 4.0f, th + 2.0f, 8.0f, 82, 118, 68, 225);
            draw_round_rect(tx, ty, tab_w[t], th, 7.0f, 224, 218, 188, 240);
        }
        const char *tn = de ? kTabNamesDe[t] : kTabNamesEn[t];
        float tnw = measure_text(1.85f, tn);
        float tnx = tx + (tab_w[t] - tnw) * 0.5f;
        if (is_act) {
            draw_text_shadow(tnx, ty + 11.0f, 1.85f, 255, 252, 232, 255, tn);
        } else {
            draw_text(tnx, ty + 8.0f, 1.85f, 86, 80, 62, 255, tn);
        }
        tx += tab_w[t] + 10.0f;
    }

    draw_round_rect(tx + 4.0f, tab_y + 4.0f, 42.0f, 26.0f, 6.0f, 54, 102, 48, 235);
    draw_text_shadow(tx + 16.0f, tab_y + 9.0f, 1.75f, 255, 250, 220, 255, "R");

    // Main parchment card with rounded border
    draw_round_rect(px - 6.0f, py - 6.0f, pw + 12.0f, ph + 12.0f, 14.0f, 18, 26, 16, 145);
    draw_round_rect(px - 3.0f, py - 3.0f, pw + 6.0f, ph + 6.0f, 12.0f, 104, 164, 80, 255);
    draw_round_rect(px, py, pw, ph, 10.0f, 248, 242, 218, 250);

    // Leaf-green ACWW header strip
    draw_round_rect(px, py, pw, 44.0f, 10.0f, 78, 150, 72, 255);
    draw_rect(px, py + 24.0f, pw, 20.0f, 78, 150, 72, 255);
    draw_rect(px, py + 42.0f, pw, 3.0f, 146, 202, 114, 255);

    const char *hdr = "";
    if (tab == TAB_STANDARD) hdr = de ? "ACWW Vita-Port  -  Standard" : "ACWW Vita Port  -  Standard";
    else if (tab == TAB_QOL) hdr = de ? "ACWW Vita-Port  -  QoL-Features" : "ACWW Vita Port  -  QoL Features";
    else if (tab == TAB_LOOK) hdr = de ? "ACWW Vita-Port  -  Aussehen" : "ACWW Vita Port  -  Look";
    else hdr = de ? "ACWW Vita-Port  -  Datum & Zeit" : "ACWW Vita Port  -  Time & Date";
    draw_text_shadow(px + 24.0f, py + 12.0f, 2.05f, 255, 252, 232, 255, hdr);

    // Footer bar
    draw_rect(px + 1.0f, py + ph - 58.0f, pw - 2.0f, 56.0f, 232, 224, 196, 255);
    draw_rect(px, py + ph - 59.0f, pw, 2.0f, 198, 188, 156, 255);

    if (tab == TAB_STANDARD) {
        static const char *kDisp[4] = {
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

        const float row_y0 = py + 56.0f;
        const float row_h = 30.5f;
        for (int i = 0; i < STD_ROW_COUNT; i++) {
            float ry = row_y0 + (float)i * row_h;
            int active = (i == sel);
            if (active) {
                draw_round_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, row_h - 4.0f, 7.0f, 210, 234, 168, 255);
                draw_cursor_arrow(px + 20.0f, ry + 7.5f, 52, 128, 48);
            } else if (i & 1) {
                draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, row_h - 4.0f, 239, 233, 208, 165);
            }

            const char *lbl = "";
            const char *val = "";
            switch (i) {
            case STD_ROW_DISPLAY:
                lbl = de ? "Anzeigemodus" : "Display Mode";
                val = kDisp[cfg.layout_mode];
                break;
            case STD_ROW_CONTROLS:
                lbl = de ? "Steuerung" : "Controls";
                val = (cfg.control_scheme == VITA_CTRL_NEW_LEAF)
                    ? "New Leaf (Vita)"
                    : (de ? "Klassisch (DS)" : "Classic (DS)");
                break;
            case STD_ROW_SKY_LIFT:
                lbl = de ? "Sky-Kamera Pivot anheben" : "Sky Camera Pivot Lift";
                val = cfg.sky_pivot_lift ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case STD_ROW_INVERT_Y:
                lbl = de ? "Rechter Stick Y invert." : "Invert Right Stick Y";
                val = cfg.invert_cam_y ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case STD_ROW_INTERP:
                lbl = de ? "60-FPS-Interpolation" : "60 FPS Interpolation";
                val = cfg.interp_60fps ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case STD_ROW_MSAA:
                lbl = de ? "Kantenglättung (MSAA)*" : "Anti-Aliasing (MSAA)*";
                if (cfg.msaa_mode == VITA_MSAA_2X) val = de ? "2x (Leicht)" : "2x (Light)";
                else if (cfg.msaa_mode == VITA_MSAA_4X) val = "4x";
                else val = de ? "AUS" : "OFF";
                break;
            case STD_ROW_FPS:
                lbl = de ? "FPS-Anzeige" : "FPS Overlay";
                val = cfg.show_fps ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case STD_ROW_MENU_LANG:
                lbl = de ? "Menü-Sprache" : "Menu Language";
                val = (cfg.menu_lang == 0) ? "Deutsch" : "English";
                break;
            case STD_ROW_DS_LANG: {
                int lidx = cfg.ds_firmware_lang - 1;
                if (lidx < 0) lidx = 0;
                if (lidx > 4) lidx = 4;
                lbl = de ? "Spielsprache*" : "Game Language*";
                val = de ? kGameLangsDe[lidx] : kGameLangsEn[lidx];
                break;
            }
            case STD_ROW_SAVE:
                lbl = de ? "[ Speichern & Schließen ]" : "[ Save & Close ]";
                break;
            case STD_ROW_RESET:
                lbl = de ? "[ Standardwerte laden ]" : "[ Reset Defaults ]";
                break;
            }

            draw_text(px + 42.0f, ry + 6.5f, 1.85f,
                      active ? 28 : 80, active ? 70 : 68, active ? 24 : 52, 255, lbl);
            if (val[0]) {
                char vbuf[64];
                if (active) snprintf(vbuf, sizeof(vbuf), "< %s >", val);
                else snprintf(vbuf, sizeof(vbuf), "%s", val);
                draw_text(px + 408.0f, ry + 6.5f, 1.85f,
                          active ? 32 : 92, active ? 104 : 84, active ? 30 : 66, 255, vbuf);
            }
        }

        const int lang_restart = vita_config_lang_needs_restart();
        const int msaa_restart = vita_config_msaa_needs_restart();
        const int lmode = host_lang_get_mode();
        const char *note = "";
        uint8_t nr = 110, ng = 96, nb = 72;
        if (lang_restart && msaa_restart) {
            nr = 190; ng = 58; nb = 24;
            note = de ? "*Sprache & MSAA geändert - bitte neu starten!"
                      : "*Language & MSAA changed - please restart!";
        } else if (msaa_restart) {
            nr = 190; ng = 58; nb = 24;
            note = de ? "*MSAA geändert - bitte Spiel neu starten!"
                      : "*MSAA changed - please restart the game!";
        } else if (lang_restart) {
            nr = 190; ng = 58; nb = 24;
            note = de ? "*Sprache geändert - bitte Spiel neu starten!"
                      : "*Language changed - please restart the game!";
        } else if (lmode == 1) {
            note = de ? "*PAL-ROM / MSAA* - Wechsel erst nach Neustart"
                      : "*PAL ROM / MSAA* - restart required after change";
        } else if (lmode == 2) {
            note = de ? "*US + lang.nds / MSAA* - Wechsel erst nach Neustart"
                      : "*US + lang.nds / MSAA* - restart required after change";
        } else {
            note = de ? "*US-ROM (nur EN) / MSAA* - Neustart nach Wechsel"
                      : "*US ROM (EN only) / MSAA* - restart after change";
        }
        draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, nr, ng, nb, 255, note);
        draw_text(px + 22.0f, py + ph - 26.0f, 1.4f, 62, 96, 52, 255,
                  de ? "L/R: Tab   D-Pad: Wählen/Ändern   X: OK   O/Select: Schließen"
                     : "L/R: Tab   D-Pad: Select/Change   X: OK   O/Select: Close");
    } else if (tab == TAB_QOL) {
        const float row_y0 = py + 56.0f;
        const float row_h = 30.0f;

        for (int i = 0; i < QOL_ROW_COUNT; i++) {
            float ry = row_y0 + (float)i * row_h;
            int active = (i == sel);
            int greyed = 0;
            if (active) {
                draw_round_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, row_h - 4.0f, 7.0f, 210, 234, 168, 255);
                draw_cursor_arrow(px + 20.0f, ry + 7.5f, 52, 128, 48);
            } else if (i & 1) {
                draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, row_h - 4.0f, 239, 233, 208, 165);
            }

            const char *lbl = "";
            const char *val = "";
            switch (i) {
            case QOL_ROW_DESIGN:
                lbl = de ? "Design-Editor: Stick-Zoom & Buttons" : "Design Editor: Stick Zoom & Buttons";
                val = cfg.design_enhancements ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_OUTDOOR_FTR:
                lbl = de ? "Möbel draußen aufstellen" : "Furniture Outdoors";
                val = cfg.qol_outdoor_ftr ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_SLING_SKY:
                lbl = de ? "Schleuder öffnet Sky-Cam" : "Slingshot Opens Sky Cam";
                val = cfg.qol_sling_sky ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_MUSEUM_HINT:
                lbl = de ? "Museums-Hinweis im Inventar" : "Museum Hint in Pockets";
                val = cfg.qol_museum_hint ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_TOOL_SHAKE:
                lbl = de ? "Bäume mit Werkzeug schütteln" : "Shake Trees with Tools";
                val = cfg.qol_tool_shake ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_NOOK_SOLO:
                lbl = de ? "Nookingtons Solo & Sale (1 Bew.)" : "Nookington's Solo & Sales";
                val = cfg.qol_nook_solo ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_MUSEUM_BULK:
                lbl = de ? "Eugen: Mehrfach-Spenden/Fossilien" : "Blathers: Multi-Donate/Assess";
                val = cfg.qol_museum_bulk ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_NO_RESETTI:
                lbl = de ? "Kein Mr. Resetti" : "No Mr. Resetti";
                val = cfg.qol_no_resetti ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_BELL_STACK:
                lbl = de ? "Sterni-Beutel kombinieren" : "Combine Bell Bags";
                val = cfg.qol_bell_stack ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_MONKEYS:
                lbl = de ? "Affen-Bewohner freischalten" : "Unlock Monkey Villagers";
                val = cfg.qol_monkeys ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            case QOL_ROW_PATTERN_ALPHA:
                lbl = de ? "Transparente Design-Farben" : "Transparent Pattern Color";
                val = cfg.qol_pattern_alpha ? (de ? "AN" : "ON") : (de ? "AUS" : "OFF");
                break;
            }

            uint8_t lr = active ? 28 : 80;
            uint8_t lg = active ? 70 : 68;
            uint8_t lb = active ? 24 : 52;
            uint8_t vr = active ? 32 : 92;
            uint8_t vg = active ? 104 : 84;
            uint8_t vb = active ? 30 : 66;
            if (greyed) {
                lr = vr = 148;
                lg = vg = 140;
                lb = vb = 122;
            }
            draw_text(px + 42.0f, ry + 6.5f, 1.85f, lr, lg, lb, 255, lbl);
            if (val[0]) {
                char vbuf[64];
                if (active) snprintf(vbuf, sizeof(vbuf), "< %s >", val);
                else snprintf(vbuf, sizeof(vbuf), "%s", val);
                draw_text(px + 560.0f, ry + 6.5f, 1.85f, vr, vg, vb, 255, vbuf);
            }
        }

        const char *qnote = "";
        uint8_t qr = 110, qg = 96, qb = 72;
        switch (sel) {
        case QOL_ROW_DESIGN:
            qnote = de ? "R-Stick: Zoom | L/R: Farbe | Viereck: Werkzeug | Dreieck: Leiste"
                       : "R-Stick: Zoom | L/R: Color | Square: Tool | Triangle: Toolbar";
            break;
        case QOL_ROW_OUTDOOR_FTR:
            qnote = de ? "Abgelegte Möbel stehen draußen in 3D (Sitzen, Lampen, B: aufheben)"
                       : "Dropped furniture stands outdoors in 3D (sit, lamps, B: pick up)";
            break;
        case QOL_ROW_SLING_SKY:
            qnote = de ? "Schleuder zeigt beim Schuss den Himmel, bis die Animation endet"
                       : "Slingshot shows the sky until the shot animation ends";
            break;
        case QOL_ROW_MUSEUM_HINT:
            qnote = de ? "Kleines Abzeichen: Gegenstand schon im Museum? (liest nur den Spielstand)"
                       : "Small badge: item already in the museum? (read-only, save untouched)";
            break;
        case QOL_ROW_TOOL_SHAKE:
            qnote = de ? "Angel & Kescher (wenn kein Insekt nah) schütteln Bäume mit A"
                       : "Rod & Net (when no bug is near) shake trees with A";
            break;
        case QOL_ROW_NOOK_SOLO:
            qnote = de ? "Nookingtons ohne Besucher + Nook-Sales ab 1 Bewohner (Save-sicher)"
                       : "Nookington's without visitor + Nook sales with 1 resident";
            break;
        case QOL_ROW_MUSEUM_BULK:
            if (cfg.control_scheme == VITA_CTRL_NEW_LEAF) {
                qnote = de ? "In Eugens Auswahl Viereck drücken, um mehrere Slots zu markieren"
                           : "Press Square in Blathers' picker to mark multiple slots";
            } else {
                qnote = de ? "In Eugens Auswahl Dreieck drücken, um mehrere Slots zu markieren"
                           : "Press Triangle in Blathers' picker to mark multiple slots";
            }
            break;
        case QOL_ROW_NO_RESETTI:
            qnote = de ? "Überspringt Mr. Resetti & Reset-Zähler ohne Speichern"
                       : "Skips Resetti & reset counter after quitting without saving";
            break;
        case QOL_ROW_BELL_STACK:
            qnote = de ? "Aufgehobene Sterni-Beutel stapeln (Vanilla-IDs, bis 99.000)"
                       : "Picked-up Bell bags combine in pockets (vanilla IDs, up to 99k)";
            break;
        case QOL_ROW_MONKEYS:
            qnote = de ? "Die 6 Event-Affen können regulär einziehen (100% Vanilla-Save)"
                       : "Allows the 6 event monkeys to move in (100% vanilla save)";
            break;
        case QOL_ROW_PATTERN_ALPHA:
            qnote = de ? "L/R wählt transparent (Farbe 0; nach Szenenwechsel; DS: schwarz)"
                       : "L/R selects transparent color 0 (next scene load; black on DS)";
            break;
        }
        draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, qr, qg, qb, 255, qnote);
        draw_text(px + 22.0f, py + ph - 26.0f, 1.4f, 62, 96, 52, 255,
                  de ? "L/R: Tab   D-Pad: Wählen/Ändern   X: OK   O/Select: Schließen"
                     : "L/R: Tab   D-Pad: Select/Change   X: OK   O/Select: Close");
    } else if (tab == TAB_LOOK) {
        static const uint8_t kTanRgb[8][3] = {
            { 252, 224, 192 },
            { 244, 206, 166 },
            { 230, 184, 138 },
            { 212, 158, 108 },
            { 190, 132, 82 },
            { 166, 108, 64 },
            { 140, 86, 48 },
            { 112, 66, 36 }
        };

        const int can_look = lk.valid ? 1 : 0;
        const int face = can_look ? __atomic_load_n(&g_look_face, __ATOMIC_RELAXED) : 0;
        const int tan = can_look ? __atomic_load_n(&g_look_tan, __ATOMIC_RELAXED) : 0;

        draw_round_rect(px + 20.0f, py + 58.0f, pw - 40.0f, 52.0f, 8.0f, 236, 230, 204, 255);
        char linfo[128];
        if (can_look) {
            if (face < 8) {
                snprintf(linfo, sizeof(linfo),
                         de ? "Aktuell: Junge #%d   |   Bräunungsstufe %d / 7"
                            : "Current: Boy #%d   |   Tan Level %d / 7",
                         face + 1, tan);
            } else {
                snprintf(linfo, sizeof(linfo),
                         de ? "Aktuell: Mädchen #%d   |   Bräunungsstufe %d / 7"
                            : "Current: Girl #%d   |   Tan Level %d / 7",
                         face - 7, tan);
            }
        } else {
            snprintf(linfo, sizeof(linfo),
                     de ? "Kein aktiver Spieler geladen (im Spiel öffnen)"
                        : "No active player loaded (open in-game)");
        }
        draw_text(px + 36.0f, py + 76.0f, 1.75f, 44, 82, 38, 255, linfo);

        const float ly0 = py + 132.0f;
        const float lh_row = 46.0f;
        for (int i = 0; i < LOOK_ROW_COUNT; i++) {
            float ry = ly0 + (float)i * lh_row;
            int active = (i == sel);
            int greyed = !can_look;
            if (active) {
                draw_round_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, lh_row - 4.0f, 7.0f, 210, 234, 168, 255);
                draw_cursor_arrow(px + 20.0f, ry + 13.0f, 52, 128, 48);
            } else if (i & 1) {
                draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, lh_row - 4.0f, 239, 233, 208, 165);
            }

            const char *lbl = "";
            char raw_val[48];
            raw_val[0] = '\0';
            if (i == LOOK_ROW_BOY) {
                lbl = de ? "Gesicht (Junge)" : "Face (Boy)";
                if (can_look && face < 8) snprintf(raw_val, sizeof(raw_val), "#%d / 8", face + 1);
                else snprintf(raw_val, sizeof(raw_val), "--");
            } else if (i == LOOK_ROW_GIRL) {
                lbl = de ? "Gesicht (Mädchen)" : "Face (Girl)";
                if (can_look && face >= 8) snprintf(raw_val, sizeof(raw_val), "#%d / 8", face - 7);
                else snprintf(raw_val, sizeof(raw_val), "--");
            } else {
                lbl = de ? "Bräunungsstufe" : "Tan Level";
                snprintf(raw_val, sizeof(raw_val), de ? "Stufe %d" : "Level %d", tan);
            }

            uint8_t lr = active ? 28 : 80;
            uint8_t lg = active ? 70 : 68;
            uint8_t lb = active ? 24 : 52;
            uint8_t vr = active ? 32 : 92;
            uint8_t vg = active ? 104 : 84;
            uint8_t vb = active ? 30 : 66;
            if (greyed) {
                lr = vr = 148;
                lg = vg = 140;
                lb = vb = 122;
            }
            draw_text(px + 42.0f, ry + 12.0f, 1.9f, lr, lg, lb, 255, lbl);
            char vbuf[64];
            if (active && can_look) snprintf(vbuf, sizeof(vbuf), "< %s >", raw_val);
            else snprintf(vbuf, sizeof(vbuf), "%s", raw_val);
            draw_text(px + 330.0f, ry + 12.0f, 1.9f, vr, vg, vb, 255, vbuf);

            if (i == LOOK_ROW_TAN) {
                float sx0 = px + 516.0f;
                for (int s = 0; s < 8; s++) {
                    float bx = sx0 + (float)s * 28.0f;
                    if (can_look && s == tan) {
                        draw_rect(bx - 3.0f, ry + 7.0f, 26.0f, 26.0f, 44, 118, 42, 255);
                    }
                    draw_rect(bx, ry + 10.0f, 20.0f, 20.0f,
                              kTanRgb[s][0], kTanRgb[s][1], kTanRgb[s][2], 255);
                }
            }
        }

        draw_round_rect(px + 20.0f, py + 292.0f, pw - 40.0f, 84.0f, 8.0f, 236, 230, 204, 255);
        draw_text(px + 36.0f, py + 310.0f, 1.65f, 48, 92, 42, 255,
                  de ? "Tipp: X öffnet eine kleine Live-Leiste ganz unten."
                     : "Tip: Press X to shrink to a compact live bar at the bottom.");
        draw_text(px + 36.0f, py + 338.0f, 1.55f, 78, 70, 54, 255,
                  de ? "So siehst du Gesicht & Bräune direkt an deiner Figur! (100% Vanilla-.sav)"
                     : "See face & tan changes live on your character! (100% vanilla .sav)");

        if (!can_look) {
            draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, 190, 58, 24, 255,
                      de ? "Nur im Spiel verfügbar (nicht im Titelbildschirm)"
                         : "Available in-game only (not on Title Screen)");
        } else {
            draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, 110, 96, 72, 255,
                      de ? "X: Live-Leiste unten öffnen   D-Pad: Ändern   100% Vanilla-.sav"
                         : "X: Open bottom live bar   D-Pad: Adjust   100% vanilla .sav");
        }
        draw_text(px + 22.0f, py + ph - 26.0f, 1.4f, 62, 96, 52, 255,
                  de ? "L/R: Tab   D-Pad: Ändern   X: Live-Leiste   O/Select: Schließen"
                     : "L/R: Tab   D-Pad: Adjust   X: Live Bar   O/Select: Close");
    } else if (tab == TAB_DATETIME) {
        static const char *kWdayDe[7] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
        static const char *kWdayEn[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

        VitaDateTime eff, sys;
        const int64_t boot_off = vita_config_get_boot_rtc_offset();
        const int eff_ok = vita_rtc_get_effective_datetime(boot_off, &eff);
        const int sys_ok = vita_rtc_get_system_datetime(&sys);

        draw_round_rect(px + 20.0f, py + 56.0f, pw - 40.0f, 56.0f, 8.0f, 236, 230, 204, 255);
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
        draw_text(px + 34.0f, py + 65.0f, 1.6f, 44, 82, 38, 255, info1);
        draw_text(px + 34.0f, py + 88.0f, 1.5f, 102, 92, 74, 255, info2);

        const int dy = __atomic_load_n(&g_dt_year, __ATOMIC_RELAXED);
        const int dm = __atomic_load_n(&g_dt_month, __ATOMIC_RELAXED);
        const int dd = __atomic_load_n(&g_dt_day, __ATOMIC_RELAXED);
        const int dh = __atomic_load_n(&g_dt_hour, __ATOMIC_RELAXED);
        const int dmi = __atomic_load_n(&g_dt_min, __ATOMIC_RELAXED);
        const int dim = vita_rtc_days_in_month(dy, dm);

        const float dy0 = py + 126.0f;
        const float dh_row = 36.5f;
        for (int i = 0; i < DT_ROW_COUNT; i++) {
            float ry = dy0 + (float)i * dh_row;
            int active = (i == sel);
            int greyed = !on_title;
            if (active) {
                draw_round_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, dh_row - 4.0f, 7.0f, 210, 234, 168, 255);
                draw_cursor_arrow(px + 20.0f, ry + 8.5f, 52, 128, 48);
            } else if (i & 1) {
                draw_rect(px + 14.0f, ry - 2.0f, pw - 28.0f, dh_row - 4.0f, 239, 233, 208, 165);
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
            }

            uint8_t lr = active ? 28 : 80;
            uint8_t lg = active ? 70 : 68;
            uint8_t lb = active ? 24 : 52;
            uint8_t vr = active ? 32 : 92;
            uint8_t vg = active ? 104 : 84;
            uint8_t vb = active ? 30 : 66;
            if (greyed) {
                lr = vr = 148;
                lg = vg = 140;
                lb = vb = 122;
            }
            draw_text(px + 42.0f, ry + 7.5f, 1.85f, lr, lg, lb, 255, lbl);
            if (raw_val[0]) {
                char vbuf[64];
                if (active && on_title) snprintf(vbuf, sizeof(vbuf), "< %s >", raw_val);
                else snprintf(vbuf, sizeof(vbuf), "%s", raw_val);
                draw_text(px + 408.0f, ry + 7.5f, 1.85f, vr, vg, vb, 255, vbuf);
            }
        }

        if (!on_title) {
            draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, 190, 58, 24, 255,
                      de ? "Nur im Titelbildschirm (erst im Spiel speichern & beenden)"
                         : "Title Screen only (save & quit to Title Screen first)");
        } else {
            draw_text(px + 22.0f, py + ph - 49.0f, 1.45f, 110, 96, 72, 255,
                      de ? "Startet im Title Screen sauber neu (100% Vanilla-.sav)"
                         : "Cleanly restarts from Title Screen (100% vanilla .sav)");
        }
        draw_text(px + 22.0f, py + ph - 26.0f, 1.4f, 62, 96, 52, 255,
                  !on_title
                      ? (de ? "L/R: Tab   O/Select: Schließen"
                            : "L/R: Tab   O/Select: Close")
                      : (de ? "L/R: Tab   D-Pad: Ändern   Viereck/Dreieck: Schnell   X: OK"
                            : "L/R: Tab   D-Pad: Adjust   Square/Triangle: Fast   X: OK"));
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
}

#else

void vita_menu_render(void) {}

#endif

#endif
