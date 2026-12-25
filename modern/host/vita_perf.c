#if defined(__vita__) && defined(ACWW_VITA_PERF_LOG)

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "vita_perf.h"

#define PERF_LOG_PATH   "ux0:data/acww/perf.log"
#define PERF_RING_SIZE  131072u /* 128 KB, power of 2 */
#define PERF_RING_MASK  (PERF_RING_SIZE - 1u)
#define PERF_FLUSH_US   5000000u /* 5 s */
#define PERF_SPIKE_US   18500u   /* 18.5 ms */
#define PERF_MAX_FRAMES 128u
#define PERF_MAX_SPK_SEC 15u

/* Existing Core 0 / snd7 counters (nanoseconds) */
extern uint64_t g_vita_perf_snd7_ns;
extern uint64_t g_vita_perf_vram_ns;
extern uint64_t g_vita_perf_gpu2d_ns;
extern uint64_t g_vita_perf_wait2d_ns;
extern uint64_t g_vita_perf_waitgl_ns;
extern uint64_t g_vita_perf_geom3d_ns;
extern uint64_t g_vita_perf_geom_blk_ns;
extern uint64_t g_vita_perf_geom_reg_ns;
extern uint64_t g_vita_perf_geom_frm_ns;
extern uint64_t g_vita_snd7_mix_ns;

/* RAM ring buffer + background writer */
static char sPerfRing[PERF_RING_SIZE];
static uint32_t sPerfWrite = 0;
static uint32_t sPerfRead = 0;
static volatile int sPerfLock = 0;
static SceUID sPerfSem = -1;
static SceUID sPerfThread = -1;
static volatile int sPerfRunning = 0;
static int sPerfInit = 0;
static uint64_t sPerfStartUs = 0;

/* Per-frame accumulators (Core 0 / game thread) */
static uint32_t sFrIoUs = 0;
static uint32_t sFrIoMiss = 0;
static uint32_t sFrIoBytes = 0;
static uint32_t sFrDlConvUs = 0;
static uint32_t sFrDlConvCnt = 0;
static uint32_t sFrSkyUs = 0;
static uint32_t sFrFtrTickUs = 0;
static uint32_t sFrFtrDrawUs = 0;
static uint32_t sFrFtrActive = 0;
static int16_t sAcreX = -1;
static int16_t sAcreZ = -1;
static int16_t sPrevAcreX = -1;
static int16_t sPrevAcreZ = -1;

/* Per-frame cross-thread accumulators */
static volatile uint32_t sFrTexUp = 0;
static volatile uint32_t sFrCpuDc = 0;
static volatile uint32_t sFrGpuDc = 0;
static volatile uint32_t sFrNPoly = 0;
static volatile uint32_t sFrR3dUs = 0;
static volatile uint32_t sFrRBlitUs = 0;
static volatile uint32_t sFrRSwUs = 0;
static volatile uint32_t sFrW2dC1Us = 0;
static volatile uint32_t sFrW2dC2Us = 0;

/* Per-second window state */
static uint64_t sPrevFrameUs = 0;
static uint32_t sFrameUs[PERF_MAX_FRAMES];
static uint32_t sFrameCnt = 0;
static uint64_t sWinUs = 0;
static uint32_t sSecSpikes = 0;
static uint32_t sSecSpkLogged = 0;

static uint64_t sAccGameUs = 0;
static uint64_t sAccSkyUs = 0;
static uint64_t sAccFtrTickUs = 0;
static uint64_t sAccFtrDrawUs = 0;
static uint64_t sAccIoUs = 0;
static uint32_t sAccIoMiss = 0;
static uint64_t sAccIoBytes = 0;
static uint64_t sAccVramUs = 0;
static uint64_t sAccPre2dUs = 0;
static uint64_t sAccW2dUs = 0;
static uint64_t sAccWglUs = 0;
static uint64_t sAccGeomUs = 0;
static uint64_t sAccDlConvUs = 0;
static uint32_t sAccDlConvCnt = 0;
static uint64_t sAccSndC0Us = 0;
static uint64_t sAccR3dUs = 0;
static uint64_t sAccRBlitUs = 0;
static uint64_t sAccRSwUs = 0;
static uint32_t sAccTexUp = 0;
static uint64_t sAccCpuDc = 0;
static uint64_t sAccGpuDc = 0;
static uint64_t sAccNPoly = 0;
static uint64_t sAccW2dC1Us = 0;
static uint64_t sAccW2dC2Us = 0;
static uint64_t sAccSnd3Us = 0;

