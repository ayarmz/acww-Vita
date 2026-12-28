#ifdef __vita__

#include "vita_config.h"

#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VITA_CONFIG_PATH "ux0:data/acww/config.ini"

static VitaConfig g_cfg;
static volatile uint32_t g_cfg_seq = 0;
static volatile int g_cfg_loaded = 0;
static volatile int g_boot_ds_lang = -1;
static volatile int g_boot_msaa_mode = -1;
static int64_t g_boot_rtc_offset = 0;
static volatile int g_boot_rtc_ready = 0;

static int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void vita_config_defaults(VitaConfig *cfg) {
    if (!cfg) return;
    cfg->layout_mode = VITA_DISP_SINGLE_512;
    cfg->control_scheme = VITA_CTRL_NEW_LEAF;
    cfg->sky_pivot_lift = 0;
    cfg->invert_cam_y = 0;
    cfg->interp_60fps = 1;
    cfg->msaa_mode = VITA_MSAA_2X;
    cfg->show_fps = 0;
    cfg->menu_lang = VITA_MENU_LANG_DE; // Deutsch
    cfg->ds_firmware_lang = 1; // English (USA ROM default)
    cfg->design_enhancements = 1;
    cfg->phone_look_changer = 1;
    cfg->qol_tool_shake = 1;
    cfg->qol_nook_solo = 1;
    cfg->qol_museum_bulk = 1;
    cfg->qol_no_resetti = 0;
    cfg->qol_bell_stack = 0;
    cfg->qol_monkeys = 1;
    cfg->qol_pattern_alpha = 0;
    cfg->qol_outdoor_ftr = 0;
    cfg->qol_sling_sky = 1;
    cfg->qol_museum_hint = 1;
    cfg->rtc_offset_seconds = 0;
}

static void cfg_clamp(VitaConfig *cfg) {
    cfg->layout_mode = clamp_i(cfg->layout_mode, 0, VITA_DISP_COUNT - 1);
    cfg->control_scheme = clamp_i(cfg->control_scheme, 0, VITA_CTRL_COUNT - 1);
    cfg->sky_pivot_lift = cfg->sky_pivot_lift ? 1 : 0;
    cfg->invert_cam_y = cfg->invert_cam_y ? 1 : 0;
    cfg->interp_60fps = cfg->interp_60fps ? 1 : 0;
    cfg->msaa_mode = clamp_i(cfg->msaa_mode, 0, VITA_MSAA_COUNT - 1);
    cfg->show_fps = cfg->show_fps ? 1 : 0;
    cfg->menu_lang = clamp_i(cfg->menu_lang, 0, VITA_MENU_LANG_COUNT - 1);
    cfg->ds_firmware_lang = clamp_i(cfg->ds_firmware_lang, 1, 5);
    cfg->design_enhancements = cfg->design_enhancements ? 1 : 0;
    cfg->phone_look_changer = cfg->phone_look_changer ? 1 : 0;
    cfg->qol_tool_shake = cfg->qol_tool_shake ? 1 : 0;
    cfg->qol_nook_solo = cfg->qol_nook_solo ? 1 : 0;
    cfg->qol_museum_bulk = cfg->qol_museum_bulk ? 1 : 0;
    cfg->qol_no_resetti = cfg->qol_no_resetti ? 1 : 0;
    cfg->qol_bell_stack = cfg->qol_bell_stack ? 1 : 0;
    cfg->qol_monkeys = cfg->qol_monkeys ? 1 : 0;
    cfg->qol_pattern_alpha = cfg->qol_pattern_alpha ? 1 : 0;
    cfg->qol_outdoor_ftr = cfg->qol_outdoor_ftr ? 1 : 0;
    cfg->qol_sling_sky = cfg->qol_sling_sky ? 1 : 0;
    cfg->qol_museum_hint = cfg->qol_museum_hint ? 1 : 0;
    if (cfg->rtc_offset_seconds < -3155760000LL) cfg->rtc_offset_seconds = -3155760000LL;
    if (cfg->rtc_offset_seconds > 3155760000LL) cfg->rtc_offset_seconds = 3155760000LL;
}

