#ifndef ACWW_VITA_CONFIG_H
#define ACWW_VITA_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VITA_DISP_SINGLE_512 = 0,
    VITA_DISP_SINGLE_724 = 1,
    VITA_DISP_SINGLE_PIP = 2,
    VITA_DISP_SIDE_BY_SIDE = 3,
    VITA_DISP_COUNT = 4
} VitaDisplayMode;

typedef enum {
    VITA_CTRL_NEW_LEAF = 0,
    VITA_CTRL_CLASSIC_DS = 1,
    VITA_CTRL_COUNT = 2
} VitaControlScheme;

typedef struct VitaConfig {
    int layout_mode;      // VitaDisplayMode (0..3)
    int control_scheme;   // 0 = New Leaf (Vita), 1 = Classic (DS)
    int sky_pivot_lift;   // 0/1
    int invert_cam_y;     // 0/1
    int interp_60fps;     // 0/1
    int show_fps;         // 0/1
    int menu_lang;        // 0 = Deutsch, 1 = English
    int ds_firmware_lang; // 1=ENG, 2=FRN, 3=GER, 4=ITA, 5=SPN (DS firmware lang IDs)
    int64_t rtc_offset_seconds; // Persistent offset from Vita local time (seconds)
} VitaConfig;

typedef struct VitaDateTime {
    int year;   // 2000..2099
    int month;  // 1..12
    int day;    // 1..31
    int hour;   // 0..23
    int minute; // 0..59
    int second; // 0..59
    int wday;   // 0=Sun..6=Sat
} VitaDateTime;

void vita_config_defaults(VitaConfig *cfg);
void vita_config_load(void);
void vita_config_save(void);
void vita_config_get(VitaConfig *out);
void vita_config_set(const VitaConfig *in);

int vita_config_get_interp(void);
int vita_config_get_ds_lang(void);
int vita_config_get_boot_ds_lang(void);
const char *vita_config_get_pal_lang_code(void);
int vita_config_lang_needs_restart(void);
int vita_config_get_sky_pivot_lift(void);
int vita_config_is_single_screen(void);

int64_t vita_config_get_rtc_offset(void);
int64_t vita_config_get_boot_rtc_offset(void);
void vita_config_set_rtc_offset(int64_t offset_seconds);

int vita_rtc_days_in_month(int year, int month);
int64_t vita_rtc_datetime_to_epoch(const VitaDateTime *dt);
int vita_rtc_get_system_datetime(VitaDateTime *out);
int vita_rtc_get_effective_datetime(int64_t offset_seconds, VitaDateTime *out);

#ifdef __cplusplus
}
#endif

#endif // ACWW_VITA_CONFIG_H