uint64_t vita_perf_now_us(void) {
    return (uint64_t)sceKernelGetProcessTimeWide();
}

static void perf_drain_to_file(void) {
    char tmp[4096];
    SceUID fd = -1;
    for (;;) {
        uint32_t w = __atomic_load_n(&sPerfWrite, __ATOMIC_ACQUIRE);
        uint32_t r = __atomic_load_n(&sPerfRead, __ATOMIC_RELAXED);
        uint32_t avail = w - r;
        if (avail == 0) break;
        if (avail > sizeof(tmp)) avail = sizeof(tmp);
        uint32_t ridx = r & PERF_RING_MASK;
        uint32_t first = PERF_RING_SIZE - ridx;
        if (first > avail) first = avail;
        memcpy(tmp, sPerfRing + ridx, first);
        if (avail > first) memcpy(tmp + first, sPerfRing, avail - first);
        __atomic_store_n(&sPerfRead, r + avail, __ATOMIC_RELEASE);

        if (fd < 0) {
            fd = sceIoOpen(PERF_LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
            if (fd < 0) break;
        }
        uint32_t done = 0;
        while (done < avail) {
            int n = sceIoWrite(fd, tmp + done, (SceSize)(avail - done));
            if (n <= 0) break;
            done += (uint32_t)n;
        }
    }
    if (fd >= 0) {
        sceIoClose(fd);
    }
}

static int perf_io_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    while (__atomic_load_n(&sPerfRunning, __ATOMIC_ACQUIRE)) {
        SceUInt timeout = PERF_FLUSH_US;
        sceKernelWaitSema(sPerfSem, 1, &timeout);
        perf_drain_to_file();
    }
    perf_drain_to_file();
    return 0;
}

static void perf_ring_push(const char *msg, size_t len) {
    if (!msg || len == 0 || !sPerfInit) return;
    if (len > PERF_RING_SIZE - 2u) len = PERF_RING_SIZE - 2u;

    uint32_t used_after = 0;
    while (__atomic_test_and_set(&sPerfLock, __ATOMIC_ACQUIRE)) {}
    uint32_t w = __atomic_load_n(&sPerfWrite, __ATOMIC_RELAXED);
    uint32_t r = __atomic_load_n(&sPerfRead, __ATOMIC_ACQUIRE);
    uint32_t used = w - r;
    uint32_t free_bytes = PERF_RING_SIZE - used;
    uint32_t need = (uint32_t)len;
    if (need <= free_bytes) {
        uint32_t widx = w & PERF_RING_MASK;
        uint32_t first = PERF_RING_SIZE - widx;
        if (first > need) first = need;
        memcpy(sPerfRing + widx, msg, first);
        if (need > first) memcpy(sPerfRing, msg + first, need - first);
        __atomic_store_n(&sPerfWrite, w + need, __ATOMIC_RELEASE);
        used_after = used + need;
    }
    __atomic_clear(&sPerfLock, __ATOMIC_RELEASE);

    if (used_after >= (PERF_RING_SIZE * 3u) / 4u && sPerfSem >= 0) {
        sceKernelSignalSema(sPerfSem, 1);
    }
}