void vita_config_get(VitaConfig *out) {
    if (!out) return;
    if (!__atomic_load_n(&g_cfg_loaded, __ATOMIC_ACQUIRE)) {
        vita_config_load();
    }
    VitaConfig tmp;
    for (;;) {
        uint32_t s1 = __atomic_load_n(&g_cfg_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        tmp = g_cfg;
        uint32_t s2 = __atomic_load_n(&g_cfg_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2) break;
    }
    *out = tmp;
}

void vita_config_set(const VitaConfig *in) {
    if (!in) return;
    VitaConfig c = *in;
    cfg_clamp(&c);
    uint32_t seq = __atomic_load_n(&g_cfg_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cfg_seq, seq + 1u, __ATOMIC_RELEASE);
    g_cfg = c;
    __atomic_store_n(&g_cfg_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_cfg_loaded, 1, __ATOMIC_RELEASE);
}

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

void vita_config_load(void) {
    if (__atomic_load_n(&g_cfg_loaded, __ATOMIC_ACQUIRE)) return;

    VitaConfig cfg;
    vita_config_defaults(&cfg);
    int has_ds_lang = 0;
    int has_menu_lang = 0;

    SceUID fd = sceIoOpen(VITA_CONFIG_PATH, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        char buf[2048];
        int n = sceIoRead(fd, buf, (SceSize)(sizeof(buf) - 1));
        sceIoClose(fd);
        if (n > 0) {
            buf[n] = '\0';
            char *p = buf;
            while (*p) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                char *line = trim_ws(p);
                if (line[0] != '\0' && line[0] != '#' && line[0] != ';') {
                    char *eq = strchr(line, '=');
                    if (eq) {
                        *eq = '\0';
                        char *k = trim_ws(line);
                        char *v = trim_ws(eq + 1);
                        int val = atoi(v);
                        if (strcmp(k, "layout_mode") == 0) cfg.layout_mode = val;
                        else if (strcmp(k, "control_scheme") == 0) cfg.control_scheme = val;
                        else if (strcmp(k, "sky_pivot_lift") == 0) cfg.sky_pivot_lift = val;
                        else if (strcmp(k, "invert_cam_y") == 0) cfg.invert_cam_y = val;
                        else if (strcmp(k, "interp_60fps") == 0) cfg.interp_60fps = val;
                        else if (strcmp(k, "msaa_mode") == 0) cfg.msaa_mode = val;
                        else if (strcmp(k, "show_fps") == 0) cfg.show_fps = val;
                        else if (strcmp(k, "menu_lang") == 0) { cfg.menu_lang = val; has_menu_lang = 1; }
                        else if (strcmp(k, "ds_firmware_lang") == 0) { cfg.ds_firmware_lang = val; has_ds_lang = 1; }
                        else if (strcmp(k, "design_enhancements") == 0) cfg.design_enhancements = val;
                        else if (strcmp(k, "phone_look_changer") == 0) cfg.phone_look_changer = val;
                        else if (strcmp(k, "qol_tool_shake") == 0) cfg.qol_tool_shake = val;
                        else if (strcmp(k, "qol_nook_solo") == 0) cfg.qol_nook_solo = val;
                        else if (strcmp(k, "qol_museum_bulk") == 0) cfg.qol_museum_bulk = val;
                        else if (strcmp(k, "qol_no_resetti") == 0) cfg.qol_no_resetti = val;
                        else if (strcmp(k, "qol_bell_stack") == 0) cfg.qol_bell_stack = val;
                        else if (strcmp(k, "qol_monkeys") == 0) cfg.qol_monkeys = val;
                        else if (strcmp(k, "qol_pattern_alpha") == 0) cfg.qol_pattern_alpha = val;
                        else if (strcmp(k, "qol_outdoor_ftr") == 0) cfg.qol_outdoor_ftr = val;
                        else if (strcmp(k, "qol_sling_sky") == 0) cfg.qol_sling_sky = val;
                        else if (strcmp(k, "qol_museum_hint") == 0) cfg.qol_museum_hint = val;
                        else if (strcmp(k, "rtc_offset_seconds") == 0) cfg.rtc_offset_seconds = (int64_t)strtoll(v, NULL, 10);
                    }
                }
                if (!nl) break;
                p = nl + 1;
            }
        }
    }
    int first_run_save = 0;
    if (!has_ds_lang || !has_menu_lang) {
        // First start: derive DS language and menu language from Vita system language.
        int sys = -1;
        int sys_ok = (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys) >= 0);
        if (!has_ds_lang) {
            int lang = 1;
            if (sys_ok) {
                switch (sys) {
                case SCE_SYSTEM_PARAM_LANG_GERMAN: lang = 3; break;
                case SCE_SYSTEM_PARAM_LANG_FRENCH: lang = 2; break;
                case SCE_SYSTEM_PARAM_LANG_ITALIAN: lang = 4; break;
                case SCE_SYSTEM_PARAM_LANG_SPANISH: lang = 5; break;
                default: lang = 1; break;
                }
            }
            cfg.ds_firmware_lang = lang;
        }
        if (!has_menu_lang) {
            int mlang = VITA_MENU_LANG_EN;
            if (sys_ok) {
                switch (sys) {
                case SCE_SYSTEM_PARAM_LANG_GERMAN: mlang = VITA_MENU_LANG_DE; break;
                case SCE_SYSTEM_PARAM_LANG_FRENCH: mlang = VITA_MENU_LANG_FR; break;
                case SCE_SYSTEM_PARAM_LANG_ITALIAN: mlang = VITA_MENU_LANG_IT; break;
                case SCE_SYSTEM_PARAM_LANG_SPANISH: mlang = VITA_MENU_LANG_ES; break;
                default: mlang = VITA_MENU_LANG_EN; break;
                }
            }
            cfg.menu_lang = mlang;
        }
        first_run_save = 1;
    }
    vita_config_set(&cfg);
    if (first_run_save) vita_config_save();
    if (__atomic_load_n(&g_boot_ds_lang, __ATOMIC_ACQUIRE) < 0) {
        VitaConfig cur;
        vita_config_get(&cur);
        __atomic_store_n(&g_boot_ds_lang, cur.ds_firmware_lang, __ATOMIC_RELEASE);
    }
    if (__atomic_load_n(&g_boot_msaa_mode, __ATOMIC_ACQUIRE) < 0) {
        VitaConfig cur;
        vita_config_get(&cur);
        __atomic_store_n(&g_boot_msaa_mode, cur.msaa_mode, __ATOMIC_RELEASE);
    }
    if (!__atomic_load_n(&g_boot_rtc_ready, __ATOMIC_ACQUIRE)) {
        VitaConfig cur;
        vita_config_get(&cur);
        g_boot_rtc_offset = cur.rtc_offset_seconds;
        __atomic_store_n(&g_boot_rtc_ready, 1, __ATOMIC_RELEASE);
    }
}

