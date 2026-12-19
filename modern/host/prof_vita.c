// Sampling profiler for the game code (only built with -DACWW_PROF=ON, see CMakeLists.txt).
// The game objects are built with -finstrument-functions: every function entry stores its address and every
// exit stores the call site into one global ("where is the game thread now"). A low-priority sampler thread
// reads that global ~1.5 kHz and every 8 s writes the hottest addresses into boot.log:
//   [prof] n=<samples> ref=<runtime addr of prof_ref>
//   [prof] <delta from prof_ref> <percent>
// Resolve: addr = (nm acww_vita | grep prof_ref) + delta, then arm-vita-eabi-addr2line -f -C.
// Time spent inside (uninstrumented) host code is attributed to the game function that called it.
#include <psp2/kernel/threadmgr.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void host_boot_log(const char *msg);

#define NF __attribute__((no_instrument_function))
#define PROF_SLOTS 8192

static volatile uintptr_t g_prof_cur;
static volatile int g_prof_started;
static uintptr_t sKeys[PROF_SLOTS];
static uint32_t sCnt[PROF_SLOTS];
static uint32_t sTotal;

NF void prof_ref(void) {}

static NF void prof_dump(void) {
    char buf[96];
    snprintf(buf, sizeof buf, "[prof] n=%u ref=%08x", sTotal, (unsigned)(uintptr_t)&prof_ref);
    host_boot_log(buf);
    for (int round = 0; round < 40; round++) {
        int best = -1;
        uint32_t bc = 0;
        for (int i = 0; i < PROF_SLOTS; i++)
            if (sCnt[i] > bc) { bc = sCnt[i]; best = i; }
        if (best < 0) break;
        snprintf(buf, sizeof buf, "[prof] %d %.1f", (int)(sKeys[best] - (uintptr_t)&prof_ref), 100.0 * bc / (sTotal ? sTotal : 1));
        host_boot_log(buf);
        sCnt[best] = 0;
    }
    memset(sCnt, 0, sizeof sCnt);
    memset(sKeys, 0, sizeof sKeys);
    sTotal = 0;
}

static NF int prof_thread(SceSize a, void *p) {
    (void)a; (void)p;
    uint32_t ticks = 0;
    for (;;) {
        sceKernelDelayThread(600);
        uintptr_t pc = g_prof_cur;
        if (!pc) continue;
        uint32_t h = (uint32_t)((pc >> 2) * 2654435761u) % PROF_SLOTS;
        for (int probe = 0; probe < PROF_SLOTS; probe++, h = (h + 1) % PROF_SLOTS) {
            if (sKeys[h] == pc || sKeys[h] == 0) { sKeys[h] = pc; sCnt[h]++; break; }
        }
        sTotal++;
        if (++ticks >= 8u * 1500u) { ticks = 0; prof_dump(); }
    }
    return 0;
}

NF void __cyg_profile_func_enter(void *fn, void *site) {
    (void)site;
    g_prof_cur = (uintptr_t)fn;
    if (__builtin_expect(!g_prof_started, 0)) {
        g_prof_started = 1;
        SceUID th = sceKernelCreateThread("acww_prof", prof_thread, 0x10000100, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
        if (th >= 0) sceKernelStartThread(th, 0, NULL);
    }
}

NF void __cyg_profile_func_exit(void *fn, void *site) {
    (void)fn;
    g_prof_cur = (uintptr_t)site;
}