void vita_perf_init(void) {
    if (sPerfInit) return;
    sceIoMkdir("ux0:data/acww", 0777);
    SceUID fd = sceIoOpen(PERF_LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        static const char kHdr[] =
            "# ACWW Vita Perf Log (units: ms unless noted; ring=128KB batch=5s/menu/exit; spike>18.5ms)\n"
            "# [P1s] t=s fps avg p95 max spk | game sky ftr=tick/draw io(miss/KB) vram pre2d w2d wgl geom(dlc/n) snd | r3d rbl rsw tex dc=cpu/gpu poly | 2d1 2d2 snd3 | sc out ac=x,z ftr=n\n"
            "# [SPK] t=s dt | game sky ftr=tick/draw io(miss/KB) vram pre2d w2d wgl geom(dlc/n) snd | r3d rbl rsw tex dc=cpu/gpu poly | 2d1 2d2 snd3 | sc out ac=x,z chg ftr=n\n";
        sceIoWrite(fd, kHdr, (SceSize)(sizeof(kHdr) - 1u));
        sceIoClose(fd);
    }
    sPerfStartUs = vita_perf_now_us();
    sPerfWrite = 0;
    sPerfRead = 0;
    sPerfLock = 0;
    sPrevFrameUs = 0;
    sFrameCnt = 0;
    sWinUs = 0;
    sSecSpikes = 0;
    sSecSpkLogged = 0;
    sPerfSem = sceKernelCreateSema("acww_perf_sem", 0, 0, 1, NULL);
    if (sPerfSem >= 0) {
        __atomic_store_n(&sPerfRunning, 1, __ATOMIC_RELEASE);
        sPerfThread = sceKernelCreateThread("acww_perf_io", perf_io_thread, 191, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
        if (sPerfThread >= 0) {
            if (sceKernelStartThread(sPerfThread, 0, NULL) < 0) {
                sceKernelDeleteThread(sPerfThread);
                sPerfThread = -1;
                __atomic_store_n(&sPerfRunning, 0, __ATOMIC_RELEASE);
            }
        } else {
            __atomic_store_n(&sPerfRunning, 0, __ATOMIC_RELEASE);
        }
    }
    sPerfInit = 1;
}

void vita_perf_flush_async(void) {
    if (sPerfInit && sPerfSem >= 0) {
        sceKernelSignalSema(sPerfSem, 1);
    }
}

void vita_perf_shutdown(void) {
    if (!sPerfInit) return;
    __atomic_store_n(&sPerfRunning, 0, __ATOMIC_RELEASE);
    if (sPerfSem >= 0) sceKernelSignalSema(sPerfSem, 1);
    if (sPerfThread >= 0) {
        sceKernelWaitThreadEnd(sPerfThread, NULL, NULL);
        sceKernelDeleteThread(sPerfThread);
        sPerfThread = -1;
    } else {
        perf_drain_to_file();
    }
    if (sPerfSem >= 0) {
        sceKernelDeleteSema(sPerfSem);
        sPerfSem = -1;
    }
    sPerfInit = 0;
}

void vita_perf_add_io(uint32_t us, uint32_t bytes) {
    sFrIoUs += us;
    sFrIoMiss++;
    sFrIoBytes += bytes;
}

void vita_perf_add_dl_convert(uint32_t us) {
    sFrDlConvUs += us;
    sFrDlConvCnt++;
}

void vita_perf_add_tex_upload(void) {
    __atomic_fetch_add(&sFrTexUp, 1u, __ATOMIC_RELAXED);
}

void vita_perf_set_3d_counts(uint32_t cpu_dc, uint32_t gpu_dc, uint32_t npoly) {
    __atomic_store_n(&sFrCpuDc, cpu_dc, __ATOMIC_RELAXED);
    __atomic_store_n(&sFrGpuDc, gpu_dc, __ATOMIC_RELAXED);
    __atomic_store_n(&sFrNPoly, npoly, __ATOMIC_RELAXED);
}

void vita_perf_add_render(uint32_t r3d_us, uint32_t rblit_us, uint32_t rsw_us) {
    __atomic_fetch_add(&sFrR3dUs, r3d_us, __ATOMIC_RELAXED);
    __atomic_fetch_add(&sFrRBlitUs, rblit_us, __ATOMIC_RELAXED);
    __atomic_fetch_add(&sFrRSwUs, rsw_us, __ATOMIC_RELAXED);
}

void vita_perf_add_2d_worker(int worker_idx, uint32_t us) {
    if (worker_idx == 0) {
        __atomic_fetch_add(&sFrW2dC1Us, us, __ATOMIC_RELAXED);
    } else if (worker_idx == 1) {
        __atomic_fetch_add(&sFrW2dC2Us, us, __ATOMIC_RELAXED);
    }
}

void vita_perf_add_sky(uint32_t us) {
    sFrSkyUs += us;
}

void vita_perf_add_ftr_tick(uint32_t us, uint32_t active_cnt) {
    sFrFtrTickUs += us;
    sFrFtrActive = active_cnt;
}

void vita_perf_add_ftr_draw(uint32_t us) {
    sFrFtrDrawUs += us;
}

void vita_perf_set_acre(int16_t ax, int16_t az) {
    sAcreX = ax;
    sAcreZ = az;
}

static void sort_u32(uint32_t *a, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        uint32_t v = a[i];
        uint32_t j = i;
        while (j > 0 && a[j - 1] > v) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = v;
    }
}