void vita_config_save(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/acww", 0777);

    SceUID fd = sceIoOpen(VITA_CONFIG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return;

    char buf[2048];
    int n = snprintf(buf, sizeof(buf),
        "# Animal Crossing: Wild World - PS Vita Port Config\n"
        "layout_mode=%d\n"
        "control_scheme=%d\n"
        "sky_pivot_lift=%d\n"
        "invert_cam_y=%d\n"
        "interp_60fps=%d\n"
        "msaa_mode=%d\n"
        "show_fps=%d\n"
        "menu_lang=%d\n"
        "ds_firmware_lang=%d\n"
        "design_enhancements=%d\n"
        "phone_look_changer=%d\n"
        "qol_tool_shake=%d\n"
        "qol_nook_solo=%d\n"
        "qol_museum_bulk=%d\n"
        "qol_no_resetti=%d\n"
        "qol_bell_stack=%d\n"
        "qol_monkeys=%d\n"
        "qol_pattern_alpha=%d\n"
        "qol_outdoor_ftr=%d\n"
        "qol_sling_sky=%d\n"
        "qol_museum_hint=%d\n"
        "rtc_offset_seconds=%lld\n",
        cfg.layout_mode,
        cfg.control_scheme,
        cfg.sky_pivot_lift,
        cfg.invert_cam_y,
        cfg.interp_60fps,
        cfg.msaa_mode,
        cfg.show_fps,
        cfg.menu_lang,
        cfg.ds_firmware_lang,
        cfg.design_enhancements,
        cfg.phone_look_changer,
        cfg.qol_tool_shake,
        cfg.qol_nook_solo,
        cfg.qol_museum_bulk,
        cfg.qol_no_resetti,
        cfg.qol_bell_stack,
        cfg.qol_monkeys,
        cfg.qol_pattern_alpha,
        cfg.qol_outdoor_ftr,
        cfg.qol_sling_sky,
        cfg.qol_museum_hint,
        (long long)cfg.rtc_offset_seconds);
    if (n > 0) {
        sceIoWrite(fd, buf, (SceSize)n);
    }
    sceIoClose(fd);
}

static inline void cfg_ensure_loaded(void) {
    if (__builtin_expect(!__atomic_load_n(&g_cfg_loaded, __ATOMIC_ACQUIRE), 0)) {
        vita_config_load();
    }
}

int vita_config_get_interp(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.interp_60fps, __ATOMIC_RELAXED);
}

