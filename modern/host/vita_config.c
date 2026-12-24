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
    cfg->show_fps = 0;
    cfg->menu_lang = 0;        // Deutsch
    cfg->ds_firmware_lang = 1; // English (USA ROM default)
    cfg->rtc_offset_seconds = 0;
}

static void cfg_clamp(VitaConfig *cfg) {
    cfg->layout_mode = clamp_i(cfg->layout_mode, 0, VITA_DISP_COUNT - 1);
    cfg->control_scheme = clamp_i(cfg->control_scheme, 0, VITA_CTRL_COUNT - 1);
    cfg->sky_pivot_lift = cfg->sky_pivot_lift ? 1 : 0;
    cfg->invert_cam_y = cfg->invert_cam_y ? 1 : 0;
    cfg->interp_60fps = cfg->interp_60fps ? 1 : 0;
    cfg->show_fps = cfg->show_fps ? 1 : 0;
    cfg->menu_lang = clamp_i(cfg->menu_lang, 0, 1);
    cfg->ds_firmware_lang = clamp_i(cfg->ds_firmware_lang, 1, 5);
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
                        else if (strcmp(k, "show_fps") == 0) cfg.show_fps = val;
                        else if (strcmp(k, "menu_lang") == 0) cfg.menu_lang = val;
                        else if (strcmp(k, "ds_firmware_lang") == 0) { cfg.ds_firmware_lang = val; has_ds_lang = 1; }
                        else if (strcmp(k, "rtc_offset_seconds") == 0) cfg.rtc_offset_seconds = (int64_t)strtoll(v, NULL, 10);
                    }
                }
                if (!nl) break;
                p = nl + 1;
            }
        }
    }
    int first_run_lang = 0;
    if (!has_ds_lang) {
        // First start: derive DS language from Vita system language.
        int sys = -1;
        int lang = 1;
        if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys) >= 0) {
            switch (sys) {
            case SCE_SYSTEM_PARAM_LANG_GERMAN: lang = 3; break;
            case SCE_SYSTEM_PARAM_LANG_FRENCH: lang = 2; break;
            case SCE_SYSTEM_PARAM_LANG_ITALIAN: lang = 4; break;
            case SCE_SYSTEM_PARAM_LANG_SPANISH: lang = 5; break;
            default: lang = 1; break;
            }
        }
        cfg.ds_firmware_lang = lang;
        first_run_lang = 1;
    }
    vita_config_set(&cfg);
    if (first_run_lang) vita_config_save();
    if (__atomic_load_n(&g_boot_ds_lang, __ATOMIC_ACQUIRE) < 0) {
        VitaConfig cur;
        vita_config_get(&cur);
        __atomic_store_n(&g_boot_ds_lang, cur.ds_firmware_lang, __ATOMIC_RELEASE);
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

    char buf[1024];
    int n = snprintf(buf, sizeof(buf),
        "# Animal Crossing: Wild World - PS Vita Port Config\n"
        "layout_mode=%d\n"
        "control_scheme=%d\n"
        "sky_pivot_lift=%d\n"
        "invert_cam_y=%d\n"
        "interp_60fps=%d\n"
        "show_fps=%d\n"
        "menu_lang=%d\n"
        "ds_firmware_lang=%d\n"
        "rtc_offset_seconds=%lld\n",
        cfg.layout_mode,
        cfg.control_scheme,
        cfg.sky_pivot_lift,
        cfg.invert_cam_y,
        cfg.interp_60fps,
        cfg.show_fps,
        cfg.menu_lang,
        cfg.ds_firmware_lang,
        (long long)cfg.rtc_offset_seconds);
    if (n > 0) {
        sceIoWrite(fd, buf, (SceSize)n);
    }
    sceIoClose(fd);
}

int vita_config_get_interp(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    return cfg.interp_60fps;
}

int vita_config_get_ds_lang(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    return cfg.ds_firmware_lang;
}

int vita_config_get_boot_ds_lang(void) {
    if (!__atomic_load_n(&g_cfg_loaded, __ATOMIC_ACQUIRE)) {
        vita_config_load();
    }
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
    VitaConfig cfg;
    vita_config_get(&cfg);
    return cfg.sky_pivot_lift;
}

int vita_config_is_single_screen(void) {
    VitaConfig cfg;
    vita_config_get(&cfg);
    return cfg.layout_mode != VITA_DISP_SIDE_BY_SIDE;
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