static void reset_window(void) {
    sFrameCnt = 0;
    sWinUs = 0;
    sSecSpikes = 0;
    sSecSpkLogged = 0;
    sAccGameUs = 0;
    sAccSkyUs = 0;
    sAccFtrTickUs = 0;
    sAccFtrDrawUs = 0;
    sAccIoUs = 0;
    sAccIoMiss = 0;
    sAccIoBytes = 0;
    sAccVramUs = 0;
    sAccPre2dUs = 0;
    sAccW2dUs = 0;
    sAccWglUs = 0;
    sAccGeomUs = 0;
    sAccDlConvUs = 0;
    sAccDlConvCnt = 0;
    sAccSndC0Us = 0;
    sAccR3dUs = 0;
    sAccRBlitUs = 0;
    sAccRSwUs = 0;
    sAccTexUp = 0;
    sAccCpuDc = 0;
    sAccGpuDc = 0;
    sAccNPoly = 0;
    sAccW2dC1Us = 0;
    sAccW2dC2Us = 0;
    sAccSnd3Us = 0;
}

void vita_perf_on_frame(uint8_t scene_id, uint8_t is_outdoor) {
    if (!sPerfInit) return;

    uint64_t now_us = vita_perf_now_us();

    /* Snapshot and reset Core 0 ns globals */
    uint32_t vram_us  = (uint32_t)(g_vita_perf_vram_ns / 1000ULL);
    uint32_t pre2d_us = (uint32_t)(g_vita_perf_gpu2d_ns / 1000ULL);
    uint32_t w2d_us   = (uint32_t)(g_vita_perf_wait2d_ns / 1000ULL);
    uint32_t wgl_us   = (uint32_t)(g_vita_perf_waitgl_ns / 1000ULL);
    uint32_t geom_us  = (uint32_t)(g_vita_perf_geom3d_ns / 1000ULL);
    uint32_t snd_c0_us = (uint32_t)(g_vita_perf_snd7_ns / 1000ULL);
    g_vita_perf_vram_ns = 0;
    g_vita_perf_gpu2d_ns = 0;
    g_vita_perf_wait2d_ns = 0;
    g_vita_perf_waitgl_ns = 0;
    g_vita_perf_geom3d_ns = 0;
    g_vita_perf_geom_blk_ns = 0;
    g_vita_perf_geom_reg_ns = 0;
    g_vita_perf_geom_frm_ns = 0;
    g_vita_perf_snd7_ns = 0;

    /* Snapshot and reset per-frame Core 0 counters */
    uint32_t io_us       = sFrIoUs;       sFrIoUs = 0;
    uint32_t io_miss     = sFrIoMiss;     sFrIoMiss = 0;
    uint32_t io_bytes    = sFrIoBytes;    sFrIoBytes = 0;
    uint32_t dl_conv_us  = sFrDlConvUs;   sFrDlConvUs = 0;
    uint32_t dl_conv_cnt = sFrDlConvCnt;  sFrDlConvCnt = 0;
    uint32_t sky_us      = sFrSkyUs;      sFrSkyUs = 0;
    uint32_t ftr_tick_us = sFrFtrTickUs;  sFrFtrTickUs = 0;
    uint32_t ftr_draw_us = sFrFtrDrawUs;  sFrFtrDrawUs = 0;
    uint32_t ftr_active  = sFrFtrActive;
    int16_t ax = sAcreX, az = sAcreZ;
    int acre_chg = (sPrevAcreX >= 0 && (ax != sPrevAcreX || az != sPrevAcreZ)) ? 1 : 0;
    sPrevAcreX = ax;
    sPrevAcreZ = az;

    /* Snapshot and reset cross-thread counters */
    uint32_t tex_up   = __atomic_exchange_n(&sFrTexUp, 0u, __ATOMIC_RELAXED);
    uint32_t cpu_dc   = __atomic_load_n(&sFrCpuDc, __ATOMIC_RELAXED);
    uint32_t gpu_dc   = __atomic_load_n(&sFrGpuDc, __ATOMIC_RELAXED);
    uint32_t npoly    = __atomic_load_n(&sFrNPoly, __ATOMIC_RELAXED);
    uint32_t r3d_us   = __atomic_exchange_n(&sFrR3dUs, 0u, __ATOMIC_RELAXED);
    uint32_t rblit_us = __atomic_exchange_n(&sFrRBlitUs, 0u, __ATOMIC_RELAXED);
    uint32_t rsw_us   = __atomic_exchange_n(&sFrRSwUs, 0u, __ATOMIC_RELAXED);
    uint32_t w2d_c1   = __atomic_exchange_n(&sFrW2dC1Us, 0u, __ATOMIC_RELAXED);
    uint32_t w2d_c2   = __atomic_exchange_n(&sFrW2dC2Us, 0u, __ATOMIC_RELAXED);
    uint32_t snd3_us  = (uint32_t)(__atomic_exchange_n(&g_vita_snd7_mix_ns, 0ULL, __ATOMIC_RELAXED) / 1000ULL);

    if (sPrevFrameUs == 0) {
        sPrevFrameUs = now_us;
        return;
    }

    uint64_t dt64 = now_us - sPrevFrameUs;
    sPrevFrameUs = now_us;
    if (dt64 > 5000000ULL) dt64 = 5000000ULL;
    uint32_t dt_us = (uint32_t)dt64;

    uint32_t sub_us = vram_us + pre2d_us + w2d_us + wgl_us + geom_us + snd_c0_us + io_us;
    uint32_t game_us = (dt_us > sub_us) ? (dt_us - sub_us) : 0u;

    /* Spike detail logging (> 18.5 ms) */
    if (dt_us > PERF_SPIKE_US) {
        sSecSpikes++;
        if (sSecSpkLogged < PERF_MAX_SPK_SEC) {
            sSecSpkLogged++;
            char buf[320];
            uint32_t t_ms = (uint32_t)((now_us - sPerfStartUs) / 1000ULL);
            int n = snprintf(buf, sizeof(buf),
                "[SPK] t=%.2f dt=%.2f | g=%.2f sky=%.2f ftr=%.2f/%.2f io=%.2f(%u/%uK) vr=%.2f p2=%.2f w2=%.2f wg=%.2f gm=%.2f(dl=%.2f/%u) s0=%.2f | r3=%.2f rb=%.2f rs=%.2f tx=%u dc=%u/%u py=%u | c1=%.2f c2=%.2f s3=%.2f | sc=%02x o=%u ac=%d,%d chg=%d fn=%u\n",
                (double)t_ms * 0.001, (double)dt_us * 0.001,
                (double)game_us * 0.001, (double)sky_us * 0.001,
                (double)ftr_tick_us * 0.001, (double)ftr_draw_us * 0.001,
                (double)io_us * 0.001, (unsigned)io_miss, (unsigned)((io_bytes + 512u) >> 10),
                (double)vram_us * 0.001, (double)pre2d_us * 0.001,
                (double)w2d_us * 0.001, (double)wgl_us * 0.001,
                (double)geom_us * 0.001, (double)dl_conv_us * 0.001, (unsigned)dl_conv_cnt,
                (double)snd_c0_us * 0.001,
                (double)r3d_us * 0.001, (double)rblit_us * 0.001, (double)rsw_us * 0.001,
                (unsigned)tex_up, (unsigned)cpu_dc, (unsigned)gpu_dc, (unsigned)npoly,
                (double)w2d_c1 * 0.001, (double)w2d_c2 * 0.001, (double)snd3_us * 0.001,
                (unsigned)scene_id, (unsigned)is_outdoor, (int)ax, (int)az, acre_chg, (unsigned)ftr_active);
            if (n > 0) {
                perf_ring_push(buf, (size_t)(n < (int)sizeof(buf) ? n : (int)(sizeof(buf) - 1)));
            }
        }
    }

    /* Accumulate 1-second window */
    if (sFrameCnt < PERF_MAX_FRAMES) {
        sFrameUs[sFrameCnt++] = dt_us;
    }
    sWinUs += dt_us;
    sAccGameUs    += game_us;
    sAccSkyUs     += sky_us;
    sAccFtrTickUs += ftr_tick_us;
    sAccFtrDrawUs += ftr_draw_us;
    sAccIoUs      += io_us;
    sAccIoMiss    += io_miss;
    sAccIoBytes   += io_bytes;
    sAccVramUs    += vram_us;
    sAccPre2dUs   += pre2d_us;
    sAccW2dUs     += w2d_us;
    sAccWglUs     += wgl_us;
    sAccGeomUs    += geom_us;
    sAccDlConvUs  += dl_conv_us;
    sAccDlConvCnt += dl_conv_cnt;
    sAccSndC0Us   += snd_c0_us;
    sAccR3dUs     += r3d_us;
    sAccRBlitUs   += rblit_us;
    sAccRSwUs     += rsw_us;
    sAccTexUp     += tex_up;
    sAccCpuDc     += cpu_dc;
    sAccGpuDc     += gpu_dc;
    sAccNPoly     += npoly;
    sAccW2dC1Us   += w2d_c1;
    sAccW2dC2Us   += w2d_c2;
    sAccSnd3Us    += snd3_us;

    if (sWinUs >= 1000000ULL || sFrameCnt >= PERF_MAX_FRAMES) {
        uint32_t nf = sFrameCnt;
        if (nf > 0) {
            sort_u32(sFrameUs, nf);
            uint32_t p95_idx = (nf * 95u) / 100u;
            if (p95_idx >= nf) p95_idx = nf - 1u;
            double inv = 1.0 / ((double)nf * 1000.0);
            double avg_ms = (double)sWinUs * inv;
            double p95_ms = (double)sFrameUs[p95_idx] * 0.001;
            double max_ms = (double)sFrameUs[nf - 1u] * 0.001;
            double fps = sWinUs > 0 ? ((double)nf * 1000000.0 / (double)sWinUs) : 0.0;
            uint32_t t_ms = (uint32_t)((now_us - sPerfStartUs) / 1000ULL);
            char buf[352];
            int n = snprintf(buf, sizeof(buf),
                "[P1s] t=%.1f fps=%.1f avg=%.2f p95=%.2f max=%.2f spk=%u | g=%.2f sky=%.2f ftr=%.2f/%.2f io=%.2f(%u/%uK) vr=%.2f p2=%.2f w2=%.2f wg=%.2f gm=%.2f(dl=%.2f/%u) s0=%.2f | r3=%.2f rb=%.2f rs=%.2f tx=%u dc=%u/%u py=%u | c1=%.2f c2=%.2f s3=%.2f | sc=%02x o=%u ac=%d,%d fn=%u\n",
                (double)t_ms * 0.001, fps, avg_ms, p95_ms, max_ms, (unsigned)sSecSpikes,
                (double)sAccGameUs * inv, (double)sAccSkyUs * inv,
                (double)sAccFtrTickUs * inv, (double)sAccFtrDrawUs * inv,
                (double)sAccIoUs * inv, (unsigned)sAccIoMiss, (unsigned)((sAccIoBytes + 512ULL) >> 10),
                (double)sAccVramUs * inv, (double)sAccPre2dUs * inv,
                (double)sAccW2dUs * inv, (double)sAccWglUs * inv,
                (double)sAccGeomUs * inv, (double)sAccDlConvUs * inv, (unsigned)sAccDlConvCnt,
                (double)sAccSndC0Us * inv,
                (double)sAccR3dUs * inv, (double)sAccRBlitUs * inv, (double)sAccRSwUs * inv,
                (unsigned)sAccTexUp, (unsigned)(sAccCpuDc / nf), (unsigned)(sAccGpuDc / nf), (unsigned)(sAccNPoly / nf),
                (double)sAccW2dC1Us * inv, (double)sAccW2dC2Us * inv, (double)sAccSnd3Us * inv,
                (unsigned)scene_id, (unsigned)is_outdoor, (int)ax, (int)az, (unsigned)ftr_active);
            if (n > 0) {
                perf_ring_push(buf, (size_t)(n < (int)sizeof(buf) ? n : (int)(sizeof(buf) - 1)));
            }
        }
        reset_window();
    }
}

#endif
