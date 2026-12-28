// Host build runtime: platform services for PS Vita (VitaSDK). See plat.h.
#ifdef __vita__

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/message_dialog.h>
#include <psp2/power.h>
#include <psp2/rtc.h>

#ifdef ACWW_VITAGL_RENDER
#include <vitaGL.h>
#endif

#include "plat.h"
#include "vita_config.h"

// Vita main thread & heap/stack configuration
const char sceUserMainThreadName[] = "acww_main";
int sceUserMainThreadPriority = 0x10000100;
unsigned int sceUserMainThreadStackSize = 0x400000;  // 4 MB: vitaGL's shader compiler (SceShaccCg) needs a deep stack
unsigned int sceUserMainThreadAttribute = 0;

unsigned int _newlib_heap_size_user = 80 * 1024 * 1024;
unsigned int _pthread_stack_default_user = 0x100000;

static unsigned char *sCoroPoolBase;
static unsigned char *sCoroPoolCur;
static unsigned char *sCoroPoolEnd;

void host_plat_vita_init(void) {
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(166);
    scePowerSetGpuXbarClockFrequency(166);
    SceUID self = sceKernelGetThreadId();
    sceKernelChangeThreadCpuAffinityMask(self, SCE_KERNEL_CPU_MASK_USER_0);
    sceKernelChangeThreadPriority(self, 96);
    sceIoMkdir("ux0:data/acww", 0777);

    // Reserve the lower half of acww_main's 4 MB OS stack for NitroSDK coroutine stacks.
    // On real PS Vita hardware, the kernel verifies SP stays within the OS thread's stack bounds
    // and raises 0x10006 (Stack Overflow) if a coroutine switches SP to an external memblock.
    SceKernelThreadInfo tinfo;
    memset(&tinfo, 0, sizeof(tinfo));
    tinfo.size = sizeof(tinfo);
    if (sceKernelGetThreadInfo(self, &tinfo) == 0 && tinfo.stack && tinfo.stackSize >= 0x200000) {
        sCoroPoolBase = (unsigned char *)tinfo.stack + 0x1000;
        sCoroPoolCur  = sCoroPoolBase;
        sCoroPoolEnd  = (unsigned char *)tinfo.stack + (tinfo.stackSize / 2);
    }
}

uint64_t host_plat_time_ns(void) {
    return (uint64_t)sceKernelGetProcessTimeWide() * 1000ULL;
}

void host_plat_sleep_until_ns(uint64_t t) {
    for (;;) {
        uint64_t now = host_plat_time_ns();
        if (now >= t) return;
        uint64_t d_us = (t - now) / 1000ULL;
        if (d_us == 0) d_us = 1;
        sceKernelDelayThread((SceUInt)d_us);
    }
}

void host_plat_sleep_ms(unsigned ms) {
    sceKernelDelayThread((SceUInt)ms * 1000U);
}

static int vita_day_of_week(int y, int m, int d) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 1 || m > 12) return 0;
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static int vita_is_leap_year(int year) {
    return (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}

int vita_rtc_days_in_month(int year, int month) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 31;
    if (month == 2 && vita_is_leap_year(year)) return 29;
    return kDays[month - 1];
}