int vita_config_get_msaa(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.msaa_mode, __ATOMIC_RELAXED);
}

int vita_config_get_boot_msaa(void) {
    cfg_ensure_loaded();
    int m = __atomic_load_n(&g_boot_msaa_mode, __ATOMIC_ACQUIRE);
    return (m >= 0 && m < VITA_MSAA_COUNT) ? m : VITA_MSAA_2X;
}

int vita_config_msaa_needs_restart(void) {
    return vita_config_get_msaa() != vita_config_get_boot_msaa();
}

int vita_config_get_ds_lang(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.ds_firmware_lang, __ATOMIC_RELAXED);
}

int vita_config_get_boot_ds_lang(void) {
    cfg_ensure_loaded();
    int lang = __atomic_load_n(&g_boot_ds_lang, __ATOMIC_ACQUIRE);
    return (lang >= 1 && lang <= 5) ? lang : 1;
}

const char *vita_config_get_pal_lang_code(void) {
    switch (vita_config_get_boot_ds_lang()) {
    case 2: return "FRN";
    case 3: return "GER";
    case 4: return "ITA";
    case 5: return "SPN";
    default: return "ENG";
    }
}

int vita_config_lang_needs_restart(void) {
    extern int host_lang_get_mode(void);
    if (host_lang_get_mode() == 0) return 0;
    return vita_config_get_ds_lang() != vita_config_get_boot_ds_lang();
}

int vita_config_get_sky_pivot_lift(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.sky_pivot_lift, __ATOMIC_RELAXED);
}

int vita_config_is_single_screen(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.layout_mode, __ATOMIC_RELAXED) != VITA_DISP_SIDE_BY_SIDE;
}

int vita_config_get_design_enhancements(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.design_enhancements, __ATOMIC_RELAXED);
}

int vita_config_get_phone_look_changer(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.phone_look_changer, __ATOMIC_RELAXED);
}

int vita_config_get_tool_shake(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_tool_shake, __ATOMIC_RELAXED);
}

int vita_config_get_nook_solo(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_nook_solo, __ATOMIC_RELAXED);
}

int vita_config_get_museum_bulk(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_museum_bulk, __ATOMIC_RELAXED);
}

int vita_config_get_no_resetti(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_no_resetti, __ATOMIC_RELAXED);
}

int vita_config_get_bell_stack(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_bell_stack, __ATOMIC_RELAXED);
}

int vita_config_get_monkeys(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_monkeys, __ATOMIC_RELAXED);
}

int vita_config_get_pattern_alpha(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_pattern_alpha, __ATOMIC_RELAXED);
}

int vita_config_get_outdoor_ftr(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_outdoor_ftr, __ATOMIC_RELAXED);
}

int vita_config_get_sling_sky(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_sling_sky, __ATOMIC_RELAXED);
}

int vita_config_get_museum_hint(void) {
    cfg_ensure_loaded();
    return __atomic_load_n(&g_cfg.qol_museum_hint, __ATOMIC_RELAXED);
}

int64_t vita_config_get_rtc_offset(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    return cfg.rtc_offset_seconds;
}

int64_t vita_config_get_boot_rtc_offset(void) {
    if (!__atomic_load_n(&g_boot_rtc_ready, __ATOMIC_ACQUIRE)) {
        vita_config_load();
    }
    return g_boot_rtc_offset;
}

void vita_config_set_rtc_offset(int64_t offset_seconds) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    cfg.rtc_offset_seconds = offset_seconds;
    vita_config_set(&cfg);
    vita_config_save();
}

#endif
