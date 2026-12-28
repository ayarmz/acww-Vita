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

typedef enum {
    VITA_MSAA_OFF = 0,
    VITA_MSAA_2X = 1,
    VITA_MSAA_4X = 2,
    VITA_MSAA_COUNT = 3
} VitaMsaaMode;

typedef enum {
    VITA_MENU_LANG_DE = 0,
    VITA_MENU_LANG_EN = 1,
    VITA_MENU_LANG_FR = 2,
    VITA_MENU_LANG_IT = 3,
    VITA_MENU_LANG_ES = 4,
    VITA_MENU_LANG_COUNT = 5
} VitaMenuLang;

typedef struct VitaConfig {
    int layout_mode;      // VitaDisplayMode (0..3)
    int control_scheme;   // 0 = New Leaf (Vita), 1 = Classic (DS)
    int sky_pivot_lift;   // 0/1
    int invert_cam_y;     // 0/1
    int interp_60fps;     // 0/1
    int msaa_mode;        // VitaMsaaMode (0=Off, 1=2x, 2=4x)
    int show_fps;         // 0/1
    int menu_lang;        // VitaMenuLang: 0=DE, 1=EN, 2=FR, 3=IT, 4=ES
    int ds_firmware_lang; // 1=ENG, 2=FRN, 3=GER, 4=ITA, 5=SPN (DS firmware lang IDs)
    int design_enhancements; // 0/1: Right-stick zoom + physical button controls in Design Editor
    int phone_look_changer;  // 0/1: Face & Tan Changer at the bedroom telephone
    int qol_tool_shake;      // 0/1: Shake trees with fishing rod / net
    int qol_nook_solo;       // 0/1: Nookington's without multiplayer + Nook sales with 1 resident
    int qol_museum_bulk;     // 0/1: Mark multiple items for Blathers
    int qol_no_resetti;      // 0/1: Skip Mr. Resetti on reset
    int qol_bell_stack;      // 0/1: Combine picked-up Bell bags (vanilla IDs only)
    int qol_monkeys;         // 0/1: Allow the 6 monkey villagers to move in
    int qol_pattern_alpha;   // 0/1: Transparent pattern color 0 on ground
    int qol_outdoor_ftr;     // 0/1: Furniture dropped outdoors stands in 3D
    int qol_sling_sky;       // 0/1: Slingshot opens the sky view until the shot animation ends
    int qol_museum_hint;     // 0/1: Subtle "already in museum?" badge in the pockets menu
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
int vita_config_get_msaa(void);
int vita_config_get_boot_msaa(void);
int vita_config_msaa_needs_restart(void);
int vita_config_get_ds_lang(void);
int vita_config_get_boot_ds_lang(void);
const char *vita_config_get_pal_lang_code(void);
int vita_config_lang_needs_restart(void);
int vita_config_get_sky_pivot_lift(void);
int vita_config_is_single_screen(void);
int vita_config_get_design_enhancements(void);
int vita_config_get_phone_look_changer(void);
int vita_config_get_tool_shake(void);
int vita_config_get_nook_solo(void);
int vita_config_get_museum_bulk(void);
int vita_config_get_no_resetti(void);
int vita_config_get_bell_stack(void);
int vita_config_get_monkeys(void);
int vita_config_get_pattern_alpha(void);
int vita_config_get_outdoor_ftr(void);
int vita_config_get_sling_sky(void);
int vita_config_get_museum_hint(void);

static inline unsigned vita_qol_move_class(unsigned species, unsigned c) {
    return (c == 2 && species >= 0x90 && species <= 0x95 && vita_config_get_monkeys()) ? 0 : c;
}
static inline int vita_qol_bag_bells(unsigned v) {
    return (v < 0x1492 || v > 0x14fd) ? 0 : ((v - 0x1492 < 9) ? (int)(v - 0x1492 + 1) * 100 : (int)(v - 0x1492 - 8) * 1000);
}
static inline unsigned short vita_qol_bag_of(int bells) {
    return (unsigned short)((bells > 0 && bells <= 900 && bells % 100 == 0) ? (0x1492 + bells / 100 - 1) :
                            ((bells >= 1000 && bells <= 99000 && bells % 1000 == 0) ? (0x1492 + 8 + bells / 1000) : 0));
}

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