// Howard Hinnant's proleptic Gregorian calendar conversions (exact 64-bit, no time_t/TZ issues).
static int64_t days_from_civil(int y, int m, int d) {
    int64_t yy = (int64_t)y - (m <= 2 ? 1 : 0);
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    int64_t yoe = yy - era * 400;
    int64_t doy = (153 * (int64_t)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (int64_t)d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t dd = doy - (153 * mp + 2) / 5 + 1;
    int64_t mm = mp + (mp < 10 ? 3 : -9);
    *y = (int)(yy + (mm <= 2 ? 1 : 0));
    *m = (int)mm;
    *d = (int)dd;
}

int64_t vita_rtc_datetime_to_epoch(const VitaDateTime *dt) {
    if (!dt) return 0;
    int64_t days = days_from_civil(dt->year, dt->month, dt->day);
    return days * 86400LL + (int64_t)dt->hour * 3600LL + (int64_t)dt->minute * 60LL + (int64_t)dt->second;
}

int vita_rtc_get_system_datetime(VitaDateTime *out) {
    if (!out) return 0;
    SceDateTime dt;
    if (sceRtcGetCurrentClockLocalTime(&dt) < 0) return 0;
    out->year = dt.year;
    out->month = dt.month;
    out->day = dt.day;
    out->hour = dt.hour;
    out->minute = dt.minute;
    out->second = dt.second;
    out->wday = vita_day_of_week(dt.year, dt.month, dt.day);
    return 1;
}

int vita_rtc_get_effective_datetime(int64_t offset_seconds, VitaDateTime *out) {
    if (!out) return 0;
    VitaDateTime sys;
    if (!vita_rtc_get_system_datetime(&sys)) return 0;
    int64_t sec = vita_rtc_datetime_to_epoch(&sys) + offset_seconds;
    const int64_t min_sec = days_from_civil(2000, 1, 1) * 86400LL;
    const int64_t max_sec = days_from_civil(2099, 12, 31) * 86400LL + 86399LL;
    if (sec < min_sec) sec = min_sec;
    if (sec > max_sec) sec = max_sec;
    int64_t days = sec / 86400LL;
    int64_t rem = sec % 86400LL;
    if (rem < 0) {
        rem += 86400LL;
        days -= 1;
    }
    int y, m, d;
    civil_from_days(days, &y, &m, &d);
    out->year = y;
    out->month = m;
    out->day = d;
    out->hour = (int)(rem / 3600LL);
    out->minute = (int)((rem % 3600LL) / 60LL);
    out->second = (int)(rem % 60LL);
    out->wday = (int)(((days + 4) % 7 + 7) % 7);
    return 1;
}

int host_plat_localtime(struct tm *out) {
    if (!out) return 0;
    VitaDateTime dt;
    if (!vita_rtc_get_effective_datetime(vita_config_get_boot_rtc_offset(), &dt)) return 0;
    memset(out, 0, sizeof(*out));
    out->tm_sec = dt.second;
    out->tm_min = dt.minute;
    out->tm_hour = dt.hour;
    out->tm_mday = dt.day;
    out->tm_mon = dt.month - 1;
    out->tm_year = dt.year - 1900;
    out->tm_wday = dt.wday;
    out->tm_isdst = -1;
    return 1;
}

void host_plat_restart(char **argv) {
    (void)argv;
    sceKernelExitProcess(0);
}

void vita_show_missing_rom_dialog(const char *msg) {
    if (!msg) msg = "ROM not found:\nux0:data/acww/acww.nds\n\nSupported: USA (ADME) or EUR/PAL (ADMP).";
    extern void host_boot_log(const char *msg);
    host_boot_log("[boot] missing ROM: showing dialog");
#ifdef ACWW_VITAGL_RENDER
    // Reserve 100% of the CommonDialog memory partition (0x8c6000 = MEM_CDLG_MAX) so vitaGL
    // does not allocate USER_CDIALOG_RW and keeps vgl_has_cdlg_support = 1 for sceCommonDialogUpdate().
    // Also leave RAM/CDRAM/PHYCONT headroom for SceCommonDialog.
    if (vglInitWithCustomThreshold(0x200000, 960, 544,
                                   64 * 1024 * 1024, 16 * 1024 * 1024, 8 * 1024 * 1024,
                                   0x8c6000, SCE_GXM_MULTISAMPLE_NONE)) {
        glViewport(0, 0, 960, 544);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        for (int i = 0; i < 2; i++) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            vglSwapBuffers(GL_FALSE);
        }

        SceCommonDialogConfigParam cd_cfg;
        sceCommonDialogConfigParamInit(&cd_cfg);
        int sys_lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
        int sys_enter = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang);
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &sys_enter);
        cd_cfg.language = (SceSystemParamLang)sys_lang;
        cd_cfg.enterButtonAssign = (SceSystemParamEnterButtonAssign)sys_enter;
        int cfg_ret = sceCommonDialogSetConfigParam(&cd_cfg);

        SceMsgDialogParam param;
        sceMsgDialogParamInit(&param);
        param.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
        SceMsgDialogUserMessageParam msg_param;
        memset(&msg_param, 0, sizeof(msg_param));
        msg_param.buttonType = SCE_MSG_DIALOG_BUTTON_TYPE_OK;
        msg_param.msg = (const SceChar8 *)msg;
        param.userMsgParam = &msg_param;

        int dlg_ret = sceMsgDialogInit(&param);
        {
            char lbuf[128];
            snprintf(lbuf, sizeof(lbuf), "[boot] missing ROM dialog: cfg=%#x init=%#x",
                     (unsigned)cfg_ret, (unsigned)dlg_ret);
            host_boot_log(lbuf);
        }
        if (dlg_ret >= 0) {
            for (;;) {
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
                vglSwapBuffers(GL_TRUE);
                SceCommonDialogStatus st = sceMsgDialogGetStatus();
                if (st == SCE_COMMON_DIALOG_STATUS_FINISHED ||
                    st == SCE_COMMON_DIALOG_STATUS_NONE) {
                    break;
                }
            }
            sceMsgDialogTerm();
            glClear(GL_COLOR_BUFFER_BIT);
            vglSwapBuffers(GL_FALSE);
        }
    }
