// Host build runtime: platform services for PS Vita (VitaSDK). See plat.h.
#ifdef __vita__

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>

#include "plat.h"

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
    scePowerSetGpuClockFrequency(222);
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

int host_plat_localtime(struct tm *out) {
    if (!out) return 0;
    SceDateTime dt;
    if (sceRtcGetCurrentClockLocalTime(&dt) < 0) return 0;
    memset(out, 0, sizeof(*out));
    out->tm_sec = dt.second;
    out->tm_min = dt.minute;
    out->tm_hour = dt.hour;
    out->tm_mday = dt.day;
    out->tm_mon = dt.month - 1;
    out->tm_year = dt.year - 1900;
    out->tm_wday = vita_day_of_week(dt.year, dt.month, dt.day);
    out->tm_isdst = -1;
    return 1;
}

void host_plat_restart(char **argv) {
    (void)argv;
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