#endif
    sceKernelDelayThread(100000);
    sceKernelExitProcess(0);
}

struct VitaThreadStart {
    void (*fn)(void *);
    void *arg;
};

static int vita_thread_entry(SceSize args, void *argp) {
    (void)args;
    SceUID self = sceKernelGetThreadId();
    if (sceKernelChangeThreadCpuAffinityMask(self, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2 | 0x80000) < 0)
        sceKernelChangeThreadCpuAffinityMask(self, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
    struct VitaThreadStart s = *(struct VitaThreadStart *)argp;
    s.fn(s.arg);
    return sceKernelExitDeleteThread(0);
}

int host_plat_thread_start(void (*fn)(void *), void *arg) {
    struct VitaThreadStart s;
    s.fn = fn;
    s.arg = arg;

    SceUID thid = sceKernelCreateThread(
        "acww_worker",
        vita_thread_entry,
        0x10000100,
        0x100000,
        0,
        SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2 | 0x80000,
        NULL
    );
    if (thid < 0) {
        thid = sceKernelCreateThread(
            "acww_worker",
            vita_thread_entry,
            0x10000100,
            0x100000,
            0,
            SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2,
            NULL
        );
    }
    if (thid < 0) return 0;
    if (sceKernelStartThread(thid, sizeof(s), &s) < 0) {
        sceKernelDeleteThread(thid);
        return 0;
    }
    return 1;
}

static void *vita_alloc_memblock(const char *name, size_t n) {
    size_t sz = (n + 0xfffu) & ~(size_t)0xfffu;
    if (sz == 0) sz = 0x1000;
    SceUID uid = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (SceSize)sz, NULL);
    if (uid < 0) return NULL;
    void *base = NULL;
    if (sceKernelGetMemBlockBase(uid, &base) < 0) {
        sceKernelFreeMemBlock(uid);
        return NULL;
    }
    return base;
}

void *host_plat_stack_alloc(size_t n, int flags) {
    (void)flags;
    size_t aligned = (n + 15u) & ~(size_t)15u;
    if (sCoroPoolCur && sCoroPoolCur + aligned <= sCoroPoolEnd) {
        void *p = sCoroPoolCur;
        sCoroPoolCur += aligned;
        memset(p, 0, n);
        return p;
    }
    void *p = vita_alloc_memblock("acww_stack", n);
    if (p) memset(p, 0, n);
    return p;
}

void host_plat_stack_free(void *stack, size_t n) {
    (void)n;
    if (!stack) return;
    if (sCoroPoolBase && (unsigned char *)stack >= sCoroPoolBase && (unsigned char *)stack < sCoroPoolEnd)
        return;
    SceUID uid = sceKernelFindMemBlockByAddr(stack, 0);
    if (uid >= 0) sceKernelFreeMemBlock(uid);
}

void *host_plat_pages_alloc(size_t n) {
    return vita_alloc_memblock("acww_pages", n);
}

int host_plat_image_bounds(uintptr_t *lo, uintptr_t *hi) {
    (void)lo;
    (void)hi;
    return 0;
}

int host_plat_backtrace(void **pcs, int n) {
    (void)pcs;
    (void)n;
    return 0;
}

void host_plat_print_backtrace(void) {
}

#endif

void host_debug_crash_handlers(void) {}

void host_debug_init(void) {}
void host_debug_exit_dumps(void) {}

void render_selftest_gpu2d(int n) { (void)n; }
void render_selftest(int n) { (void)n; }
void render_selftest3d(int n) { (void)n; }

int wdisp_init(void) { return 0; }
int wdisp_presenting(void) { return 0; }
void *wdisp_device(void) { return 0; }
void *wdisp_queue(void) { return 0; }
int wdisp_read_2d(void *out, int screen) { (void)out; (void)screen; return 0; }
void wdisp_frame_2d(const void *top, const void *bot) { (void)top; (void)bot; }
void wdisp_frame(const void *top, const void *bot) { (void)top; (void)bot; }
void wdisp_screens(int mask) { (void)mask; }

int g3w_init(void *device, void *queue, int scale) { (void)device; (void)queue; (void)scale; return 0; }
void g3w_render(const void *r, const void *img, const void *pal, void *out) {
    (void)r; (void)img; (void)pal; (void)out;
}
void *g3w_picture(void) { return 0; }
